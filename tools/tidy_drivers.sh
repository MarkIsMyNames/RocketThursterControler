#!/usr/bin/env bash
# clang-tidy for firmware/components/drivers, tasks, core/ring_lock_freertos.c and main with Espressif's clang (stock clang can't parse xtensa inline asm).
# Needs build/flight and build/bench built first, the xtensa gcc on PATH, and esp-clang installed by idf_tools.py.
set -euo pipefail

tools_path="${IDF_TOOLS_PATH:-$HOME/.espressif}"
tidy=$(find "$tools_path/tools/esp-clang" -path '*/esp-clang/bin/clang-tidy' -type f | sort | tail -n 1)
sysroot_include="$(xtensa-esp32-elf-gcc -print-sysroot)/include"
out=build/tidy-drivers
mkdir -p "$out"

# ESP-IDF and vendored coreMQTT headers become system headers; the toolchain's generic xtensa config goes last so the esp32 one wins
jq -s --arg tc "$sysroot_include" --arg idf "${IDF_PATH%/}/" '
  [.[][] | select(.file | test("/components/(drivers|tasks)/|/components/core/ring_lock_freertos[.]c$|/firmware/main/"))] | unique_by(.file)
  | map(.command |= (split(" ")
      | map(select(test("^-(mlongcalls|fno-shrink-wrap|fno-tree-switch-conversion|fstrict-volatile-bitfields|fno-jump-tables|Wno-old-style-declaration)$") | not))
      | map(if startswith("-I" + $idf) or (startswith("-I") and test("/components/coremqtt/")) then "-isystem" + .[2:] else . end)
      | .[0] = "clang --target=xtensa-esp-elf -mcpu=esp32 -idirafter " + $tc
      | join(" ")))' build/flight/compile_commands.json build/bench/compile_commands.json >"$out/compile_commands.json"

jq -r '.[].file' "$out/compile_commands.json" | xargs -r "$tidy" -p "$out" --quiet --warnings-as-errors='*'
