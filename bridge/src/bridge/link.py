from collections.abc import AsyncIterator
from typing import Protocol


class RocketLink(Protocol):
    async def send(self, frame: bytes) -> None: ...

    def receive(self) -> AsyncIterator[bytes]: ...
