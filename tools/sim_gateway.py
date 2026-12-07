"""Simulated gateway / sensor nodes: publishes the same MQTT messages as gateway/gateway.ino, with fake data.
Use it to build and test the dashboard and the cloud side without boards. Not for the checkpoint video.

Run:
  .venv/bin/python tools/sim_gateway.py                                  # 1 node (trap-01) + gateway env/online
  .venv/bin/python tools/sim_gateway.py --nodes trap-01,trap-02,trap-03  # 3 simulated nodes
  .venv/bin/python tools/sim_gateway.py --nodes trap-02,trap-03 --no-gateway
        # scalability demo: 2 simulated nodes next to the REAL gateway + node; publishes node topics only,
        # so it does not touch moztrap/gateway/* (no fake env, no LWT)
  --loss 0.03   drop ~3% of node messages on purpose (seq still counts up) to show packet loss
"""
import argparse, json, os, random, re, ssl, time
from pathlib import Path
import paho.mqtt.client as mqtt


def load_env(path=Path(__file__).resolve().parent.parent / ".env"):
    if path.exists():
        for line in path.read_text().splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                v = v.strip()
                if len(v) >= 2 and v[0] == v[-1] and v[0] in "\"'":   # KEY="value" is common in .env files
                    v = v[1:-1]
                os.environ.setdefault(k.strip(), v)


ap = argparse.ArgumentParser(description="MozTrap simulated gateway / sensor nodes")
ap.add_argument("--nodes", default="trap-01", help="comma-separated node IDs (default trap-01)")
ap.add_argument("--no-gateway", action="store_true", help="publish node topics only (run next to a real gateway)")
ap.add_argument("--loss", type=float, default=0.0, help="fraction of node messages to drop on purpose (0-0.5)")
args = ap.parse_args()
NODES = [n.strip() for n in args.nodes.split(",") if n.strip()]
if not NODES or any(not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", n) for n in NODES) or "gateway" in NODES:
    ap.error("--nodes: 1-32 chars of A-Z a-z 0-9 _ - each, and not 'gateway'")
LOSS = min(max(args.loss, 0.0), 0.5)

load_env()
HOST, PORT = os.environ["MQTT_HOST"], int(os.environ.get("MQTT_PORT", "8883"))

client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"moztrap-sim-{random.randint(0, 9999)}")
client.username_pw_set(os.environ["MQTT_USER"], os.environ["MQTT_PASSWORD"])
CA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gateway", "emqxsl-ca.crt")
client.tls_set(ca_certs=CA if os.path.exists(CA) else None, cert_reqs=ssl.CERT_REQUIRED)  # encrypted + server cert checked
if not args.no_gateway:
    client.will_set("moztrap/gateway/online", "0", qos=1, retain=True)
client.connect(HOST, PORT)
client.loop_start()
if not args.no_gateway:
    client.publish("moztrap/gateway/online", "1", qos=1, retain=True)
print(f"connected to {HOST}:{PORT} · nodes {', '.join(NODES)}"
      f"{' · node topics only' if args.no_gateway else ''}{f' · drop {LOSS:.0%}' if LOSS else ''}  (Ctrl+C to stop)")

state = {n: {"seq": 0, "temp": random.uniform(29, 33)} for n in NODES}
try:
    while True:
        for node, st in state.items():
            st["seq"] += 1                                   # every message gets the next seq, sent or not
            st["temp"] = max(25.0, min(40.0, st["temp"] + random.uniform(-0.3, 0.3)))
            if random.random() < LOSS:
                print(f"{node} seq {st['seq']} dropped (simulated loss)")
                continue
            msg = {"node_id": node, "seq": st["seq"], "temp_c": round(st["temp"], 2),
                   "sound_dbfs": round(random.uniform(-62, -38), 1),
                   "presence": int(random.random() < 0.5), "event": "telemetry"}   # LD2410C is on the node (6 Dec)
            client.publish(f"moztrap/{node}/status", json.dumps(msg))
            if random.random() < 0.15:
                st["seq"] += 1                               # detect uses the same counter as status
                ev = {"node_id": node, "seq": st["seq"], "event": "detect",
                      "confidence": round(random.uniform(0.8, 0.99), 2)}
                client.publish(f"moztrap/{node}/event", json.dumps(ev))
                print("detect", ev)
            print("status", msg)
        if not args.no_gateway:
            env = {"co2_ppm": random.randint(450, 900), "temp_c": round(random.uniform(26, 31), 1),
                   "rh": random.randint(50, 75), "lux": random.randint(0, 300)}
            client.publish("moztrap/gateway/env", json.dumps(env))
        time.sleep(2)
except KeyboardInterrupt:
    if not args.no_gateway:
        client.publish("moztrap/gateway/online", "0", qos=1, retain=True)
    client.loop_stop()
    client.disconnect()
