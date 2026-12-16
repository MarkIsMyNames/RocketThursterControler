# Hardware demo run-sheet

Everything here runs in WSL (Ubuntu) from the repository root, `/mnt/c/Users/conor/Projects/RocketThursterControler`, unless it says Windows.

## The wiring

| Function | Firebeetle pin | Breadboard |
|---|---|---|
| Rails | 3V3, VCC, GND | top + = 3V3, top − = GND, bottom + = 5 V, bottom − = GND (both − rails joined) |
| Thermistor divider | IO36 at the junction | a26 → top +, 10 kΩ b26–b24, junction a24 → IO36, NTC c24–c20, a20 → top − |
| Umbilical (liftoff) | IO27 | row 5 (f–j), jumper row 5 → − before power-up |
| Over-temp | IO13 | f8, loose wire in g8 |
| Low fuel | IO26 | j11, loose wire in f11 |
| Servo signal | IO25 | j15, servo yellow in row 15. **Never ground row 15** |
| Servo power | – | red → bottom +, brown → bottom − |

"Touch to −" always means one of the two − rows (blue line). Never a + row: 5 V on a pin can damage the ESP32.

## Startup checklist (about 3 minutes)

1. **Windows**: Settings → Network & internet → Mobile hotspot: name `Rocket Demo`, band **2.4 GHz**, **On**. The rocket's firmware is built for this network and for the broker at `192.168.137.1`.
2. **Umbilical jumper in** (row 5 → −) before the board is powered. If it's out at power-up or comes loose, the rocket records liftoff.
3. **WSL terminal 1**, once after every WSL start (asks for your password; no output means it worked, "File exists" means it was already done):
   ```sh
   sudo ip addr add 192.168.137.1/32 dev lo
   ```
4. **Check Windows forwards port 1883 to WSL.** Compare:
   ```sh
   hostname -I                                   # WSL's address, first number
   netsh.exe interface portproxy show all        # the 1883 line's "Connect to" address
   ```
   If they differ (WSL's address changes after a reboot), in an **admin** PowerShell:
   ```powershell
   netsh interface portproxy set v4tov4 listenport=1883 listenaddress=0.0.0.0 connectport=1883 connectaddress=<WSL address>
   ```
5. **Terminal 1, broker** (leave it running the whole demo):
   ```sh
   mosquitto -c test.conf -v
   ```
6. **Terminal 2, bridge** (leave it running):
   ```sh
   uv run bridge
   ```
   It should say `Connected to broker; subscribing`.
7. **Terminal 3, telemetry** (the screen to show the audience):
   ```sh
   uv run python docs/hardware_demo.py watch
   ```
8. **Plug in the board.** A status line should appear within about 10 s. If it keeps saying `waiting for stats`, press **RST** on the FireBeetle.
9. **Terminal 4, commands**: the `uv run python docs/hardware_demo.py ...` lines below.

`watch` prints a line every 5 s (`watch 1` for every second), and prints at once, marked `<--`, when `low_fuel`, `flight`, `sensor_fault` or `no_profile` changes or thrust drops to 0. Reset reasons appear as `DIAG` lines.

## Commands

| Command (terminal 4) | Effect |
|---|---|
| `uv run python docs/hardware_demo.py reset` | Arms the engine (leaves ENGINE_OFF). Needed after boot, abort, over-temp or a sensor fault |
| `uv run python docs/hardware_demo.py ramp` | 0 → 50 % over 5 s, 100 % by 15 s, hold, down to 20 % at 30 s, closed at 35 s |
| `uv run python docs/hardware_demo.py set 60` | Moves to 60 % and holds (any whole number 0 to 100) |
| `uv run python docs/hardware_demo.py abort` | Closes at once, clears the profile, engine off |

`ramp` and `set` start about 5 s after you press Enter. Thrust never jumps: it rises at most 25 %/s and falls at most 50 %/s. Emergencies (abort, over-temp, sensor fault) close the valve at once.

## Demo items

Do them in this order. Liftoff must be last.

### 1. Gradual step-down
1. `reset`, then `ramp`.
2. Point at the servo and `thrust=` in `watch`: it climbs to 100 %, holds, then steps down to 20 % and 0 smoothly, never in one jump.

### 2. Abort from the ground
1. `reset`, then `set 60`. Wait for `thrust= 60%`.
2. `abort`. The servo closes at once; `watch` shows `thrust=  0%` and `no_profile=True`.

### 3. Over-temp (engine above 750 °C)
1. `reset`, then `set 100`. Wait for `thrust=100%`.
2. Touch the **g8** wire to −. The servo snaps shut; `watch` shows `thrust=  0% ... <-- thrust->0`. There's no separate over-temp field: thrust at 0 with `no_profile=False` is the trip.
3. Take the wire out, wait **30 s**, then `reset` and `set 100` to show it coming back gradually.

### 4. Low fuel (2 % level switch)
1. Touch the **f11** wire to −. Within about 1 s `watch` shows `low_fuel=True <-- low_fuel`. The valve doesn't move: low fuel is a warning to the ground.
2. Take it out: `low_fuel=False`.

### 5. Sensor fault (broken temperature sensor)
1. `reset`, then `set 60`. Wait for `thrust= 60%`.
2. Pull one leg of the NTC thermistor (columns 20–24) out of the breadboard. `watch` shows `sensor_fault=True` and the servo closes.
3. Push it back in, then `reset` and `set 60` to recover.

### 6. Power loss
1. Unplug the USB for about 3 s and plug it back in.
2. `watch` shows a `DIAG` line `ESP_RST_POWERON`, and `t=` restarts near 0: the mission clock survives software resets (a watchdog reset, for example) but not power loss. The engine is off with the valve closed. On the ESP32 the RST button looks the same as a power loss.
3. If no status line appears within about 10 s, press **RST**.

### 7. Liftoff (last)
1. Pull the **row 5** umbilical jumper out of −. `watch` shows `flight=True <-- flight`.
2. This is saved to flash and survives every reset. To demo it again, put the jumper back and run `bash docs/rearm_board.sh` (board plugged in, attached to WSL).

## Before the demo

If `flight=True` already shows before you get to liftoff, run `bash docs/rearm_board.sh` first.

## If something doesn't work

| Symptom | Fix |
|---|---|
| `watch` keeps saying `waiting for stats` | Press RST on the FireBeetle. Check mosquitto (terminal 1) and the bridge (terminal 2) are running |
| `watch` says `Connection refused` | Mosquitto isn't running: start it in terminal 1 |
| Bridge repeats `Lost the broker connection (timed out)` | Redo startup step 3 (`sudo ip addr add ...`) |
| Rocket never connects after RST | Hotspot on and set to 2.4 GHz? Port forward right (step 4)? |
| A command does nothing | Over-temp wire still in? Take it out and wait 30 s. Engine off? Send `reset` first |
| `bash docs/rearm_board.sh` says `/dev/ttyUSB0 not found` | In Windows PowerShell: `usbipd list`, then `usbipd attach --wsl --busid <BUSID>` for the CH340 |
| Mosquitto stopped mid-demo | Start it again, then press RST: the rocket doesn't always reconnect on its own |

Changing Wi-Fi network means rebuilding: set `WIFI_SSID` and `WIFI_PASSWORD` in `.env` and `mqtt.broker_uri` in `config.json`, delete `build/flight/sdkconfig`, then build and flash.
