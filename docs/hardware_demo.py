"""Demo helper: send rocket commands through the bridge and watch telemetry.

Run from the repository root:
  uv run python docs/hardware_demo.py watch      (a line every 5 s; `watch 1` for every second)
  uv run python docs/hardware_demo.py reset
  uv run python docs/hardware_demo.py ramp
  uv run python docs/hardware_demo.py set 60
  uv run python docs/hardware_demo.py abort
"""

import json
import sys
import threading
import time

import paho.mqtt.client as mqtt

HOST = "localhost"
cfg = json.load(open("config.json"))["mqtt"]
PREFIX = cfg["topic_prefix"]
CMD = f"{PREFIX}/{cfg.get('cmd_topic', 'cmd')}"
STATS = f"{PREFIX}/{cfg.get('stats_topic', 'stats')}"
LEAD_S = 5.0  # profiles start this far ahead of the rocket's mission time


def client() -> mqtt.Client:
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    c.connect(HOST, 1883)
    return c


def send(body: dict) -> None:
    c = client()
    c.loop_start()
    c.publish(CMD, json.dumps(body), qos=1).wait_for_publish(5)
    c.loop_stop()
    c.disconnect()
    print("sent", CMD, json.dumps(body))


def mission_time(timeout_s: float = 10.0) -> float:
    got: dict = {}
    done = threading.Event()

    def on_msg(_c, _u, msg):
        got.update(json.loads(msg.payload))
        done.set()

    c = client()
    c.on_message = on_msg
    c.subscribe(STATS)
    c.loop_start()
    if not done.wait(timeout_s):
        sys.exit("no stats in 10 s: is the rocket connected and `uv run bridge` running?")
    c.loop_stop()
    c.disconnect()
    return float(got["mission_time_s"])


def at(offset: float, base: float) -> float:
    return round(base + offset, 1)


def profile(points: list[tuple[float, int]]) -> None:
    base = mission_time() + LEAD_S
    send({"profile": [[at(t, base), pct] for t, pct in points]})
    print(f"profile starts at mission time {base:.1f} s (in about {LEAD_S:.0f} s)")


# a stats line every WATCH_PERIOD_S, or at once when one of these changes or thrust drops to 0
WATCH_PERIOD_S = float(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[1] == "watch" else 5.0
WATCH_EVENTS = ("low_fuel", "flight", "sensor_fault", "no_profile")


def watch() -> None:
    last: dict = {"sample": None}

    def show_stats(s: dict, why: str) -> None:
        stamp = time.strftime("%H:%M:%S")
        print(
            f"{stamp}  t={s['mission_time_s']:>5}s  thrust={s['thrust_pct']:>3}%  temp={s['max_temp_c']}C  "
            f"fuel={s['fuel_left_pct']:>3}%  low_fuel={s['low_fuel']}  flight={s['flight']}  "
            f"sensor_fault={s['sensor_fault']}  no_profile={s['no_profile']}{why}",
            flush=True,
        )

    def on_msg(_c, _u, msg):
        topic = msg.topic.removeprefix(PREFIX + "/")
        body = json.loads(msg.payload)
        if topic != cfg["stats_topic"]:
            print(time.strftime("%H:%M:%S"), f" {topic.upper()}", json.dumps(body), flush=True)
            return
        prev = last["sample"]
        changed = [k for k in WATCH_EVENTS if prev is not None and body[k] != prev[k]]
        tripped = prev is not None and prev["thrust_pct"] > 0 and body["thrust_pct"] == 0
        if tripped:
            changed.append("thrust->0")
        if changed:
            show_stats(body, f"   <-- {', '.join(changed)}")
        last["sample"] = body

    # stats, diag and cmd are JSON; down and up carry the rocket's binary frames
    topics = [f"{PREFIX}/{cfg[k]}" for k in ("stats_topic", "diag_topic", "cmd_topic")]
    c = client()
    c.on_message = on_msg
    for topic in topics:
        c.subscribe(topic)
    print("watching", ", ".join(topics), f"every {WATCH_PERIOD_S:g} s (Ctrl+C to stop)", flush=True)
    c.loop_start()
    try:
        while True:
            time.sleep(WATCH_PERIOD_S)
            if last["sample"] is None:
                print(time.strftime("%H:%M:%S"), " waiting for stats (they arrive in 4 s batches; if this repeats, check the rocket is connected)", flush=True)
            else:
                show_stats(last["sample"], "")
    except KeyboardInterrupt:
        c.loop_stop()


def main() -> None:
    cmd = sys.argv[1] if len(sys.argv) > 1 else "help"
    if cmd == "watch":
        watch()
    elif cmd == "reset":
        send({"reset": True})
    elif cmd == "abort":
        send({"profile": []})
    elif cmd == "ramp":
        # 0 -> 50 % over 5 s, to 100 % by 15 s, hold, back down to 20 %, then closed
        profile([(0, 0), (5, 50), (15, 100), (20, 100), (30, 20), (35, 0)])
    elif cmd == "set" and len(sys.argv) == 3:
        profile([(0, int(sys.argv[2]))])
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
