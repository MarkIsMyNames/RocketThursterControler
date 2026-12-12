# Agent notes

Steps a change needs that the code, README and skills don't teach.

## ESP-IDF in this environment

- `export.sh` doesn't stick in an agent shell and the bare `python` shim is blocked. Run `idf.py` as `~/.espressif/python_env/idf6.1_py3.13_env/bin/python ~/esp/esp-idf/tools/idf.py -C firmware -B build/flight <cmd>` with `IDF_PATH=~/esp/esp-idf` and `ESP_IDF_VERSION=6.1` (IDF 6's component manager crashes without it).
- Put the xtensa toolchain `esp-15.2.0_20251204` on `PATH`.
- Configuring needs `ESP_ROM_ELF_DIR` set to any path, and `WIFI_SSID`, `WIFI_PASSWORD`, `MQTT_USER` and `MQTT_PASSWORD` in the environment (dummy values are fine; `tools/gen_config.py` reads the environment or `.env`).
- "Error while generating esp_rom gdbinit" at configure time is harmless.
- Flight and bench builds use separate directories (`build/flight`, `build/bench`); never reuse one for both.

## Target-only code

- Anything under `firmware/components/drivers`, `firmware/components/tasks` and `firmware/main` can't be linted by the host clang. Build `build-host`, `build/flight` and `build/bench` first; `tools/gen_clangd_db.py` (xtensa gcc on `PATH`, `IDF_PATH`; folders and flags under `clangd` in `config.json`) then writes `build/tidy-drivers`, which the pre-commit `types` hook lints with esp-clang's clang-tidy (`idf_tools.py install esp-clang`, and `jq`).
- The pre-commit `types` hook pins the IDF version (`idf_version=`), which Renovate bumps with the CI image; it fails until `~/esp/esp-idf` is checked out at that tag, and finds the matching `~/.espressif/python_env/idf<major.minor>_py*_env` itself.

## Config changes

- A new `config.json` key needs three edits or the build and the bridge fail on an unknown or missing key: the group's model in `bridge/src/bridge/config.py`, an entry in `firmware/Kconfig` named `ROCKET_<GROUP>_<KEY>` (markcom.kconfig flattens the nesting that way), and (if host tests use it) a `group/key` in a `rocket_definitions` call in `firmware/test/CMakeLists.txt`.
- After changing `firmware/components/protocol`, rebuild `build-host` and rerun `uv run python src/bridge/build_cffi.py ../config.json` in `bridge/`; the bridge tests load the stale binding otherwise.
- markcom's own config keys (`log_level`) are not passed to Kconfig.
- Edit the timing figures in the README when a task's period, priority or core changes.

## NASA and MISRA rules

- `e2e/critical_test.py` runs markcom.critical over `firmware/critical.json` and reads `build/flight/compile_commands.json`, so build `build/flight` first.
- A new mutable file-scope variable fails rule 6 until it has an entry in the `globals` allowlist of `firmware/critical.json`; prefer a function-scope `static` or a field in the task's state struct.
- cppcheck can't parse the ESP-IDF headers, so files that include them carry 17.3 and `misra-config` deviations in `critical.json`; a finding is waived only there, with its reason, never inline.
- SafeLint can't parse `IRAM_ATTR`, `DRAM_ATTR` or `RTC_NOINIT_ATTR`: put ISR code in RAM through `firmware/linker.lf` and write RTC data as `static __attribute__((section(".rtc_noinit")))`.
- SafeLint's side-effect rule accepts I/O only in functions whose names say so (`print`, `log`, `read`, `write`, `send`, ...).
- `CHECK`, the ring, bitpack and crc16 come from markcom-c, pinned once in `firmware/markcom_c.cmake`. `check_failed` is `firmware/components/drivers/check_esp.c` on the rocket and markcom-c's stdio one on the host; both call `check_fail_safe()` (`firmware/components/core/fail_safe.c`), which calls `valve_fail_safe()`, so every valve driver and the fake valve must define it.
- ESP-IDF registry components (the valve's `espressif/servo`) are pinned in a component's `idf_component.yml` and `firmware/dependencies.lock`; one the control path calls also needs a `noflash` entry in `firmware/components/tasks/linker.lf`, or it faults while a flash write has the cache off.
- On the rocket markcom-c is the `markcom_c` IDF component, and the rocket's `ring_lock` lives in it (`ring_lock_freertos.c`): in another archive the linker can't find it after `ring.c` pulls it in.
