#!/usr/bin/env bash
# Clears FLIGHT (liftoff) by erasing the flash, then flashes the rocket again.
# Run from the repository root with the board plugged in and the umbilical jumper (row 5 -> GND) in:
#   bash docs/rearm_board.sh
set -euo pipefail

PORT=${PORT:-/dev/ttyUSB0}
export IDF_PATH="$HOME/esp/esp-idf" ESP_IDF_VERSION=6.1 ESP_ROM_ELF_DIR="$HOME/.espressif/tools/esp-rom-elfs"
export PATH="$HOME/.espressif/tools/xtensa-esp-elf/esp-15.2.0_20251204/xtensa-esp-elf/bin:$PATH"
IDF=("$HOME/.espressif/python_env/idf6.1_py3.14_env/bin/python" "$IDF_PATH/tools/idf.py" -C firmware -B build/flight -p "$PORT")

if [[ ! -e "$PORT" ]]; then
  echo "$PORT not found. In Windows PowerShell: usbipd list, then usbipd attach --wsl --busid <BUSID> (the CH340)." >&2
  exit 1
fi
"${IDF[@]}" erase-flash
"${IDF[@]}" flash
echo "Re-armed: FLIGHT cleared. The board restarts and reconnects within about 10 s (press RST if it doesn't)."
