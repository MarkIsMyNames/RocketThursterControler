import logging
from pathlib import Path
from typing import Final

from pydantic import BaseModel, ConfigDict, Field

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)
PROFILE_ID_MODULUS: Final[int] = 1 << 16
RESET_ID_MODULUS: Final[int] = 1 << 8
TEMP_SUFFIX: Final[str] = ".tmp"


class IdCounters(BaseModel):
    model_config = ConfigDict(frozen=True, extra="forbid")

    profile_id: int = Field(ge=0, lt=PROFILE_ID_MODULUS)
    reset_id: int = Field(ge=0, lt=RESET_ID_MODULUS)


class IdState:
    def __init__(self, path: Path) -> None:
        self._path: Path = path
        self._counters: IdCounters = self._load(path)

    def next_profile_id(self) -> int:
        next_id: int = (self._counters.profile_id + 1) % PROFILE_ID_MODULUS
        self._save(self._counters.model_copy(update={"profile_id": next_id}))
        return next_id

    def next_reset_id(self) -> int:
        next_id: int = (self._counters.reset_id + 1) % RESET_ID_MODULUS
        self._save(self._counters.model_copy(update={"reset_id": next_id}))
        return next_id

    @staticmethod
    def _load(path: Path) -> IdCounters:
        if not path.exists():
            LOGGER.warning("No state file at %s; command IDs start at zero", path)
            return IdCounters(profile_id=0, reset_id=0)
        return IdCounters.model_validate_json(path.read_text(encoding="utf-8"))

    def _save(self, counters: IdCounters) -> None:
        temp: Path = self._path.with_name(self._path.name + TEMP_SUFFIX)
        temp.write_text(counters.model_dump_json(), encoding="utf-8")
        # replace is atomic, so a crash mid-write can't corrupt the counters
        Path(temp).replace(self._path)
        self._counters = counters
        LOGGER.info("Saved command IDs %s to %s", counters, self._path)
