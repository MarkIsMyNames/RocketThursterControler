# Plan: Rocket fuel + temperature monitor (CS4447)

Source: `docs/spec.md` (approved) and `docs/design-decisions.md`. This plan adds no design decisions. Anything the spec leaves open is under "Gaps" and the task that needs it says "see G<n>". Tasks run in order; each depends only on earlier ones.

## Layout

```
config.json  sample_commands.json  .env.example  .gitignore  .pre-commit-config.yaml  .github/workflows/ci.yml
firmware/            ESP-IDF project
  CMakeLists.txt  Kconfig  sdkconfig.defaults  main/ (app_main)
  components/
    protocol/        C, no ESP-IDF deps; also built on host as shared lib (cffi)
    core/            host-testable logic, no ESP-IDF deps
    interfaces/      headers: link.h temp_source.h valve.h fuel_level.h store.h timing.h
    drivers/         link_mqtt.c link_radio.c(not built) temp_thermistor.c valve_sg90.c fuel_level_gpio.c store_nvs.c timing_off.c timing_bench.c
    tasks/           safety control link stats fuel supervisor + ISRs
  test/              host CMake + Unity tests + fakes of every interface
bridge/              uv Python project (markcom, cffi)
e2e/                 nasa_rules_test.py
tools/               gen_config.py (config.json + .env -> sdkconfig.defaults.local)
```

Conventions for every C task: NASA Power of 10 rules hold from the first line (`-Wall -Wextra -Werror -pedantic -Wswitch-enum`, no malloc after init, no function pointers, no `#if`, bounded string functions, `CHECK` x2 per function, functions <= 60 lines). Tests are black-box on the public header only, on the host with gcc + Unity, linked against fakes. Python tasks follow the nicegui template's pyproject/ruff/mypy/pytest pattern (no UI deps): ruff `select = ["ALL"]`, mypy strict, pytest `*_test.py`, 85 % coverage gate, bandit, pip-audit, hypothesis.

Model column: sonnet = 1-2 files; opus = cross-module or concurrency.

---

## T1. Root files, config, config generator (sonnet)

Depends on: none.

Files:
- `.gitignore` (base template + `.env`, `sdkconfig.defaults.local`, `build/`, `.venv`, bridge state file, `*.so`)
- `.env.example` (keys: Wi-Fi SSID, Wi-Fi password, MQTT user, MQTT password; all empty)
- `config.json` (protocol version, every limit in the spec Limits table, ADC valid voltage range, flow coefficient, broker URI, topic prefix, log level; placeholders for broker/topic, see G1, G2, G3)
- `sample_commands.json` exists; keep content, no rewrite
- `.pre-commit-config.yaml` (base template with placeholders filled: lint = ruff + clang-tidy + cppcheck; format = ruff format --check + clang-format --dry-run; types = mypy strict + firmware build with -Werror; language scanner = bandit; audit = pip-audit; tests = pytest cov gate + host Unity/gcov gate)
- `.github/workflows/ci.yml` (base template; job `python` for bridge/e2e/tools; job `firmware` in `espressif/idf:<tag>` container: `idf.py build` flight config and bench config, host Unity build + coverage; keeps `security` and `versions-unchanged` jobs; actions pinned by SHA; no deploy job, see G5)
- `release.json`, `renovate.json`, `.caveman.json` from base
- `tools/gen_config.py`, `tools/pyproject.toml`: classes `RocketConfig(BaseAppConfig)`, `RocketSecrets(BaseSecrets)`; `def render_defaults(config: RocketConfig, secrets: RocketSecrets) -> str` (returns `sdkconfig.defaults.local` text, one `CONFIG_ROCKET_*` line per value); `def main(config: Path, out: Path) -> None` run through `markcom.runner.run`. Missing or unknown key exits `os.EX_CONFIG`. Model placement: see G6.
- `firmware/Kconfig`: one symbol per config value with range, plus choice symbols for the interface implementations (G7).

Black-box tests (`tools/gen_config_test.py`):
- valid config + secrets -> expected Kconfig lines (golden string)
- missing key, unknown key, empty secret -> failure exit code
- out-of-range value (e.g. low-fuel confirm count 0) -> failure
- `.env.example` keys == `RocketSecrets` fields (guards drift)

---

## T2. Firmware skeleton, host test harness, `protocol` component (opus)

Depends on: T1.

Files: `firmware/CMakeLists.txt` (runs `tools/gen_config.py` before configure), `firmware/main/` stub, `firmware/test/CMakeLists.txt` (host build of `protocol` and `core`, Unity fetched or vendored, gcov), `firmware/components/protocol/{include/protocol.h,bitpack.h,bitpack.c,crc16.c,frame.c,CMakeLists.txt}`, host shared lib target `libprotocol.so` (location, see G8).

Public interface (`protocol.h`):
```c
typedef enum { FRAME_STATS, FRAME_PROFILE_ACK, FRAME_RESET_ACK, FRAME_DIAG, FRAME_SET_PROFILE, FRAME_RESET } frame_type_t;
typedef struct { uint16_t time_4s; bool flight; struct { uint8_t thrust, temp_q, fuel; uint8_t flags; } s[4]; } stats_t;
typedef struct { uint16_t id; bool accepted; uint8_t points_minus_1; } profile_ack_t;
typedef struct { uint8_t id; } reset_ack_t;  typedef struct { uint8_t reason; } diag_t;
typedef struct { uint16_t id; uint8_t count; uint32_t time[128]; uint8_t thrust[128]; } set_profile_t;  /* absolute time in 0.1 s */
typedef struct { uint8_t id; } reset_t;
typedef struct { frame_type_t type; union { stats_t stats; profile_ack_t profile_ack; reset_ack_t reset_ack; diag_t diag; set_profile_t set_profile; reset_t reset; } body; } frame_t;
typedef enum { PROTO_OK, PROTO_ERR_VERSION, PROTO_ERR_TYPE, PROTO_ERR_CRC, PROTO_ERR_LENGTH, PROTO_ERR_RANGE, PROTO_ERR_BUFFER } proto_status_t;
uint16_t crc16_ccitt_false(const uint8_t *data, size_t len);
proto_status_t frame_encode(const frame_t *in, uint8_t *out, size_t cap, size_t *len);
proto_status_t frame_decode(const uint8_t *in, size_t len, frame_t *out);
```
Plus `bit_writer`/`bit_reader` (LSB-first) in `bitpack.h`. Field layouts, sizes, CRC and header exactly as the spec Protocol table. SET_PROFILE: 5 B = empty; count = 1 + (len - 9) / 3; gaps converted to/from absolute times at the codec edge (exact placement, see G9). Every `switch` on `type` handles all cases. A cffi-friendly API surface is the same functions (no function pointers, no varargs).

Black-box tests (Unity, plus golden vectors):
- CRC check value: `crc16_ccitt_false("123456789") == 0x29B1`
- round trip for each type at min/max field values; STATS = 17 B, PROFILE_ACK = 6 B, RESET_ACK/RESET/DIAG = 4 B, empty SET_PROFILE = 5 B, 128-point SET_PROFILE = 390 B
- header bytes: version 0, type nibble; wrong version, unknown type, flipped bit (CRC), truncated, trailing byte -> the matching `proto_status_t`
- thrust 101..127, zero gap, > 128 points -> `PROTO_ERR_RANGE` on encode and decode
- CRC sent little-endian (golden bytes)
- host build produces `libprotocol.so` exporting the three functions (`nm` check)

---

## T3. `core`: thermistor maths, thrust calculation, slew, fuel integration (sonnet)

Depends on: T2 (harness).

Files: `core/include/{thermistor.h,thrust.h,fuel.h}`, `core/{thermistor.c,thrust.c,fuel.c}`.

Public interface:
```c
typedef struct { float mv_min, mv_max; /* constants from config, see G10 */ } thermistor_cfg_t;
bool thermistor_mv_to_celsius(const thermistor_cfg_t *cfg, uint32_t mv, float *celsius); /* false = sensor fault */
uint8_t thrust_max_from_temp(float celsius);                          /* 100 at <=600, 0 at >=700, linear */
uint8_t thrust_target(uint8_t profile_target, float celsius);          /* min(target, max) */
uint8_t thrust_slew(uint8_t actual, uint8_t wanted, uint32_t dt_ms);   /* 25 %/s up, 50 %/s down, remainder carry */
typedef struct { float left_g; } fuel_t;
void fuel_init(fuel_t *f, float tank_g);
void fuel_step(fuel_t *f, uint8_t valve_pct, float flow_g_per_s, uint32_t dt_ms);  /* clamps at 0 */
uint8_t fuel_to_pct7(const fuel_t *f, float tank_g);
uint8_t temp_to_q8(float celsius);                                     /* 4 C steps, 0..255 clamp */
```
Slew carry state is part of an explicit struct, not a hidden static (rule 6).

Black-box tests: 610 C -> 90 %, 650 C -> 50 %, 700 C -> 0; target below max unchanged; slew up 0 -> 100 takes 4 s of 10 ms steps, down takes 2 s; no slew drift over 10 000 steps; fuel 100 % valve for 100 s = 5000 g -> 0, never negative; mV outside range -> fault; known mV -> known C; temp 1021 -> 255.

---

## T4. `core`: profile buffer, merge, command checks, ring queues (opus)

Depends on: T3.

Files: `core/include/{profile.h,cmd_check.h,ring.h}`, `core/{profile.c,cmd_check.c,ring.c}`.

Public interface:
```c
#define PROFILE_MAX 128
typedef struct profile profile_t;  /* layout version field; lives in RTC_NOINIT by the caller */
void profile_init_empty(profile_t *p);
bool profile_layout_valid(const profile_t *p);                         /* version match, else caller clears */
typedef struct { bool accepted; uint8_t accepted_points; } merge_result_t;
merge_result_t profile_merge(profile_t *live, profile_t *spare, const set_profile_t *sp); /* builds in spare, swaps */
bool profile_is_abort(const set_profile_t *sp);
uint8_t profile_target_at(profile_t *p, uint32_t mission_ds, bool *has_point); /* drops passed points except active */
bool id_is_newer(uint32_t new_id, uint32_t last_id, unsigned bits);    /* (new-last) mod 2^n in 1..2^(n-1)-1 */
typedef enum { CMD_OK, CMD_REJECT } cmd_verdict_t;
cmd_verdict_t cmd_check_set_profile(const frame_t *f);                 /* frame-level checks only */
/* fixed-capacity ring, element size/capacity at init, drop-oldest push */
typedef struct ring ring_t;
void ring_init(ring_t *r, void *storage, size_t elem, size_t cap_pow2);
bool ring_push_drop_oldest(ring_t *r, const void *e);   /* true if it dropped */
bool ring_push_reject(ring_t *r, const void *e);        /* false if full */
bool ring_pop(ring_t *r, void *out);
```
Merge: replaces every point from the new first point's time onward, keeps earlier ones, takes as many as fit in 128; none fit -> rejected, unchanged; empty = abort clears; repeated ID returns the stored result without acting (store last result per ID in the caller, see G11).

Black-box tests: merge keeps earlier points; first point in the past active at once; 130-point upload onto 5 existing -> accepted count = 123 or as fits; none fit -> rejected and buffer identical; abort clears; passed points removed except active; ID wraparound (16 and 8 bit) incl. 0x8000 boundary; frame checks (thrust > 100, zero gap, leftover bytes, > 128 points); ring drop-oldest at depths 4, 64 keeps newest; ring reject at depth 8 returns false; spare/live swap leaves live unchanged on rejection.

---

## T5. `core`: engine state machine (opus)

Depends on: T3, T4.

Files: `core/include/engine.h`, `core/engine.c`.

Public interface (pure step function, state in a struct, no hardware):
```c
typedef enum { ENGINE_NOMINAL, ENGINE_OFF, ENGINE_CRITICAL_SHUTDOWN } engine_state_t;
typedef struct engine engine_t;
typedef struct {
  float celsius; bool sensor_fault; bool valve_locked; bool overtemp_line_clear;
  uint8_t profile_target; bool has_profile_point; bool abort_cmd; bool reset_cmd; uint32_t dt_ms;
} engine_in_t;
typedef struct { engine_state_t state; uint8_t thrust_pct; bool valve_closed_now; bool reset_accepted; } engine_out_t;
void engine_init(engine_t *e);                       /* boots ENGINE_OFF, thrust 0 */
engine_out_t engine_step(engine_t *e, const engine_in_t *in);
```
Behaviour per spec Engine states and Thrust calculation: 1 s rise-rate window (>= 50 C/s over last 1 s at or above 450 C -> ENGINE_OFF), RESET accepted only when cause gone, T < 600 C and line clear, restart at 0 % slewing up, slew not applied in ENGINE_OFF, valve lock -> ENGINE_OFF and no reopen on unlock until RESET. Rate window buffer sized by the 10 ms cycle (100 samples; see G12).

Black-box tests: boot -> OFF/0; RESET at 599 C accepted, at 600 rejected, line tripped rejected; abort then RESET accepted; sensor fault -> OFF, fault cleared still needs RESET; 60 C rise in 1 s at 500 C -> OFF, same rise at 400 C -> stays NOMINAL; noisy 10 ms steps do not trip; lock for N cycles then unlock -> thrust stays 0 until RESET; after RESET thrust ramps 25 %/s; ENGINE_OFF reports valve_closed_now immediately.

---

## T6. Interfaces, host fakes, drivers, Kconfig/CMake selection, mission clock (opus)

Depends on: T2, T3, T4.

Files:
- `interfaces/include/{link.h,temp_source.h,valve.h,fuel_level.h,store.h,timing.h}`:
```c
bool link_send(const uint8_t *buf, size_t len);           /* false = not sent */
size_t link_recv(uint8_t *buf, size_t cap, uint32_t timeout_ms);
bool temp_read(uint32_t *millivolts_or_celsius);          /* unit, see G10 */
void valve_set(uint8_t pct); void valve_lock(void); void valve_unlock(void); bool valve_is_locked(void);
bool fuel_level_is_low(void);
bool store_load(store_data_t *out); bool store_save(const store_data_t *in);   /* flight, last set_profile id, last reset id */
void timing_report(void);
```
- `drivers/{valve_sg90.c,temp_thermistor.c,fuel_level_gpio.c,store_nvs.c,timing_off.c,timing_bench.c}` (+ stub `link_radio.c` documented as not built); `drivers/CMakeLists.txt` picks each file from the Kconfig choice, no `#if`.
- `core/{mission_clock.c,include/mission_clock.h}`: `void mission_clock_boot(uint32_t saved_ds, uint32_t gap_ds)`, `uint32_t mission_clock_now_ds(void)`; RTC-memory copy and reset-reason handling in the driver side (`rtc_state.c`), profile buffer in `RTC_NOINIT_ATTR` with power-on/brown-out/layout-version clear.
- `test/fakes/*.c`: one fake per interface with a control API (`fake_valve_last()`, `fake_link_inject()`, ...).

Black-box tests (host, fakes): clock continues saved + gap, monotonic, 0.1 s ticks; valve fake obeys lock (set ignored while locked); store round trip; host build of core + fakes links with each interface exactly once; `idf.py build` for flight and bench configs both pass (CI).

---

## T7. Link logic and `link_mqtt.c` (opus)

Depends on: T2, T4, T6.

Files: `core/{link_logic.c,include/link_logic.h}` (host-testable command handling), `drivers/link_mqtt.c`, `drivers/wifi.c`, coreMQTT vendored as an ESP-IDF component with static buffers.

Public interface (`link_logic.h`):
```c
typedef struct link_logic link_logic_t;
void link_logic_init(link_logic_t *l, const store_data_t *saved);
/* one received datagram; returns number of frames to send via out[] */
size_t link_logic_on_rx(link_logic_t *l, const uint8_t *buf, size_t len, ring_t *cmd_q, frame_t *out, size_t out_cap);
size_t link_logic_on_result(link_logic_t *l, const profile_result_t *r, frame_t *out, size_t out_cap); /* saves ID via store_save when accepted+new */
void link_logic_pump_tx(link_logic_t *l, ring_t *frame_q);   /* oldest first, stop on link_send false */
```
Behaviour per spec Commands: RESET old/repeat -> RESET_ACK only; new -> queue, `store_save`, RESET_ACK; frame-level reject -> PROFILE_ACK rejected at once; command queue full -> no ACK; result handling saves ID then PROFILE_ACK.
`link_mqtt.c`: `link_send` publishes to `<prefix>/down` QoS 0, `link_recv` from `<prefix>/up` QoS 1, clean session, reconnect on loss (policy, see G13); no heap after init.

Black-box tests: host with fake link and fake store: every row of the Commands rules; frames waiting during outage sent oldest first on reconnect; 70 frames into 64-deep queue keeps newest 64; PROFILE_ACK fields from result; NVS written only on accepted+new. `link_mqtt.c`: compile-only in CI (no hardware tests).

---

## T8. Safety, fuel and supervisor tasks, ISRs, IRAM placement (opus)

Depends on: T6.

Files: `tasks/{safety_task.c,fuel_task.c,supervisor_task.c,isr.c,alive_bits.h,stats_events.h,include/*.h}`, IRAM/DRAM linker fragment for safety and control code and data (`tasks/linker.lf`).

Public interface:
```c
void safety_task_create(void); void fuel_task_create(void); void supervisor_task_create(void);
void isr_install(TaskHandle_t control, TaskHandle_t safety, TaskHandle_t fuel);  /* liftoff ISR fires once then stays disabled */
/* pure, host-testable state machines driven by the tasks */
typedef struct fuel_debounce fuel_debounce_t;
fuel_action_t fuel_debounce_step(fuel_debounce_t *d, bool reading_low);   /* NONE, LOW_CONFIRMED, CLEARED, REARM */
```
Static task/queue/event-group creation only. Priorities, cores and alive-bit rules exactly per the spec task table; safety notifies stats with `xTaskNotify` bits, never blocks; supervisor `xEventGroupWaitBits` all-bits, clear-on-exit, 1.5 s timeout, feeds the 2 s watchdog.

Black-box tests: `fuel_debounce_step` host tests (9 lows then a high -> REARM, 10 lows -> LOW_CONFIRMED, then 10 highs -> CLEARED, 9 highs then low stays confirmed); supervisor required-bits mask function host-tested (safety bit only when locked, fuel only while reading); task-creation code covered by the NASA static scan in T12 (static creation only, priorities table check by grep test).

---

## T9. Control, stats, link tasks and `app_main` (opus)

Depends on: T3, T4, T5, T6, T7, T8.

Files: `tasks/{control_task.c,stats_task.c,link_task.c}`, `main/app_main.c`, `tasks/status.h` (status summary struct), `core/{stats_builder.c,include/stats_builder.h}`.

Public interface:
```c
typedef struct { uint8_t thrust; float max_temp_c; uint8_t fuel_pct7; bool sensor_fault; } status_summary_t;
typedef struct stats_builder stats_builder_t;
void stats_builder_init(stats_builder_t *b);
/* returns true when 4 samples complete a frame on a 4 s boundary */
bool stats_builder_add(stats_builder_t *b, uint32_t mission_ds, const status_summary_t *s, uint8_t flags, bool flight, frame_t *out);
void app_main(void);  /* drivers, queues, link, then tasks */
```
Control: 10 ms `vTaskDelayUntil`, reads `temp_read`, feeds `engine_step`, `profile_target_at`, `valve_set`, `fuel_step`, posts a summary per second (max temp kept across cycles), handles SET_PROFILE from the command queue and posts results, checks `valve_is_locked()` each cycle, copies mission clock to RTC each cycle, swaps the spare profile at cycle start. Stats: 1 s timer notify, takes samples, drops oldest on full status/frame queues, saves FLIGHT once after liftoff. Link task: loops `link_recv`/`link_logic`, alive bit on any receive and at least every 1 s. DIAG with `esp_reset_reason` sent once at boot (reason mapping, see G14).

Black-box tests: `stats_builder` host tests (frame completes on the 4th sample, time field in 4 s steps, wrap at 8192 s, flags per sample, engine-off shows thrust 0, FLIGHT bit); a host "control cycle" harness around `engine`, `profile` and fakes (liftoff pending -> pad mode, profile target slews valve, locked valve -> valve fake gets no open, max temp across 100 cycles reported once per second). Tasks themselves are built in CI (`idf.py build`), no hardware test.

---

## T10. Bridge core: codec binding, IDs, resend, state file (sonnet then reviewed; opus for cffi + concurrency)

Depends on: T1, T2 (libprotocol.so). Model: opus (cffi + asyncio resend).

Files: `bridge/pyproject.toml` (uv project, markcom pin tag, `cffi`, dev group as template), `bridge/src/bridge/{config.py,codec.py,commands.py,state.py,link.py,convert.py}` and `*_test.py` next to each, `bridge/src/bridge/build_cffi.py`.

Public interface:
```python
class ProtocolLib:                               # cffi wrapper over libprotocol.so
    def encode(self, frame: Frame) -> bytes: ...
    def decode(self, data: bytes) -> Frame | None: ...   # None = dropped
Frame = StatsFrame | ProfileAck | ResetAck | DiagFrame | SetProfile | Reset   # frozen dataclasses
class RocketLink(Protocol):
    async def send(self, frame: bytes) -> None: ...
    def receive(self) -> AsyncIterator[bytes]: ...
class IdState:                                   # JSON state file, two wrapping counters
    def next_profile_id(self) -> int: ...
    def next_reset_id(self) -> int: ...
class CommandSender:
    def __init__(self, link: RocketLink, lib: ProtocolLib, state: IdState, clock: Clock, resend_s: float = 0.5): ...
    async def submit(self, command_json: dict[str, object]) -> None: ...  # logs and drops unencodable
    def on_ack(self, frame: Frame) -> None: ...  # stops resend; SET_PROFILE submit cancels pending RESET
def stats_to_json(frame: StatsFrame, unwrap: TimeUnwrapper) -> list[dict[str, object]]: ...  # one per sample (schema, see G15)
def diag_to_json(frame: DiagFrame) -> dict[str, object]: ...
```
Black-box tests (fake `RocketLink`, fake clock): JSON forms from `sample_commands.json` encode to expected bytes; ID assigned and persisted; resend every 0.5 s until matching ACK; new SET_PROFILE cancels pending RESET; unencodable JSON dropped with a log; STATS frame -> 4 JSON samples at +0..+3 s with unwrapped time; DIAG -> JSON; state file reload keeps counters, missing file starts at zero (G16); Hypothesis: encode/decode round trip through the cffi lib for all frame types; JSON command parsing never raises uncaught.

---

## T11. Bridge MQTT link and entry point (sonnet)

Depends on: T10.

Files: `bridge/src/bridge/{mqtt_link.py,main.py}`, tests `mqtt_link_test.py`.

Public interface:
```python
class MqttRocketLink:                            # implements RocketLink
    def __init__(self, cfg: BridgeConfig, secrets: BridgeSecrets, client: MqttClient): ...
class MqttClient(Protocol): ...                  # thin port over the chosen MQTT library (G17)
async def run_bridge(cfg: BridgeConfig, secrets: BridgeSecrets) -> None: ...   # subscribes down + cmd, publishes up (QoS 1), stats, diag
def main() -> None: ...                          # markcom.runner.run(...)
```
Topics and QoS per the spec topic table; reconnect after broker drop.

Black-box tests (fake `MqttClient`): `down` binary -> `stats` and `diag` JSON published; `cmd` JSON -> `up` publish QoS 1; broker disconnect then reconnect resubscribes and resumes; bad frames (CRC, version) dropped without crash; missing `.env` key fails start-up with `EX_CONFIG`.

---

## T12. e2e NASA rule tests and firmware static-analysis config (opus)

Depends on: T2-T9 (scans real sources; can be developed against T2 and re-run as code lands).

Files: `e2e/nasa_rules_test.py`, `e2e/pyproject.toml` (or shared, G6), `e2e/helpers/{ast_scan.py,callgraph.py}`, `firmware/.clang-tidy`, `firmware/.clang-format`, `firmware/cppcheck-suppressions.txt` (empty by default), `e2e/allowlists.toml` (task super-loops, file-scope globals, ESP-IDF callbacks).

Tests, one per spec table row, names `test_rule_1_...` to `test_rule_10_...` plus `test_bounded_functions_only`:
1 clang AST goto/setjmp/longjmp + call-graph cycle; 2 constant loop bounds, super-loops by name; 3 allocation reachable only from `*_init`, static task/queue creation; 4 lizard <= 60 lines; 5 >= 2 `CHECK`/`configASSERT` per function; 6 no mutable file-scope globals outside allowlist, clang-tidy; 7 `-Werror=unused-result`, `bugprone-unused-return-value`, `cert-err33-c`; 8 preprocessor tokens allowed only guards, constants, `CHECK`; 9 <= 1 deref level, no function pointers outside allowlist; 10 build with `-Wall -Wextra -Werror -pedantic`, clang-tidy and cppcheck zero findings; extra: banned function names.

Meta tests: each scan is run against a tiny known-bad fixture file under `e2e/fixtures/` and must fail (proves the rule detects violations), and against `firmware/` and must pass.

---

## T13. README and timing evidence (sonnet)

Depends on: T9, T11, T12.

Files: `README.md` (project-docs skill rules): quick start, commands table, parts and wiring tables, what-to-replace table (copied from spec), how to flash/erase-flash, bridge usage and state-file warning, response-time analysis table (per task: period or trigger, estimated WCET, deadline, priority, predicted worst-case response with blocking and ISRs; total utilisation vs rate-monotonic bound), bench-build instructions for `timing_bench.c`.

Black-box test: a pytest in `e2e/readme_test.py` checks the README has the timing table with a row for each of the six tasks and every command listed in the Commands table exists in `pre-commit`/CI.

---

## Gaps

All resolved: see "Implementation details" in `docs/spec.md`.
