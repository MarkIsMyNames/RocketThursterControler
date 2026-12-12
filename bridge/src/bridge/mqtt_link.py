import asyncio
import logging
from collections.abc import AsyncGenerator, AsyncIterator, Callable
from contextlib import AbstractAsyncContextManager, asynccontextmanager
from types import TracebackType
from typing import Final, Protocol, Self, override

import aiomqtt

from bridge._protocol import lib
from bridge.commands import Clock
from bridge.config import BridgeSecrets, RocketConfig
from bridge.link import RocketLink

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)
TELEMETRY_QOS: Final[int] = lib.PROTO_QOS_TELEMETRY
COMMAND_QOS: Final[int] = lib.PROTO_QOS_COMMAND
DOWN_TOPIC: Final[str] = "down"
UP_TOPIC: Final[str] = "up"
CMD_TOPIC: Final[str] = "cmd"
STATS_TOPIC: Final[str] = "stats"
DIAG_TOPIC: Final[str] = "diag"
CLIENT_ID_SUFFIX: Final[str] = "-bridge"


class MqttSession(Protocol):
    """One open broker connection."""

    async def subscribe(self, topic: str, qos: int) -> None: ...

    async def publish(self, topic: str, payload: bytes, qos: int) -> None: ...

    def messages(self) -> AsyncIterator[tuple[str, bytes]]: ...


type Connect = Callable[[], AbstractAsyncContextManager[MqttSession]]


class AiomqttSession(MqttSession):
    def __init__(self, client: aiomqtt.Client) -> None:
        self._client: aiomqtt.Client = client

    @override
    async def subscribe(self, topic: str, qos: int) -> None:
        await self._client.subscribe(topic, qos)

    @override
    async def publish(self, topic: str, payload: bytes, qos: int) -> None:
        await self._client.publish(topic, payload, qos)

    @override
    async def messages(self) -> AsyncIterator[tuple[str, bytes]]:
        async for message in self._client.messages:
            yield message.topic.value, message.payload


def aiomqtt_connect(config: RocketConfig, secrets: BridgeSecrets) -> Connect:
    host: str
    port: int
    host, port = config.mqtt.broker_address()

    @asynccontextmanager
    async def connect() -> AsyncGenerator[MqttSession]:
        async with aiomqtt.Client(
            host,
            port,
            username=secrets.mqtt_user.get_secret_value(),
            password=secrets.mqtt_password.get_secret_value(),
            identifier=config.mqtt.topic_prefix + CLIENT_ID_SUFFIX,
            keepalive=config.mqtt.keepalive_s,
        ) as client:
            yield AiomqttSession(client)

    return connect


class MqttRocketLink(RocketLink):
    def __init__(self, config: RocketConfig, connect: Connect, clock: Clock) -> None:
        self._prefix: str = config.mqtt.topic_prefix
        self._reconnect_s: int = config.mqtt.reconnect_s
        self._connect: Connect = connect
        self._clock: Clock = clock
        self._session: MqttSession | None = None
        self._down: asyncio.Queue[bytes] = asyncio.Queue()
        self._commands: asyncio.Queue[bytes] = asyncio.Queue()
        self._task: asyncio.Task[None] | None = None

    async def __aenter__(self) -> Self:
        self._task = asyncio.create_task(self._stay_connected())
        return self

    async def __aexit__(
        self,
        exc_type: type[BaseException] | None,
        exc: BaseException | None,
        traceback: TracebackType | None,
    ) -> None:
        if self._task is not None:
            self._task.cancel()
            await asyncio.gather(self._task, return_exceptions=True)

    @override
    async def send(self, frame: bytes) -> None:
        await self._publish(UP_TOPIC, frame, COMMAND_QOS)

    @override
    def receive(self) -> AsyncIterator[bytes]:
        return self._drain(self._down)

    def receive_commands(self) -> AsyncIterator[bytes]:
        return self._drain(self._commands)

    async def publish_json(self, topic: str, payload: bytes) -> None:
        await self._publish(topic, payload, TELEMETRY_QOS)

    def _topic(self, name: str) -> str:
        return f"{self._prefix}/{name}"

    async def _publish(self, name: str, payload: bytes, qos: int) -> None:
        # the command resend loop covers frames skipped while disconnected
        if self._session is None:
            LOGGER.warning("Skipped publish on %s while disconnected from the broker", name)
            return
        await self._session.publish(self._topic(name), payload, qos)

    async def _stay_connected(self) -> None:
        while True:
            try:
                async with self._connect() as session:
                    await self._serve(session)
            except aiomqtt.MqttError as error:
                LOGGER.warning(
                    "Lost the broker connection (%s); reconnecting in %d s",
                    error,
                    self._reconnect_s,
                )
            self._session = None
            await self._clock.sleep(self._reconnect_s)

    async def _serve(self, session: MqttSession) -> None:
        LOGGER.info("Connected to broker; subscribing")
        await session.subscribe(self._topic(DOWN_TOPIC), TELEMETRY_QOS)
        await session.subscribe(self._topic(CMD_TOPIC), COMMAND_QOS)
        self._session = session
        async for topic, payload in session.messages():
            self._on_message(topic, payload)

    def _on_message(self, topic: str, payload: bytes) -> None:
        queue: asyncio.Queue[bytes] | None = {
            self._topic(DOWN_TOPIC): self._down,
            self._topic(CMD_TOPIC): self._commands,
        }.get(topic)
        if queue is None:
            LOGGER.warning("Ignored message on topic %s", topic)
            return
        queue.put_nowait(payload)

    @staticmethod
    async def _drain(queue: asyncio.Queue[bytes]) -> AsyncIterator[bytes]:
        while True:
            yield await queue.get()
