# Replace hand-written firmware code with libraries

## Intent

Cut the rocket firmware's own code wherever a maintained library does the same job, without breaking any requirement in `docs/spec.md`: NASA Power of 10 (no dynamic allocation after init), MISRA C:2012 through markcom.critical, the task timing in the README, and the host unit tests.

## Goals

- `link_mqtt.c` stops managing sockets itself. ESP-IDF's `tcp_transport` component (`esp_transport_tcp_init`, `esp_transport_connect` with a timeout, `esp_transport_read`, `esp_transport_write`, `esp_transport_close`) becomes coreMQTT's transport. ESP-IDF's `http_parser` (`http_parser_parse_url`) parses the broker URI. This removes `socket_ready`, `connect_bounded`, `colon_at`, the port parsing and the `fcntl`/`poll`/`getsockopt` handling.
- `valve_sg90.c` drives the SG90 through the Espressif `servo` component (`iot_servo_init`, `iot_servo_write_angle`) instead of its own LEDC set-up and pulse-width maths. The valve lock, the critical section and `valve_fail_safe()` stay in `valve_sg90.c`. `iot_servo` is mapped `noflash` in `firmware/components/tasks/linker.lf`, as `valve_sg90` is, so the valve still moves while a flash write has the cache off; its float maths runs on the FPU, and its division helper is in ROM.
- `firmware/components/coremqtt` stops being vendored: a `coremqtt.cmake` beside `markcom_c.cmake` fetches coreMQTT v5.0.2 at its pinned tag and SHA-256, and the `coremqtt` IDF component wraps the fetched sources as `markcom_c` does.
- The bridge's `mqtt_link.py` replaces `PahoMqttClient` and its thread-to-asyncio queues with `aiomqtt`. `MqttRocketLink` keeps its interface (`send`, `receive`, `receive_commands`, `publish_json`); its own loop reconnects every `mqtt_reconnect_s` and resubscribes, since aiomqtt does not reconnect itself. Publishing while disconnected is still skipped with a warning. Bridge tests keep injecting a fake client.
- Any further cut found while doing the above goes into this spec as a question first, not straight into the code.

## Non-goals

- esp-mqtt: it runs its own task and allocates its outbox while running, which breaks rule 3 and the timing analysis.
- Replacing the frame format (`protocol/frame.c`) with protobuf or similar: it changes the wire format and the bridge.
- `ntc_driver` for the thermistor: with the NTC to ground it divides by `vdd_mv - V` in unsigned maths, so an open wire reads −30 °C or −273 °C with `ESP_OK`, or panics on a divide by zero at exactly `vdd_mv`. Rewiring the NTC to 3.3 V avoids the crash, but a reading above `vdd_mv` still wraps to a cold value. The current code already uses `esp_adc` for the ADC read and calibration, rejects an open or shorted wire by its mV window before any maths, and keeps the conversion host-tested, so it stays.
- `idf.py clang-check` in place of `tools/tidy_drivers.sh`: it needs a third build with `IDF_TOOLCHAIN=clang`, and that build fails under `-pedantic` on FreeRTOS's `portYIELD_FROM_ISR` (a GNU statement expression) in `isr.c`, so it would add a build and compiler flags rather than remove the script's 28 lines. The script stays.
- The GPIO glitch filter for the fuel switch: the ESP32 (classic) has none, so `fuel_debounce.c` stays.

## Constraints

- Allocation only at init. `esp_transport_tcp_init` and `iot_servo_init` run once from the drivers' `*_init` functions; nothing allocates in the control, link or fuel loops. Each component's source is read before adoption to confirm this; a component that allocates per call is dropped.
- Registry components are pinned to an exact version in `firmware/main/idf_component.yml` (or the driver component's manifest) and land in `dependencies.lock`, which is committed.
- Library sources are outside `critical.json`'s `sources`; only our callers are checked. Any new 17.3 or `misra-config` deviation for a file that includes the new headers gets its reason in `critical.json`.
- The flight and bench builds, `tidy_drivers.sh`, host ctest, bridge tests and `pre-commit run --all-files` stay clean.
- Behaviour unchanged: same broker URI rules (IPv4 literal, default port 1883; `http_parser` only splits the URI, and `link_mqtt.c` still checks the `mqtt` scheme, the IPv4 literal and the port range), same connect timeout (`esp_transport_connect` with `CONNECT_TIMEOUT_MS`), coreMQTT's recv and send mapped to `esp_transport_read`/`esp_transport_write` with `SOCKET_TIMEOUT_MS`, and the same valve pulse range (1000–2000 µs at 50 Hz, servo angle 0–180° mapped linearly from 0–100 %, on the LEDC timer and channel the valve uses today).
- Reconnects happen after init, so the source of `esp_transport_connect` and `esp_transport_close` is read to confirm they don't allocate for a literal IPv4 host.
- If `servo` allocates per call or has no ESP-IDF 6.1 release, that driver keeps its own code and this spec records why.

## Approach

Each driver keeps its public interface (`link.h`, `valve.h`, `temp.h`), so no task or core code changes. The changes are independent and land as separate commits:

1. `link_mqtt.c` on `tcp_transport` + `http_parser`.
2. `valve_sg90.c` on `servo`.
3. coreMQTT fetched instead of vendored.
4. The bridge on `aiomqtt`.

```mermaid
flowchart LR
  link_task --> link_mqtt.c --> coreMQTT
  link_mqtt.c --> tcp_transport
  link_mqtt.c --> http_parser
  control_task --> valve_sg90.c --> servo
```

## Integration tests

None new; the firmware changes are target-only drivers, and the bridge change keeps its unit tests with a fake client. Proof is the flight and bench builds, the bench timing run and a bench check on the hardware (MQTT connect and reconnect, servo sweep, temperature reading).
