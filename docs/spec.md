# Spec: Rocket engine fuel + temperature monitor (CS4447)

## Goal

Rocket engine controller on Firebeetle-ESP32 (ESP-IDF, FreeRTOS, C).
Measures engine temperature and fuel, drives the fuel valve, protects the engine on its own.
For the demo, the rocket exchanges compact binary frames with the ground over MQTT (Wi-Fi to the ISE broker), standing in for a real radio link. A headless ground bridge converts between those frames and JSON: Grafana shows the stats and commands are published as JSON from any MQTT client. The link sits behind one interface, so a radio replaces MQTT in a real deployment without changing anything else.
Rocket firmware follows NASA/JPL "Power of 10"; every rule has an automated test.

## System

```mermaid
flowchart TD
  subgraph HW["Rocket hardware"]
    UMB["Umbilical breakwire - GPIO27, pull-up, rising edge"]
    OTL["Over-temp interlock line - GPIO13, pull-up, falling edge"]
    THERM["NTC thermistor divider - GPIO36 (A0), ADC1 channel 0"]
    SERVO["SG90 servo = fuel valve - GPIO25 (D2), LEDC PWM 50 Hz"]
    LVL["Fuel low-level switch - GPIO26, pull-up, active low, falling edge"]
  end
  subgraph Rocket["Rocket Firebeetle software"]
    ISR_L["liftoff GPIO ISR"]
    ISR_T["over-temp GPIO ISR"]
    ISR_F["low-fuel GPIO ISR"]
    SAFETY["safety task, prio 24"]
    CTRL["control task, prio 20, every 10 ms"]
    LINK["link task, prio 12 (MQTT now, radio later)"]
    STATS["stats task, prio 8"]
    FUEL["fuel task, prio 6"]
    SUP["supervisor task, prio 1"]
    TMR["1 s software timer"]
    WDT["ESP-IDF task watchdog"]
  end
  BROKER["ISE mosquitto broker"]
  BRIDGE["ground bridge (Python, headless)"]
  GRAF["Grafana"]

  UMB -->|edge interrupt| ISR_L
  OTL -->|edge interrupt| ISR_T
  ISR_L -->|notify LIFTOFF| CTRL
  ISR_T -->|notify OVERTEMP| SAFETY
  THERM -->|ADC read each cycle| CTRL
  LVL -->|edge interrupt| ISR_F
  ISR_F -->|notify| FUEL
  LVL -->|read every 20 ms while confirming| FUEL
  FUEL -->|notify LOW_FUEL| STATS
  SAFETY -->|lock valve closed| SERVO
  SAFETY -->|notify shutdown or recovered| STATS
  CTRL -->|valve position| SERVO
  CTRL -->|status queue| STATS
  TMR -->|notify every 1 s| STATS
  CTRL -.->|alive bit| SUP
  LINK -.->|alive bit| SUP
  STATS -.->|alive bit| SUP
  FUEL -.->|alive bit, while reading only| SUP
  SAFETY -.->|alive bit, shutdown only| SUP
  SUP -->|feed| WDT
  STATS -->|frame queue| LINK
  LINK -->|command queue| CTRL
  CTRL -->|result queue| LINK
  LINK -->|binary frames on down topic| BROKER
  BROKER -->|binary commands on up topic| LINK
  BROKER -->|down topic| BRIDGE
  BRIDGE -->|up topic| BROKER
  BRIDGE -->|JSON stats and diag topics| BROKER
  BROKER -->|JSON cmd topic| BRIDGE
  BROKER -->|stats topic| GRAF
```

## Limits

Set in `config.json`; the ground cannot override them.

| Limit | Value |
|---|---|
| Derate starts (warn) | 600 °C |
| Derate reaches 0 % thrust | 700 °C |
| Hardware over-temp line trips (set by the sensor hardware, not `config.json`) | 750 °C |
| Temperature rise shutdown | ≥ 50 °C/s over the last 1 s, at or above 450 °C -> ENGINE_OFF |
| Slew | 25 %/s up, 50 %/s down |
| Critical shutdown re-check | every 30 s |
| Tank / flow | 5000 g; 50 g/s at 100 % valve |
| Low-fuel switch | 2 % level (where the switch is mounted, not `config.json`); after its interrupt, low after 10 low readings in a row (20 ms apart), clear after 10 high |
| STATS | sampled every 1 s, 4 samples per frame (sent every 4 s) |
| Watchdog | 2 s timeout; supervisor waits up to 1.5 s for all alive bits |
| Profile | 128 points |
| Queue depths | status 4; frame (stats -> link, also the outage buffer, about 4 min) 64; command 8; result (control -> link, SET_PROFILE ID + accepted + points) 16 |

## Rocket tasks

| Task | Core | Job |
|---|---|---|
| safety | 1 | on over-temp notify: locks the valve closed with `valve_lock()` (later `valve_set` calls ignored); while locked, sets its alive bit every 1 s and re-checks the line at the re-check interval; once clear, `valve_unlock()`, then drops over-temp notifications left from the locked time and reads the line again (tripped -> locks again) |
| control | 1 | reads temperature (sensor fault if out of range), checks SET_PROFILE IDs, merges profiles and posts each profile result on the result queue, handles liftoff, checks `valve_is_locked()` each cycle, calculates thrust, sets servo, integrates fuel from boot |
| link | 0 | sends frames and receives commands via `link_send` / `link_recv`; while disconnected, frames wait in the frame queue (sent oldest first); checks command frames, keeps accepted IDs in RTC memory and sends ACKs (see Commands); sets its alive bit on anything received and at least every 1 s |
| stats | 0 | takes STATS samples and sends STATS frames; saves FLIGHT to NVS once after liftoff |
| fuel | 0 | sleeps until the low-fuel interrupt (the interrupt is edge-only, so a switch already low at boot or when the interrupt is re-enabled wakes it too), then disables it and reads the switch every 20 ms. Before confirming: any high reading -> re-enable the interrupt and sleep. 10 low in a row -> low fuel, notify stats, keep reading. After confirming: 10 high in a row -> clear (it was a fluke), notify stats, re-enable the interrupt and sleep. Sets its alive bit only while reading |
| supervisor | 0 | blocks in `xEventGroupWaitBits` (wait for all, clear on exit) for the alive bits of control, link and stats, plus safety while locked and fuel while reading (each sets its bit once more as it goes back to sleep, so a wait already in progress still completes); all set -> feeds the watchdog; timeout -> no feed, so the watchdog reboots the board |

- ISRs (liftoff, over-temp, low fuel) only call `vTaskNotifyGiveFromISR`; the liftoff ISR fires once, then stays disabled.
- Safety and fuel notify stats with `xTaskNotify` event bits (never block).
- Status queue (control -> stats): control keeps the max temperature over its own cycles and posts one summary per second (thrust, max temp, fuel left, sensor fault); stats takes it each sample.
- Queues full: status and frame queues drop the oldest; command queue: see Commands.
- Temperature: ADC1, 12 dB attenuation, eFuse calibration (`adc_cali` line fitting), mean of 8 samples, behind a `temp_source` interface. Sensor fault = divider voltage outside the valid range in `config.json` (open or shorted sensor).
- Fuel left = tank − ∑(valve position × flow coefficient × cycle time); reported only. Low fuel never stops the engine.
- Safety and control code and data in IRAM/DRAM, so they don't fault while the cache is off. A flash write still stalls both cores (the flash driver pauses the other core); the only one is FLIGHT, written once at liftoff, so control can stall for that one write.
- `app_main` starts drivers, queues and the link, then creates the tasks.
- `link_mqtt.c` uses coreMQTT (FreeRTOS's MQTT client, no heap) with static buffers over ESP-IDF's `tcp_transport` (plain TCP, connect bounded by a timeout), and parses the broker URI with ESP-IDF's `http_parser`; only ESP-IDF's own Wi-Fi, lwIP and transport code allocates.
- Interfaces are link-time: a header declares the functions, each implementation is its own `.c` file, and Kconfig picks which one CMake compiles. No function pointers (NASA rule 9) and no `#if`.

| Interface | Functions | Demo implementation | Real deployment |
|---|---|---|---|
| `link.h` | `link_send`, `link_recv` | `link_mqtt.c` | `link_radio.c` |
| `temp_source.h` | `temp_read` | `temp_thermistor.c` | `temp_max31856.c` |
| `valve.h` | `valve_set`, `valve_lock`, `valve_unlock`, `valve_is_locked`, `valve_fail_safe` | `valve_sg90.c` | flight valve driver |
| `fuel_level.h` | `fuel_level_is_low` | `fuel_level_gpio.c` | same, real switch |
| `store.h` | `store_load`, `store_set_flight` (FLIGHT) | `store_nvs.c` | same |
| `timing.h` | `timing_report` | `timing_off.c` (flight, empty), `timing_bench.c` (bench, prints `vTaskGetRunTimeStats()`) | `timing_off.c` |

- Messages are tagged unions: `frame_t { frame_type_t type; union { stats_t stats; profile_ack_t profile_ack; reset_ack_t reset_ack; diag_t diag; set_profile_t set_profile; reset_t reset; } body; }`. `bitpack` encodes and decodes `frame_t`; code switches on `type`, with every case handled (`-Wswitch-enum`). A new message type is one enum value, one struct and one case.
- Ground bridge uses the same C `protocol` library through cffi; its own code only maps decoded frames to JSON. `RocketLink` protocol class for the link.

## Boot and reset

- Mission clock: 0.1 s ticks counted from `esp_timer` (crystal-accurate) and copied to RTC memory every control cycle. At boot it continues from the saved value plus the reboot gap measured by the RTC timer, so it survives every reset except power loss. All profile and STATS times use it.
- Profile buffer: kept in RTC memory (`RTC_NOINIT_ATTR`, never cleared), so it survives the same resets. At boot it is treated as empty after a power-on or brown-out reset (memory holds garbage), if its layout version (which includes the sizes of the profile and command-ID structs) doesn't match the firmware, or if any point is invalid (thrust over 100, more than 128 points, times not strictly rising).
- Last command IDs (SET_PROFILE 16-bit, RESET 8-bit): kept in RTC memory beside the profile and cleared with it; after a clear there is no last ID and the next command counts as new. Accepting a command writes no flash.
- Servo boots closed; every boot starts in ENGINE_OFF.
- FLIGHT is never cleared by firmware. Once saved, every boot is in flight mode with the liftoff ISR unarmed, whatever the umbilical pin reads; only `idf.py erase-flash` clears it, so the next boot is in pad mode with the liftoff ISR armed.
- Reset reason (`esp_reset_reason`) sent once in DIAG at boot.

## Engine states

| State | Owner | Entered on | Behaviour |
|---|---|---|---|
| NOMINAL | control | RESET from ENGINE_OFF | thrust follows the calculation below |
| ENGINE_OFF | control | abort, sensor fault, temperature rising ≥ 50 °C/s (at or above 450 °C), boot, valve locked (cause clears when unlocked) | valve closed at once; RESET (pad or flight) accepted once the cause is gone (abort and boot are cleared by the RESET itself), T < 600 °C and the over-temp line reads clear, then thrust starts at 0 % and slews up to the profile |
| CRITICAL_SHUTDOWN | safety | over-temp line tripped | valve locked closed (`valve_is_locked()`) until the line clears |

## Thrust calculation (control, every cycle)

1. Target = the profile point active at the current mission time; no point -> 0.
2. Maximum thrust from temperature: 600–700 °C, maximum falls linearly from 100 % to 0 % (e.g. 90 % at 610 °C, 50 % at 650 °C). Thrust = min(target, maximum), so a target below the maximum is unchanged.
3. Slew limit moves actual thrust toward the result; not applied in ENGINE_OFF.

Profile buffer (sliding, 128 points, kept as in Boot and reset):
- Points are (mission time, thrust %); passed points are removed, except the active one.
- Merging: see SET_PROFILE under Commands; a first point in the past takes effect at once.
- Empty SET_PROFILE = abort: clears the buffer and enters ENGINE_OFF.
- Built in a spare static buffer and swapped in at the start of a control cycle.

## Protocol (same frames on any link)

Frame: `header u8 | payload | CRC u16`, bit-packed LSB-first.
- One implementation for both sides: the `protocol` C component (bitpack, CRC, `frame_t` encode/decode) is compiled into the rocket firmware and, on the host, into a shared library that the bridge loads with cffi. There is no second protocol implementation in Python.
- CRC: CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over header and payload, sent little-endian.
- Header: version 4 bits (this protocol = 0000) | type 4 bits. Wrong version, unknown type or bad CRC -> dropped.
- Payload size is fixed per type, except SET_PROFILE: 5 B = empty (abort), otherwise point count = 1 + (frame length − 9) / 3.
- Largest frame 390 B (a full 128-point profile); a radio link with smaller packets must split frames.

| Type | Direction | Payload (bits) | Total (bytes) |
|---|---|---|---|
| 0 STATS | rocket -> ground | frame time 11, FLIGHT 1, then 4 samples × (thrust 7, max temp 8, fuel left 7, flags 3) = 112 bits | 17 |
| 1 PROFILE_ACK | rocket -> ground | command ID 16, accepted 1, points − 1 in 7 bits | 6 |
| 2 RESET_ACK | rocket -> ground | reset ID 8 | 4 |
| 3 DIAG | rocket -> ground | reset reason 4, reserved 4 | 4 |
| 4 SET_PROFILE | ground -> rocket | command ID 16; first point (time 25, thrust 7); each later point (gap 17, thrust 7) | ≤ 390 |
| 5 RESET | ground -> rocket | reset ID 8 | 4 |

Encodings:
- Thrust: 0–100 % (101–127 invalid).
- PROFILE_ACK: accepted bit 0 = rejected (points field ignored); 1 = accepted, points field = accepted points − 1 (0–127 = 1–128 points). For an accepted abort (empty profile) the points field is ignored.
- Temperature: 8 bits in 4 °C steps (0–1020 °C), matching a type-K thermocouple's accuracy (about ±0.75 %, ±5 °C at 700 °C); max temp = highest reading since the previous sample.
- Engine off (ENGINE_OFF or CRITICAL_SHUTDOWN) shows as thrust 0.
- Profile times: 0.1 s steps; first point is absolute mission time, later points are gaps from the previous point (> 0).
- STATS frame time: mission time of the first sample in 4 s steps, rounded down (11 bits), wraps every 8192 s (about 2.3 h); samples are at +0, +1, +2, +3 s; the ground unwraps it. Stats counts samples, four per frame, so a late timer tick can't move a sample into another frame.
- Flags (true at the time of the sample): low fuel, no profile, sensor fault.

Commands (at least once, newest wins):
- The bridge resends each command every 500 ms until ACKed (MQTT QoS 1 also redelivers); sending a SET_PROFILE cancels any RESET still being resent, so a late RESET can't follow an abort.
- SET_PROFILE has a 16-bit ID, RESET an 8-bit one, each from its own wrapping counter. Newer = (new − last) mod 2^n in 1 to 2^(n−1) − 1.
- Link task: frame-level checks only (thrust > 100, zero gap, leftover bytes, more than 128 points in the frame) -> PROFILE_ACK rejected at once. A SET_PROFILE longer than 390 B (up to the 512 B the link reads) can't be CRC-checked, so its header and ID alone get it rejected. Command queue full -> no ACK, so the bridge resends.
- RESET (link task): older or repeated ID -> RESET_ACK only; otherwise queue it, keep the ID in RTC memory, send RESET_ACK.
- SET_PROFILE (control task): older ID -> rejected; repeated ID -> same result again without acting; otherwise replaces every point from its first point's time onward (keeping earlier ones) with as many of its points as fit in 128, in order; if none fit -> rejected, buffer unchanged. Posts {ID, result} on the result queue; a count below the points sent tells the ground to send the rest later.
- Link task, on a profile result: accepted and new -> keep the ID in RTC memory; then send PROFILE_ACK.
- Last IDs survive resets: RTC memory on the rocket (with the profile, cleared after a power-on or brown-out reset or a layout change, after which the next ID counts as new), a state file on the bridge.
- Whether a RESET restarted the engine shows as thrust in STATS.

MQTT topics:

| Topic | Content | QoS |
|---|---|---|
| `<prefix>/down` | rocket frames (STATS, PROFILE_ACK, RESET_ACK, DIAG), binary | 0 |
| `<prefix>/up` | command frames, binary; clean session (the bridge's resend covers outages) | 1 |
| `<prefix>/cmd` | JSON commands from any MQTT client; all forms in `sample_commands.json` | 1 |
| `<prefix>/stats` | JSON per STATS sample, for Grafana | 0 |
| `<prefix>/diag` | JSON per DIAG frame | 0 |

## Config and secrets

- One committed root `config.json` (protocol version, limits and constants, broker URI, topic prefix), shared by the rocket build and the ground bridge.
- Secrets (Wi-Fi SSID/password, MQTT user/password) in git-ignored `.env`; committed `.env.example` lists every key with a placeholder value, which CI and tests use.
- Both are loaded and validated with markcom (`BaseAppConfig` + `BaseSecrets`). For the rocket, a build script run by `CMakeLists.txt` writes git-ignored `sdkconfig.defaults.local`, so values become Kconfig constants (range-checked by Kconfig and `_Static_assert`). Any missing or unknown key fails the build or start-up.

## Ground bridge (Python + markcom, headless)

- `cmd` -> encodes the JSON as is, with no rule checks (the rocket validates), assigns the next command ID from its state file and publishes it on `up` (QoS 1), resending as in Commands. JSON that can't be encoded (not a command, values that don't fit their bits) is logged and dropped.
- `down` -> decodes frames; STATS -> JSON on `stats`, DIAG -> JSON on `diag`.
- If its state file is lost, power-cycle the rocket too so both ID counters restart together; otherwise the rocket rejects the bridge's IDs as older.
- `RocketLink` interface (send frame, receive frames), MQTT implementation for the demo, so a radio receiver can replace it.
- Survives broker disconnects; while disconnected it skips publishing (the client would otherwise queue without limit) and the command resend loop sends again once it reconnects (it retries every `mqtt_reconnect_s`).

## Implementation details (defaults for the plan's gaps)

- Config (`config.json`): every limit in the Limits table except the over-temp line and low-fuel switch levels (hardware), flow coefficient, tank size, NTC beta 3950, NTC and fixed resistor 10 kΩ, valid divider range 100–3100 mV, broker URI, topic prefix (placeholder `cs4447/teamX/rocket` until the lecturer gives one). Code constants: frame layout, bit widths, queue depths, task priorities and stacks.
- `cmd` JSON: `{"profile": [[seconds, percent], ...]}` (seconds = mission time, a multiple of 0.1 s, read as a decimal so float rounding can't move it onto the grid, anything else rejected; percent = integer 0–100) or `{"reset": true}`; unknown keys rejected. Commands carry no ID; the bridge assigns it.
- `stats` JSON per sample: `{"mission_time_s", "flight", "thrust_pct", "max_temp_c", "fuel_left_pct", "low_fuel", "no_profile", "sensor_fault", "received_at"}`. `diag` JSON: `{"reset_reason", "received_at"}` (reason as the ESP-IDF name). Times unwrapped by the bridge from the previous frame: only a step back of more than half the 8192 s range counts as a wrap (a shorter one is a late frame), and a DIAG with a power-on or brown-out reset starts unwrapping again from 0.
- `frame_t` holds absolute profile times; the codec converts to and from gaps at the edge. Max first-point time 2^25 × 0.1 s; a gap over 2^17 × 0.1 s can't be encoded (bridge drops the command).
- `temp_read` returns °C as a 16-bit integer. Bench thermistor only reaches ~125 °C, so on the bench derate and rise shutdown are shown in unit tests and with the over-temp jumper.
- Repeated-ID result: control keeps the last profile ID and its result in RAM alongside the profile.
- Rise rate: ring of the last 100 control-cycle temperatures; the first 1 s after boot or RESET is exempt.
- Link: coreMQTT (latest release, fetched by tag and SHA-256 in `firmware/coremqtt.cmake`), broker URI an IPv4 literal (`mqtt://<IPv4>[:port]`, port 1883 when left out; the rocket does no DNS lookup, so config validation rejects a host name), SUBACK checked (refused -> socket closed and reconnect), keep-alive 10 s, client ID `<prefix>-rocket`, reconnect every 2 s, 512 B network buffer.
- DIAG reset reason: ESP-IDF `esp_reset_reason_t` value directly (0–15).
- Bridge: state file `bridge/state.json` (git-ignored) with both counters; no resend limit; mission time = latest unwrapped STATS time. MQTT client: aiomqtt (asyncio over paho), with the bridge's own reconnect loop. cffi API mode; `libprotocol.so` built by CMake into `build-host/`, path in bridge `config.json`.
- SG90: 50 Hz, 14-bit LEDC, 1.0 ms = 0 % (closed), 2.0 ms = 100 %.
- `CHECK(cond)`: on failure closes the valve at once (`valve_fail_safe()`: no lock, no log), logs the file and line (`esp_rom_printf` on the rocket, safe in a critical section) and calls `abort()`, so the board reboots with the valve closed. Constant conditions are `_Static_assert`s instead, and a call with side effects is never inside a `CHECK`. Rule 5 counts `CHECK` and `configASSERT` per function body.
- Stacks: safety 2 KB, control 4 KB, link 6 KB, stats 3 KB, fuel 2 KB, supervisor 2 KB. ESP-IDF v6.1.1; CI image `espressif/idf:v6.1.1`.
- Coverage: gcovr over `core`, `protocol` and task logic on the host; drivers and `link_mqtt.c` excluded (hardware-only).
- STATS bit order (LSB first): frame time, FLIGHT, then per sample thrust, max temp, fuel left, low fuel, no profile, sensor fault.
- Tool versions pinned in `.pre-commit-config.yaml` and CI; allowlists start with task super-loops, ESP-IDF callbacks and `link_mqtt.c` for rule 3.
- WCET estimates: counted from the compiled control path (cycles per operation at 240 MHz) with a 2× margin.
- Deploy: no deploy target, so the deploy job is dropped; `release.json` stays because the shared CI version check needs it.
- Python tools: `tools/`, `bridge/` and `e2e/` share one uv workspace; markcom config models in `bridge/`, imported by `tools/`.

## NASA Power of 10 (rocket firmware): one test per rule in `e2e/nasa_rules_test.py`

| Rule | Test |
|---|---|
| 1 simple control flow | clang AST scan for goto/setjmp/longjmp; call-graph cycle check |
| 2 fixed loop bounds | every loop has a constant upper bound; task super-loops allowlisted by name |
| 3 no dynamic allocation after init | malloc/free/pvPortMalloc reachable only from `*_init` in project code (ESP-IDF libraries excluded); static task and queue creation |
| 4 functions ≤ 60 lines | lizard |
| 5 ≥ 2 assertions per function | count `CHECK`/`configASSERT` per function |
| 6 smallest data scope | no mutable file-scope globals outside allowlist; clang-tidy |
| 7 check returns and parameters | `-Werror=unused-result`; clang-tidy `bugprone-unused-return-value`, `cert-err33-c` |
| 8 limited preprocessor | only include guards, constants, `CHECK`; no token pasting, variadic or conditional macros |
| 9 restricted pointers | ≤ 1 dereference level; no function pointers outside allowlisted ESP-IDF callbacks |
| 10 all warnings, static analysis | `-Wall -Wextra -Werror -pedantic`; clang-tidy and cppcheck zero findings |
| Extra: bounded functions only | scan fails on `strcmp`, `strcpy`, `strcat`, `strlen`, `sprintf`, `vsprintf`, `gets`, `atoi`, `atol`; use `strncmp`, `strnlen`, `snprintf`, `strtol` and `memcpy` with explicit sizes |

## Tests

- Unit (host gcc + Unity): engine states, thrust calculation, profile merge, fuel, thermistor maths, bitpack, protocol encode/decode, frame queue drop-oldest policy, command validation and result handling.
- Ground bridge: pytest unit tests with a fake `RocketLink` (command encoding and IDs, resend until ACK, STATS to JSON); Hypothesis property tests for the shared C protocol through its cffi binding (encode/decode round trips) and JSON parsing.
- e2e: NASA rule tests only.
- No hardware integration tests. Coverage gate 85 %.

## Timing evidence (goes in README)

- README has a filled-in response-time analysis table, estimated from the code: per task, period or trigger, estimated WCET, deadline, priority, predicted worst-case response including blocking and ISRs; plus total utilisation against the rate-monotonic bound.

## Non-goals

No real engine, flowmeter or satellite modem. No OTA, encryption, Grafana dashboard building or hardware-in-loop CI.

## Open

- Broker address, credentials and topic naming: TBD by lecturer; placeholders until then.

## Parts and wiring (goes in README)

All parts come from the Arduino Zero to Hero kit, plus one Firebeetle-ESP32.

| Part | Count | Use |
|---|---|---|
| Firebeetle-ESP32 | 1 | rocket |
| NTC thermistor 10 kΩ + 10 kΩ resistor | 1 | engine temperature |
| SG90 micro servo | 1 | fuel valve |
| Jumper wires | 3 + wiring | umbilical, over-temp line, fuel low-level, connections |
| Breadboard | 1 | wiring |
| USB cable | 1 | power and console |

Rocket Firebeetle (pins by GPIO number; check the D/A label on the board):

| Part | Wire | Pin |
|---|---|---|
| Thermistor divider | 3V3 -> 10 kΩ resistor -> junction -> 10 kΩ NTC -> GND | junction -> GPIO36 (A0) |
| SG90 servo | red / brown / orange | VCC (5 V from USB) / GND / GPIO25 |
| Umbilical | jumper from pin to GND before launch; pull out = liftoff | GPIO27 |
| Over-temp line | open normally; touch to GND to simulate a trip | GPIO13 |
| Fuel low-level switch | open normally; touch to GND to simulate low fuel | GPIO26 |

- All grounds common; internal pull-ups on GPIO27, GPIO13 and GPIO26.
- Power from USB; the servo draws up to ~250 mA. Put a 470 µF capacitor across the servo's 5 V and GND (or use a separate 5 V supply) so servo moves don't brown out the ESP32.
- Profile times are absolute mission times; the bridge's latest STATS shows the rocket's current mission time (up to a few seconds old), so start a profile a few seconds ahead.
- The thermistor only reads up to about 125 °C, so it can't measure engine temperatures. For a real engine, replace it with a type-K thermocouple + MAX31856 (reads above 1000 °C); its FAULT pin goes to GPIO13.

## What to replace for a real deployment (goes in README)

| Area | Prototype | Real deployment |
|---|---|---|
| Engine temperature | NTC thermistor (max ~125 °C) | type-K thermocouple + MAX31856 over SPI |
| Over-temp line | jumper wire, acted on by software | MAX31856 FAULT pin or bimetal switch at 750 °C that also cuts valve power in hardware, independent of the MCU |
| Fuel flow | estimate, default coefficient | same estimate, coefficient from test-stand firings |
| Fuel low | jumper wire | optical or float switch at the 2 % level |
| Fuel valve | SG90 servo, no feedback | flight-rated fast-acting valve, position feedback, spring fail-closed |
| Liftoff detect | jumper wire | umbilical connector breakwire |
| Link | MQTT over Wi-Fi (`link_mqtt.c`), QoS 1 for commands | long-range telemetry radio or satellite modem (`link_radio.c`) plus a ground receiver behind the bridge's `RocketLink` |
| Link security | none | AES-GCM on every frame, both directions (encryption + integrity), using the ESP32's AES hardware: 4 B message counter sent, full 96-bit nonce = counter + direction bit + fixed salt, never reused (counter saved across resets, new key before it wraps); 12 B tag; a frame whose counter isn't newer is rejected (replay). About 16 B extra per frame |
| Redundancy | one sensor per value | duplicate or triplicate sensors with voting |
| Watchdog | ESP-IDF task watchdog | plus external hardware watchdog that closes the valve |
| Power | USB | regulated flight battery, brown-out detection |
| Cloud | MQTT on the rocket, placeholders | MQTT only on the ground, over TLS, per-device credentials |
| Thrust resolution | 7 bits, 1 % steps | more bits if the valve positions finer |
| Limits | `config.json` defaults | tuned from test-stand data |
| Testing | unit + static checks | hardware-in-the-loop tests and test-stand firings |
