# Rocket engine fuel and temperature monitor

Firmware for a Firebeetle-ESP32 that measures engine temperature and fuel, drives the fuel valve and protects the engine on its own (CS4447 project). The rocket exchanges compact binary frames with the ground over MQTT; a headless Python bridge turns them into JSON for Grafana and turns JSON commands back into frames. The rocket firmware follows NASA/JPL "Power of 10" and MISRA C:2012, checked by markcom.critical.

## Requirements

- ESP-IDF v6.1.1 (xtensa toolchain esp-15.2.0_20251204)
- uv 0.13.10 or later (the bridge needs Python 3.13 or later; uv fetches it)
- CMake 3.25 or later and a host C compiler (host tests and the bridge's protocol library)
- A Firebeetle-ESP32 and the parts under "Parts and wiring"
- An MQTT broker the rocket's Wi-Fi network can reach

## Quick start

```sh
git clone https://github.com/MarkIsMyNames/RocketThursterControler && cd RocketThursterControler
uv sync
cp .env.example .env   # then fill it in
cmake -S firmware/test -B build-host && cmake --build build-host
(cd bridge && uv run python src/bridge/build_cffi.py ../config.json)
. ~/esp/esp-idf/export.sh
idf.py -C firmware -B build/flight -p /dev/ttyUSB0 flash monitor
uv run bridge
```

- The host build produces `build-host/libprotocol.so`; the bridge loads it through cffi. Rebuild both after any change under `firmware/components/protocol`.
- The firmware build runs `tools/gen_config.py`, which reads `config.json` and `.env` and writes `firmware/sdkconfig.defaults.local` (git-ignored, holds the secrets). A missing or unknown key fails the build.
- Run `uv run bridge` from the repository root; it reads `config.json` and `bridge/state.json` by relative path.
- Set `broker_uri` in `config.json` to the broker's IPv4 address (`mqtt://<ip>:1883`; the port defaults to 1883). The rocket does no DNS lookup, so `gen_config.py` and the bridge reject a host name. The committed value `mqtt://192.0.2.1:1883` is a placeholder from the documentation address range.
- `topic_prefix` is a placeholder (`cs4447/teamX/rocket`) until the lecturer gives the real one.

CI and the tests use the placeholder values in `.env.example`, so no GitHub secrets are needed. Put real values only in your own `.env`.

## Configuration

| Key or env variable | File | What it sets |
|---|---|---|
| `derate_start_c`, `derate_zero_c`, `rise_shutdown_c_per_s`, `rise_min_c` | `config.json` | Temperature limits (600 °C, 700 °C, 50 °C/s at or above 450 °C); the 750 °C over-temp line is set by the sensor hardware |
| `slew_up_pct_per_s`, `slew_down_pct_per_s` | `config.json` | Thrust slew limits (25 %/s up, 50 %/s down) |
| `tank_g`, `flow_g_per_s_full`, `low_fuel_*` | `config.json` | Fuel estimate and low-fuel switch debounce |
| `queue_*`, `profile_points`, `stats_*`, `control_period_ms`, `watchdog_timeout_ms`, `supervisor_wait_ms` | `config.json` | Queue depths, profile size, STATS sampling, control period, watchdog; `profile_points` (128), `stats_sample_period_s` (1) and `stats_samples_per_frame` (4) are fixed by the frame layout and checked at build time |
| `broker_uri`, `topic_prefix`, `mqtt_*`, `command_resend_ms` | `config.json` | MQTT broker and topics, shared by rocket and bridge |
| `bridge_state_path`, `protocol_lib_path` | `config.json` | Bridge state file and the compiled protocol library |
| `log_level` | `config.json` | Bridge log level (the firmware doesn't read it) |
| `WIFI_SSID`, `WIFI_PASSWORD` | `.env` | Wi-Fi network the rocket joins |
| `MQTT_USER`, `MQTT_PASSWORD` | `.env` | Broker credentials (rocket and bridge) |

`config.json` is committed and the ground cannot override its limits. `.env` is git-ignored; `.env.example` lists every key with a placeholder value.

## Parts and wiring

All parts come from the Arduino Zero to Hero kit, plus one Firebeetle-ESP32.

| Part | Count | Use |
|---|---|---|
| Firebeetle-ESP32 | 1 | Rocket |
| NTC thermistor 10 kΩ and 10 kΩ resistor | 1 | Engine temperature |
| SG90 micro servo | 1 | Fuel valve |
| 470 µF capacitor | 1 | Across the servo's 5 V and GND |
| Jumper wires | 3 and wiring | Umbilical, over-temp line, fuel low-level, connections |
| Breadboard | 1 | Wiring |
| USB cable | 1 | Power and console |

Pins are by GPIO number; check the D/A label on your board.

| Part | Wire | Pin |
|---|---|---|
| Thermistor divider | 3V3, 10 kΩ resistor, junction, 10 kΩ NTC, GND | Junction to GPIO36 (A0) |
| SG90 servo | Red / brown / orange | VCC (5 V from USB) / GND / GPIO25 |
| Umbilical | Jumper from the pin to GND before launch; pull it out for liftoff | GPIO27 |
| Over-temp line | Open normally; touch to GND to simulate a trip | GPIO13 |
| Fuel low-level switch | Open normally; touch to GND to simulate low fuel | GPIO26 |

- All grounds are common. GPIO27, GPIO13 and GPIO26 use the internal pull-ups.
- Power comes from USB and the servo draws up to about 250 mA. Put the 470 µF capacitor across the servo's 5 V and GND (or use a separate 5 V supply) so servo moves don't brown out the ESP32.
- Profile times are absolute mission times. The bridge's latest STATS shows the rocket's current mission time (up to a few seconds old), so start a profile a few seconds ahead.
- The mission clock survives every reset except power loss. After a power cycle it restarts at 0.
- The thermistor only reads up to about 125 °C, so on the bench the derate and rise shutdown are shown in unit tests and with the over-temp jumper.

## What to replace for a real deployment

| Area | Prototype | Real deployment |
|---|---|---|
| Engine temperature | NTC thermistor (max about 125 °C) | Type-K thermocouple and MAX31856 over SPI (its FAULT pin goes to GPIO13) |
| Over-temp line | Jumper wire, acted on by software | MAX31856 FAULT pin or bimetal switch at 750 °C that also cuts valve power in hardware, independent of the MCU |
| Fuel flow | Estimate, default coefficient | Same estimate, coefficient from test-stand firings |
| Fuel low | Jumper wire | Optical or float switch at the 2% level |
| Fuel valve | SG90 servo, no feedback | Flight-rated fast-acting valve, position feedback, spring fail-closed |
| Liftoff detect | Jumper wire | Umbilical connector breakwire |
| Link | MQTT over Wi-Fi (`link_mqtt.c`), QoS 1 for commands | Long-range telemetry radio or satellite modem (`link_radio.c`) plus a ground receiver behind the bridge's `RocketLink` |
| Link security | None | AES-GCM on every frame, both directions (encryption and integrity), using the ESP32's AES hardware: 4 B message counter sent, full 96-bit nonce = counter + direction bit + fixed salt, never reused (counter saved across resets, new key before it wraps); 12 B tag; a frame whose counter isn't newer is rejected (replay). About 16 B extra per frame |
| Redundancy | One sensor per value | Duplicate or triplicate sensors with voting |
| Watchdog | ESP-IDF task watchdog | Plus an external hardware watchdog that closes the valve |
| Power | USB | Regulated flight battery, brown-out detection |
| Cloud | MQTT on the rocket, placeholders | MQTT only on the ground, over TLS, per-device credentials |
| Thrust resolution | 7 bits, 1% steps | More bits if the valve positions finer |
| Limits | `config.json` defaults | Tuned from test-stand data |
| Testing | Unit and static checks | Hardware-in-the-loop tests and test-stand firings |

## Usage

### Flash and erase

| Command | What it does |
|---|---|
| `idf.py -C firmware -B build/flight build` | Builds the flight image |
| `idf.py -C firmware -B build/flight -p /dev/ttyUSB0 flash monitor` | Flashes the rocket and opens the console |
| `idf.py -C firmware -B build/flight -p /dev/ttyUSB0 erase-flash` | Wipes the flash, which clears FLIGHT and re-arms the board |
| `idf.py -C firmware -B build/flight size` | Prints the memory use (figures under "Timing evidence") |

FLIGHT is never cleared by the firmware. Once it is saved, every boot reports FLIGHT and leaves the liftoff interrupt unarmed, whatever the umbilical pin reads. Only `erase-flash` clears it, and the next boot is in pad mode with the liftoff interrupt armed.

### Bridge

`uv run bridge` (from the repository root) subscribes to `<topic_prefix>/down`, publishes JSON on `<topic_prefix>/stats` and `<topic_prefix>/diag`, and takes JSON commands from `<topic_prefix>/cmd`. It assigns each command an ID, publishes it on `<topic_prefix>/up` and resends it every 500 ms until the rocket acknowledges it. It survives broker disconnects.

Send a command from any MQTT client, for example:

```sh
mosquitto_pub -h <broker-ip> -u "$MQTT_USER" -P "$MQTT_PASSWORD" -q 1 \
  -t cs4447/teamX/rocket/cmd -m '{"profile": [[0.0, 0], [5.0, 40], [10.0, 100]]}'
```

| Command JSON | Effect |
|---|---|
| `{"profile": [[seconds, percent], ...]}` | Replaces the profile from its first point's time onward. Seconds are mission time in 0.1 s steps (any other value is rejected), percent is an integer 0 to 100 |
| `{"profile": []}` | Abort: clears the profile and puts the engine in ENGINE_OFF |
| `{"reset": true}` | Leaves ENGINE_OFF once the cause has gone (temperature below 600 °C, over-temp line clear) |

`sample_commands.json` holds one of each form. Unknown keys are rejected and JSON that can't be encoded is logged and dropped.

The bridge keeps its command ID counters in `bridge/state.json` (git-ignored). The rocket keeps its last IDs in RTC memory, which a power cycle clears. If you lose that file, power-cycle the rocket too, so both counters restart together; otherwise the rocket rejects the bridge's IDs as older.

## Commands

| Command | What it does |
|---|---|
| `pre-commit install` | Installs the hook that runs every check before each commit |
| `uv sync --locked` | Installs the Python dependencies for `tools` and `bridge` |
| `cmake -S firmware/test -B build-host` | Configures the host build (Unity tests, protocol library) |
| `cmake --build build-host` | Builds the host tests |
| `ctest --test-dir build-host --output-on-failure` | Runs the firmware unit tests on the host (Unity) |
| `gcovr --root firmware --object-directory build-host --filter 'firmware/components/(core\|protocol\|tasks)/' --exclude '.*_test\.c$' --fail-under-line 85` | Firmware coverage gate, 85% (gcovr) |
| `uv run pytest -q` | Python unit tests with the 85% coverage gate, run in `tools` and in `bridge` (pytest) |
| `uv run pytest -q` in `e2e` | NASA Power of 10 and MISRA C checks over the firmware (markcom.critical, after the flight build) |
| `uv run ruff check .` | Python lint (ruff), run in `tools` and in `bridge` |
| `uv run ruff format --check .` | Python format check (ruff) |
| `uv run mypy` | Strict Python type check (mypy) |
| `uv run bandit -q -c pyproject.toml -r . -x ./.venv` | Python security scan (bandit) |
| `uv run pip-audit` | Python dependency audit (pip-audit) |
| `idf.py -C firmware -B build/bench -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.local;sdkconfig.bench" build` | Builds the bench configuration with `-Werror` |
| `tools/tidy_drivers.sh` | clang-tidy for target-only code with Espressif's clang (needs both firmware builds first) |
| `clang-tidy -p build-host --quiet` | Static analysis of the host-built sources (clang-tidy) |
| `cppcheck --enable=all --error-exitcode=1 --quiet --project=build-host/compile_commands.json` | Static analysis (cppcheck) |
| `clang-format --dry-run --Werror` | C format check (clang-format) |

The commands as CI runs them, with all arguments, are in `.github/workflows/ci.yml` and `.pre-commit-config.yaml`. The Python commands run inside `tools` or `bridge`.

## Timing evidence

### Memory

`idf.py size` on the flight build:

| Region | Used |
|---|---|
| Flash code | 598,410 B |
| Flash data | 113,808 B |
| IRAM | 106,042 B (80.9%) |
| DRAM | 67,036 B (37.1%) |
| Image | 834,996 B |

### Response-time analysis

These are estimates from reading the code, not measurements. Method:

- WCET is counted from the compiled control path (cycles per operation at 240 MHz, set by `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240` in `firmware/sdkconfig.defaults`) with a 2x margin.
- ADC time is an assumption of 30 µs per conversion (8 per cycle), because that code is ESP-IDF's. Wi-Fi, lwIP and `esp_timer` interference on core 0 is an assumed 5 ms burst, also not measured.
- FreeRTOS runs at 100 Hz (10 ms tick), so delays are whole ticks; the 20 ms fuel read delay can take 10 to 20 ms.
- The safety deadline of 1 ms (edge to valve closed) is a choice made for this analysis; the spec gives none.
- The GPIO interrupt service is installed from `app_main`, which runs on core 0, so the three GPIO ISRs run on core 0 and wake the core 1 tasks across cores.

| Task | Core | Priority | Period or trigger | Estimated WCET | Deadline | Predicted worst-case response | CPU % measured (fill in) |
|---|---|---|---|---|---|---|---|
| safety | 1 | 24 | Over-temp falling edge; while locked, every 1 s | 0.07 ms (lock); 0.02 ms (hold wake-up) | 1 ms | 0.09 ms = ISR and cross-core wake 0.003 + blocking by the valve critical section 0.017 + WCET 0.07 | |
| control | 1 | 20 | Every 10 ms | 0.55 ms; 0.62 ms with a 128-point SET_PROFILE merge | 10 ms | 0.71 ms = WCET 0.62 + one safety run 0.07 + critical-section blocking 0.017 + tick ISR 0.007 | |
| link | 0 | 12 | Frame received, or 100 ms receive timeout | 0.33 ms | 1 s (alive bit) | 5.3 ms = WCET 0.33 + Wi-Fi, lwIP and `esp_timer` burst 5.0 | |
| stats | 0 | 8 | 1 s software timer | 0.10 ms; 3.2 ms once, with the FLIGHT NVS write | 1 s (next sample) | 5.5 ms = WCET 0.10 + one link run 0.33 + Wi-Fi burst 5.0 + ISRs 0.03 | |
| fuel | 0 | 6 | Low-fuel falling edge, then every 20 ms while reading | 0.02 ms | 20 ms (next read) | 5.5 ms = WCET 0.02 + stats 0.10 + link 0.33 + Wi-Fi burst 5.0 | |
| supervisor | 0 | 1 | About every 1 s, when every alive bit is set | 0.04 ms | 1 s (half the 2 s watchdog) | 5.5 ms = WCET 0.04 + fuel 0.02 + stats 0.10 + link 0.33 + Wi-Fi burst 5.0 | |

Control WCET splits into about 0.48 ms for the eight ADC conversions (with margin) and 0.07 ms for the rest of the cycle (thermistor maths, engine step, profile lookup, servo write, fuel integration, RTC save). Every predicted response is under its deadline; the tightest is fuel at 5.5 ms against 20 ms.

| Core | Tasks | Utilisation | Rate-monotonic bound |
|---|---|---|---|
| 1 | safety (0.07 ms per 1 s), control (0.62 ms per 10 ms) | 6.21% | 82.8% (n = 2) |
| 0 | link (0.33 ms per 100 ms), stats (0.10 ms per 1 s), fuel (0.02 ms per 20 ms), supervisor (0.04 ms per 1 s) | 0.44% | 75.7% (n = 4) |
| All six on one core, worst case | | 6.65% | 73.5% (n = 6) |

Utilisation excludes Wi-Fi and lwIP, which the bench build below measures. The priorities are not strictly rate-monotonic (safety is above control by design; stats sits above the faster fuel task), so the bound is only a cross-check and the response-time table is the argument.

### Flash writes

On the ESP32 a flash write (NVS) pauses the other core whatever the code's placement: the flash driver stalls both cores while it works. Safety and control sit in IRAM and DRAM (`firmware/components/tasks/linker.lf`), so they can run while the cache is off, but they still stop for the length of the write, and the ADC and LEDC calls they make live in flash. The only flash write is FLIGHT, once at liftoff; accepted commands write RTC memory, not flash. A write is typically a few milliseconds; an NVS page change erases a 4 KB sector, which can take tens of milliseconds. So the worst-case control stall is the length of that one FLIGHT write, at most one sector erase, and it happens once, at liftoff; for that long control misses its 10 ms cycles and the valve holds its last position. These durations are typical values, not measured on this board.

### Measure the per-task CPU column

1. Build the bench configuration (it sets `CONFIG_ROCKET_TIMING_BENCH`, which swaps `timing_off.c` for `timing_bench.c`):
   `idf.py -C firmware -B build/bench -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.local;sdkconfig.bench" build`
2. Flash it and open the console:
   `idf.py -C firmware -B build/bench -p /dev/ttyUSB0 flash monitor`
3. Leave the rocket running for a minute with the bridge connected. The stats task prints the `vTaskGetRunTimeStats()` table every 4 s.
4. Copy the last table (task name, absolute time, percentage) into the "CPU % measured" column above, and compare the percentages with the utilisation figures.
5. Flash the flight build again (`build/flight`) afterwards; the bench build is not for flight.

## Rocket tasks

| Task | Core | What it does |
|---|---|---|
| safety | 1 | On the over-temp interrupt locks the valve closed, re-checks the line every 30 s, unlocks once it clears |
| control | 1 | Every 10 ms reads temperature, applies the profile, derating and slew limit, drives the servo, integrates fuel |
| link | 0 | Sends frames and receives commands, checks them, saves accepted IDs, sends acknowledgements |
| stats | 0 | Takes one sample a second, sends a STATS frame every 4 s, saves FLIGHT after liftoff |
| fuel | 0 | Debounces the low-fuel switch after its interrupt |
| supervisor | 0 | Feeds the watchdog only while every task's alive bit is set |
