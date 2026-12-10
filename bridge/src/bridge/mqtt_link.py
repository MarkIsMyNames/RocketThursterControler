import asyncio
import logging
from collections.abc import AsyncIterator, Callable
from types import TracebackType
from typing import Final, Protocol, Self, override

from paho.mqtt.client import Client, ConnectFlags, MQTTMessage
from paho.mqtt.enums import CallbackAPIVersion
from paho.mqtt.properties import Properties
from paho.mqtt.reasoncodes import ReasonCode

from bridge.config import BridgeSecrets, RocketConfig
from bridge.link import RocketLink

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)
QOS_AT_MOST_ONCE: Final[int] = 0
QOS_AT_LEAST_ONCE: Final[int] = 1
DOWN_TOPIC: Final[str] = "down"
UP_TOPIC: Final[str] = "up"
CMD_TOPIC: Final[str] = "cmd"
STATS_TOPIC: Final[str] = "stats"
DIAG_TOPIC: Final[str] = "diag"
CLIENT_ID_SUFFIX: Final[str] = "-bridge"


class MqttClient(Protocol):
    def start(
        self, on_connect: Callable[[], None], on_message: Callable[[str, bytes], None]
    ) -> None: ...

    def subscribe(self, topic: str, qos: int) -> None: ...

    def publish(self, topic: str, payload: bytes, qos: int) -> None: ...

    def stop(self) -> None: ...


class PahoMqttClient(MqttClient):
    def __init__(
        self,
        cfg: RocketConfig,
        secrets: BridgeSecrets,
        factory: Callable[[CallbackAPIVersion, str], Client],
    ) -> None:
        self._host: str
        self._port: int
        self._host, self._port = cfg.broker_address()
        self._keepalive_s: int = cfg.mqtt_keepalive_s
        self._client: Client = factory(
            CallbackAPIVersion.VERSION2, cfg.topic_prefix + CLIENT_ID_SUFFIX
        )
        self._client.username_pw_set(
            secrets.mqtt_user.get_secret_value(), secrets.mqtt_password.get_secret_value()
        )
        self._client.reconnect_delay_set(cfg.mqtt_reconnect_s, cfg.mqtt_reconnect_s)

    @override
    def start(
        self, on_connect: Callable[[], None], on_message: Callable[[str, bytes], None]
    ) -> None:
        def connected(
            _client: Client,
            _userdata: None,
            _flags: ConnectFlags,
            _reason: ReasonCode,
            _properties: Properties | None,
        ) -> None:
            on_connect()

        def received(_client: Client, _userdata: None, message: MQTTMessage) -> None:
            on_message(message.topic, bytes(message.payload))

        self._client.on_connect = connected
        self._client.on_message = received
        # async connect keeps retrying in the loop thread, so a broker outage at start is survived
        self._client.connect_async(self._host, self._port, self._keepalive_s)
        self._client.loop_start()

    @override
    def subscribe(self, topic: str, qos: int) -> None:
        self._client.subscribe(topic, qos)

    @override
    def publish(self, topic: str, payload: bytes, qos: int) -> None:
        # paho queues without bound while disconnected; the command resend loop covers the gap
        if not self._client.is_connected():
            LOGGER.warning("Skipped publish on %s while disconnected from the broker", topic)
            return
        self._client.publish(topic, payload, qos)

    @override
    def stop(self) -> None:
        self._client.disconnect()
        self._client.loop_stop()


class MqttRocketLink(RocketLink):
    def __init__(self, cfg: RocketConfig, client: MqttClient) -> None:
        self._prefix: str = cfg.topic_prefix
        self._client: MqttClient = client
        self._down: asyncio.Queue[bytes] = asyncio.Queue()
        self._commands: asyncio.Queue[bytes] = asyncio.Queue()
        self._loop: asyncio.AbstractEventLoop | None = None

    async def __aenter__(self) -> Self:
        self._loop = asyncio.get_running_loop()
        self._client.start(self._on_connect, self._on_message)
        return self

    async def __aexit__(
        self,
        exc_type: type[BaseException] | None,
        exc: BaseException | None,
        traceback: TracebackType | None,
    ) -> None:
        self._client.stop()

    @override
    async def send(self, frame: bytes) -> None:
        self._client.publish(self._topic(UP_TOPIC), frame, QOS_AT_LEAST_ONCE)

    @override
    def receive(self) -> AsyncIterator[bytes]:
        return self._drain(self._down)

    def receive_commands(self) -> AsyncIterator[bytes]:
        return self._drain(self._commands)

    def publish_json(self, topic: str, payload: bytes) -> None:
        self._client.publish(self._topic(topic), payload, QOS_AT_MOST_ONCE)

    def _topic(self, name: str) -> str:
        return f"{self._prefix}/{name}"

    def _on_connect(self) -> None:
        LOGGER.info("Connected to broker; subscribing")
        self._client.subscribe(self._topic(DOWN_TOPIC), QOS_AT_MOST_ONCE)
        self._client.subscribe(self._topic(CMD_TOPIC), QOS_AT_LEAST_ONCE)

    def _on_message(self, topic: str, payload: bytes) -> None:
        queue: asyncio.Queue[bytes] | None = {
            self._topic(DOWN_TOPIC): self._down,
            self._topic(CMD_TOPIC): self._commands,
        }.get(topic)
        if queue is None or self._loop is None:
            LOGGER.warning("Ignored message on topic %s", topic)
            return
        # paho calls from its own thread
        self._loop.call_soon_threadsafe(queue.put_nowait, payload)

    @staticmethod
    async def _drain(queue: asyncio.Queue[bytes]) -> AsyncIterator[bytes]:
        while True:
            yield await queue.get()
