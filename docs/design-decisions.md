# Design decisions

## MQTT for the demo, radio later
For the demo the rocket talks to the ground over MQTT on Wi-Fi, so only one board is needed. Real rockets use a radio link, not TCP and a broker, so the link sits behind one small interface and the frames are the same either way; swapping in a radio only replaces `link_mqtt.c` with `link_radio.c`.

## No buttons, buzzers or LEDs
The rocket is unmanned, so nobody is there to press, see or hear them. All alarms go to the ground over the link.

## Safety task has the highest priority
Its only job is to stop an explosion. It sleeps until the over-temperature interrupt wakes it, then locks the fuel valve shut.

## Over-temperature uses a hardware line
The ESP32's ADC can't raise an interrupt on a threshold. A separate line still works if the temperature reading or software is wrong.

## Control task does all normal engine work
It reads the temperature, sets thrust and handles commands. Keeping this in one task keeps the safety task small and simple.

## Link priority is above stats
An incoming abort matters more than outgoing statistics.

## Liftoff is handled by the control task
It only changes the control task's mode, so a separate task would just pass the message on.

## No timer interrupt for control
A periodic task using `vTaskDelayUntil` keeps 10 ms timing well enough and keeps the logic out of interrupts.

## Stats use a software timer
One second needs no precision, so a hardware timer would be wasted.

## Summaries, not raw readings
Sending every reading would flood the link. A summary sample every second is enough, including for alarms: the rocket shuts the valve itself, so the ground only needs to know soon after.

## Engine temperature comes from a sensor
The control task reads the real sensor. The kit thermistor stands in for a thermocouple, which is needed to read real engine temperatures.

## Fuel flow is estimated from the valve
The kit has no flowmeter. Real engines without one estimate flow the same way, and leaving the flowmeter out saves weight. Calibrating the flow coefficient on a test stand gives enough accuracy, so a flowmeter isn't planned.

## Thrust inputs
Thrust is reduced by high temperature; temperature rising fast shuts the engine off instead.

## Thrust slew limit
Thrust changes gradually so the valve doesn't jump and cause pressure spikes. Engine-off (including abort) and the safety task skip it, because in an emergency the valve must shut at once.

## Thrust comes only from the profile
Thrust is only ever set by the profile; a one-point profile is a plain thrust setting, so there's no separate thrust command. The rocket keeps following its profile without the ground. Profile times use one mission clock that survives resets, so the same command works on the pad and in flight.

## Critical shutdown recovery
The ground can't clear a critical shutdown. The safety task waits 30 s for the engine to cool, then checks the over-temperature line again, and repeats until it clears. It then hands over to the normal engine-off state, so a restart still needs the usual RESET from the ground, on the pad or in flight. A restart is only allowed below the 600 °C derate start, well under the 750 °C trip, so the engine can't come back on and trip again straight away.

## Config is compiled in
The rocket never reads files or allocates memory while running, so settings are compile-time constants.

## Commands use the same frames on MQTT
Commands come down a binary `up` topic as normal protocol frames, so they work the same way a radio would carry them.

## NASA rules only on the rocket
The rocket is the safety-critical part; the ground bridge follows the normal code standards.

## Thermistor on ADC1
ADC2 can't be used while Wi-Fi is on.

## Watchdog supervisor
A separate lowest-priority task feeds the watchdog, only after control, link, stats and fuel have all reported in that second. Keeping it apart from stats means a hung stats task is caught too. The safety task sleeps to save power and isn't checked while asleep: if it got stuck running, it would starve the control task, which then stops reporting in. During a critical shutdown it is busy, so it reports in every second then; otherwise a hang would leave the valve locked for good. Anything stuck means no feed, the board reboots, and the servo starts closed (L12).

## Temperature margins
The hardware line trips at 750 °C. Software takes thrust to zero at 700 °C, so the hardware line is the last line of defence, not the first.

## Core split
Core 1 runs only the safety and control tasks. Link and stats are not critical, so they share core 0 with Wi-Fi.

## Commands arrive at least once, newest wins
MQTT QoS 1 only confirms a command reached the rocket's network client, not that the rocket accepted it. So the rocket ACKs each command once it is queued, and the bridge resends every 500 ms until that ACK arrives; it doesn't need to show or store ACKs. Each SET_PROFILE carries a 16-bit ID that always increases and wraps; the rocket only acts on a newer ID, so a resend changes nothing and a late old profile can't undo a newer one. RESET has its own 8-bit ID so repeats don't reset twice. The last IDs are kept in RTC memory on the rocket, with the profile, and in a file on the bridge, so neither side loses track after a reset. The two counters can't order a RESET against a profile, so sending a profile stops a pending RESET, and an old RESET can't follow an abort (L15).

## Full queues drop the oldest
If the status queue fills, the oldest item is dropped, because the newest data matters most. If the frame queue fills during an outage, the oldest frames are dropped too, so on reconnect mission control gets the latest few minutes, ending now, instead of stale data from the start of the outage. A full history would be an onboard recorder's job. A full command queue drops the new command without an ACK, because the bridge resends it.

## Liftoff survives a reset
If the board reboots mid-flight, it must not think it's back on the pad. The flight state is saved to flash, which survives reboots and power loss, and the firmware never clears it. Only erasing the flash on the bench re-arms the board. The flash write pauses both cores, critical tasks included, so it is done only once, at liftoff; the critical tasks run from internal RAM so they don't fault while it happens.

## Thrust on the pad
The engine can run before liftoff, because real engines light and build thrust on the pad, and static-fire tests need it.

## Fuel low uses a low-level switch
Fuel left is only an estimate, so a small switch at the 2 % level detects low fuel. It sits just above the outlet so the valve closes before gas reaches the engine, and it weighs much less than a reserve sized for estimate error. It only reports, so its own low-priority fuel task handles it, off the control task's critical path. The task sleeps until the switch's interrupt fires, then turns the interrupt off and reads the switch every 20 ms, because fuel sloshes in flight and the switch flickers near empty. Low counts only after 10 low readings in a row (200 ms); after 10 high readings it turns the interrupt back on and sleeps again. While asleep it isn't expected to report to the supervisor, like the safety task. Once it's really low, the fuel task tells the stats task, which reports it in the next frame.

## Low fuel doesn't stop the engine
Running near empty can be a risk worth taking, for example to finish a burn. The rocket reports low fuel in its next statistics frame and keeps going; the ground decides whether to abort.

## Restart allowed in flight
The ground can send RESET in flight, so the engine can be relit after an abort or shutdown once it's safe. It restarts at 0 % and slews up to the profile's current thrust, only below 600 °C.

## Every reset starts at zero thrust
After any reboot the engine is off at 0 %, even in flight, until the ground sends RESET. The board can't know what state the engine was left in, so it waits for the ground.

## Profile is a sliding buffer
Points that have passed are dropped, and a new upload replaces everything from its first point onward while keeping earlier points. That lets the ground change the plan from any point without resending the past. A new profile is built in a spare buffer and swapped in between control cycles, so control never reads a half-changed plan. The first point has an absolute time and the rest are gaps from the previous point, which takes fewer bits. Abort clears everything. The profile and the mission clock both live in the ESP32's RTC domain, so they survive watchdog, panic and software resets together and are only lost on power loss; keeping them together means profile times always match the clock.

## Fast temperature rise shuts the engine off
Heating at 50 °C/s or more near operating temperature means something has gone wrong, so the engine shuts off instead of just reducing thrust. The rate is measured over the last second, because a rate from single 10 ms readings is mostly noise and would shut the engine off at random. It only applies from 450 °C, so the fast heating at ignition never trips it.

## Small protocol
Sending data to and from space is slow and costly, so every field uses the fewest bits that do the job and frames have only 3 bytes of overhead. A statistics frame carries 4 samples in 17 bytes. It leaves out anything the ground already knows, such as commanded thrust. Timing is estimated, and per-task CPU load for the slides comes from a bench build over the rocket's USB console, so none of it is sent over the link or built into flight firmware. Thrust uses 1 % steps in 7 bits. Every frame still has a CRC16, because a corrupted thrust command is dangerous.

## CRC16, not CRC8
Commands set thrust, and frames are up to 390 bytes. CRC8 misses too many errors at that length, and a corrupted thrust command is dangerous.

## Over-temp line checked on RESET
The valve is already closed at boot, so a line that is tripped at boot needs no shutdown. But its interrupt only fires on a change, so a line held tripped from boot would never fire it. Checking the line's level before accepting a RESET stops the engine restarting while it's tripped.

## Profile has no point count
The frame length already says how many points there are, so no count field is sent. The first point is 4 bytes and each later point is exactly 3 bytes, so no padding is needed.

## Only STATS has a timestamp
Frames can arrive late after sitting in the rocket's frame queue during an outage, so STATS carries the mission time it was taken (L16). 11 bits in 4 s steps match the frame rate and wrap every 2.3 hours, which the ground can unwrap. Commands don't need a timestamp, so the header stays one byte.

## No state field
STATS sends no state: an engine that is off shows as thrust 0. FLIGHT can only change once, so it is sent once per frame, taking its bit from the time field. Flags say what is true at the time of the sample, not what happened since the last one, so a lost frame can't hide a condition.

## Only two commands
An empty profile means abort, so there's no separate ABORT. DIAG only carries the reset reason, so the rocket sends it once at boot instead of waiting to be asked. That leaves SET_PROFILE and RESET.

## Credentials come from .env at build time
Credentials live in a git-ignored `.env`, like the ground bridge's. A small build script loads it with markcom, so it's validated the same way, and turns it into compile-time settings. The firmware never parses files at run time. A radio deployment needs no Wi-Fi credentials on the rocket.

## Timing estimated; only CPU load measured, in a bench build
Worst-case times and deadlines come from a response-time analysis estimated from the code, filled in in the README. The slides need per-task CPU load from `vTaskGetRunTimeStats()`, which only the running board can give, so a bench build prints it. CMake picks a real or empty timing file from a Kconfig switch, so flight builds contain no timing code, without using `#if` (NASA rule 8).

## Watchdog timing
The supervisor blocks until every task has set its alive bit (L12 pattern), with a 1.5 s timeout inside the 2 s watchdog. Each task sets its bit at its own natural rate, so nothing has to report in extra often; a stuck task means the wait times out, the watchdog isn't fed and the board reboots.

## One shared config.json
The rocket build and the ground bridge read the same `config.json`, so shared values such as the protocol version and topic prefix can't drift apart.

## Headless ground bridge instead of an app
The rocket only speaks compact binary frames, as it would over radio. A small headless bridge on the ground turns STATS into JSON for Grafana and JSON commands into binary frames, giving each command its ID and resending until the rocket ACKs it; DIAG goes out as JSON too, so everything the rocket reports is on MQTT. Operators send commands with any MQTT tool and watch Grafana, so there's no UI to build, and the bridge is the same piece a real radio ground station would run. Grafana only gets data while the bridge runs.

## Control checks the valve lock itself
The control task runs every 10 ms, so it doesn't need to hear from the safety task. Each cycle it checks whether the servo driver is locked and, if so, switches to engine-off and only asks for the valve closed. When the safety task unlocks, nothing reopens the valve by surprise: control only opens it after a RESET, from 0 % with the slew limit.

## Four STATS samples per frame
Each frame costs 3 bytes of header and CRC, and samples come exactly 1 s apart, so batching 4 samples shares that cost and needs only one timestamp: about 4.25 B/s (17 B every 4 s). The ground sees data up to 4 s late, which is fine because the rocket acts on alarms itself. More samples per frame would save little more but delay the data and lose more when a frame is dropped.

## No heap in the MQTT link
coreMQTT, FreeRTOS's MQTT client, works only from buffers it is given, so `link_mqtt.c` needs no heap, in keeping with NASA rule 3. ESP-IDF's own Wi-Fi, network and transport code (including the host lookup on each reconnect) still allocates internally, which the rule-3 test leaves out.

## Clean MQTT session
The bridge already resends every command until it is ACKed, so the broker doesn't need to queue commands for an offline rocket. A persistent session would only pile up stale resends during an outage.

## CRC variant spelt out
"CRC16-CCITT" names several incompatible variants, so the spec fixes CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF), sent little-endian. Both sides use the same C implementation, so they always produce the same bytes.

## Bounded functions only
String and conversion functions that don't take a length (`strcmp`, `strcpy`, `sprintf`, `atoi` and similar) can run past a buffer or hide errors. The rocket code uses only the bounded versions (`strncmp`, `strnlen`, `snprintf`, `strtol`), and a test fails the build if an unbounded one appears.

## Link-time interfaces and tagged unions
Every hardware or link boundary is a small header with one implementation chosen at build time, so swapping MQTT for radio or the thermistor for a thermocouple means adding one file. Function-pointer interfaces would break NASA rule 9, so the choice is made by CMake instead. Messages are tagged unions, so a new message type is one enum value, one struct and one switch case, and the compiler warns if any case is missed.

## Power-of-two sizes
The profile (128 points) and queues (4, 64, 8, 16) are powers of two, so ring-buffer indexes wrap with a mask instead of a division, and the sizes are easy to reason about.

## Control decides, then the link ACKs
Only the control task knows the profile buffer, so only it can tell whether a merge fits in 128 points. For a SET_PROFILE, the link task checks the frame and queues it; control applies or rejects it and sends {ID, result} back on a result queue; the link task then records the ID in RTC memory and sends the PROFILE_ACK. A RESET needs no merge, so the link task handles its ID and ACK itself. That way an ACK always reflects what really happened, and commands and results form a two-way queue exchange.

## Frame queue is the outage buffer
Frames already wait in the queue between stats and link, so making it 64 deep covers about 4 minutes of outage without a separate buffer.

## Partial profiles are accepted, with a count
If a new profile doesn't fully fit in the 128-point buffer, the rocket takes as many points as fit, in order, and the PROFILE_ACK says how many. The ground can send the rest later as a new profile, instead of the whole upload being thrown away.

## PROFILE_ACK: accepted bit and point count
One bit says accepted or rejected, and 7 bits give the accepted point count minus one, so 1–128 points fit. An abort accepts no points, but the bridge already knows it sent an empty profile, so its count is ignored.

## Mission clock from the crystal, carried in RTC memory
The RTC timer survives resets but runs from a slow RC oscillator that drifts by a few per cent, too much for profile timing. So the clock counts with `esp_timer`, which runs from the crystal, and is copied to RTC memory each cycle; after a reset it continues from that value, and only the short reboot gap is measured with the RTC timer.

## Control summarises before queueing
The control task runs 100 times a second but STATS only needs one sample a second, so control keeps the running max temperature itself and posts one summary per second. That keeps the status queue at 4 entries instead of hundreds.

## AES-GCM in a real deployment
Every frame would be encrypted and authenticated with AES-GCM, which the ESP32 accelerates in hardware. GCM breaks completely if a nonce repeats under the same key, so the nonce is built from a message counter that survives resets plus a direction bit, and the key is changed before the counter wraps. Only a 4-byte counter is sent and the tag is 12 bytes, about 16 bytes per frame instead of 28. The demo leaves this out.

## One protocol implementation
The frame format is written once, in C, and used by both sides: compiled into the rocket firmware and, on the laptop, into a shared library the bridge loads with cffi. Two implementations in two languages would drift apart; one cannot. Property tests run against it from Python.

## Coarser temperature and frame time
Temperatures use 4 °C steps in 8 bits, because a real type-K thermocouple is only accurate to about ±5 °C at engine temperatures, so 1 °C steps would just send noise. Frames start every 4 s, so the frame time counts in 4 s steps and covers about 2.3 hours before wrapping.
