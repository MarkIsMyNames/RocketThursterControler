import asyncio
import json
import logging
from decimal import Decimal
from pathlib import Path
from typing import Final

from markcom.runner import run

from bridge.codec import DiagFrame, Frame, ProfileAck, ProtocolLib, ResetAck, StatsFrame
from bridge.commands import Clock, CommandSender, SystemClock
from bridge.config import BridgeSecrets, Mqtt, RocketConfig
from bridge.convert import TimeUnwrapper, diag_to_json, stats_to_json
from bridge.mqtt_link import Connect, MqttRocketLink, aiomqtt_connect
from bridge.state import IdState

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)
CONFIG_PATH: Final[Path] = Path("config.json")
MS_PER_SECOND: Final[int] = 1000


class Bridge:
    def __init__(
        self, link: MqttRocketLink, sender: CommandSender, clock: Clock, mqtt: Mqtt
    ) -> None:
        self._mqtt: Mqtt = mqtt
        self._link: MqttRocketLink = link
        self._sender: CommandSender = sender
        self._clock: Clock = clock
        self._unwrap: TimeUnwrapper = TimeUnwrapper()

    async def pump_down(self, lib: ProtocolLib) -> None:
        async for payload in self._link.receive():
            frame: Frame | None = lib.decode(payload)
            if frame is not None:
                await self._route(frame)

    async def pump_commands(self) -> None:
        async for payload in self._link.receive_commands():
            try:
                # Decimal keeps the JSON digits, so a time off the 0.1 s grid can't round onto it
                command: object = json.loads(payload, parse_float=Decimal)
            except ValueError:
                LOGGER.warning("Dropped command that is not JSON")
                continue
            if isinstance(command, dict):
                await self._sender.submit(command)
            else:
                LOGGER.warning("Dropped command that is not a JSON object")

    async def _route(self, frame: Frame) -> None:
        match frame:
            case StatsFrame():
                for sample in stats_to_json(frame, self._unwrap, self._clock.now()):
                    await self._publish(self._mqtt.stats_topic, sample)
            case DiagFrame():
                self._unwrap.on_diag(frame)
                await self._publish(self._mqtt.diag_topic, diag_to_json(frame, self._clock.now()))
            case ProfileAck() | ResetAck():
                self._sender.on_ack(frame)
            case _:
                LOGGER.warning("Ignored frame of unexpected kind %s", type(frame).__name__)

    async def _publish(self, topic: str, body: dict[str, object]) -> None:
        await self._link.publish_json(topic, json.dumps(body).encode())


async def run_bridge(
    config: RocketConfig, connect: Connect, lib: ProtocolLib, state: IdState, clock: Clock
) -> None:
    link: MqttRocketLink = MqttRocketLink(config, connect, clock)
    async with (
        link,
        CommandSender(
            link, lib, state, clock, config.mqtt.command_resend_ms / MS_PER_SECOND
        ) as sender,
        asyncio.TaskGroup() as group,
    ):
        bridge: Bridge = Bridge(link, sender, clock, config.mqtt)
        group.create_task(bridge.pump_down(lib))
        group.create_task(bridge.pump_commands())


def start(config: RocketConfig, secrets: BridgeSecrets) -> None:
    asyncio.run(
        run_bridge(
            config,
            aiomqtt_connect(config, secrets),
            ProtocolLib(),
            IdState(Path(config.bridge.state_path)),
            SystemClock(),
        )
    )


def main() -> None:
    run(start, CONFIG_PATH, RocketConfig, BridgeSecrets)
