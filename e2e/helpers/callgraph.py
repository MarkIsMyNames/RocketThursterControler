from collections.abc import Callable, Mapping
from dataclasses import dataclass


@dataclass(frozen=True)
class CallGraph:
    calls: Mapping[str, set[str]]

    def cycles(self) -> list[list[str]]:
        found: list[list[str]] = []
        done: set[str] = set()
        for start in sorted(self.calls):
            found += self._cycles_from(start, [start], done)
            done.add(start)
        return found

    def _cycles_from(self, node: str, path: list[str], done: set[str]) -> list[list[str]]:
        found: list[list[str]] = []
        for callee in sorted(self.calls.get(node, set()) - done):
            if callee == path[0]:
                found.append([*path, callee])
            elif callee not in path:
                found += self._cycles_from(callee, [*path, callee], done)
        return found

    def callers(self, name: str) -> set[str]:
        return {caller for caller, callees in self.calls.items() if name in callees}

    def paths_to_roots(
        self, name: str, stop: Callable[[str], bool], seen: frozenset[str] = frozenset()
    ) -> list[list[str]]:
        if stop(name):
            return []
        callers = self.callers(name) - seen - {name}
        if not callers:
            return [[name]]
        return [
            [name, *path]
            for caller in sorted(callers)
            for path in self.paths_to_roots(caller, stop, seen | {name})
        ]
