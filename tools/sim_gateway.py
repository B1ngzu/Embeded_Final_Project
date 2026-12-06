"""Simulated gateway: publishes the same MQTT messages as gateway/gateway.ino, with fake data.
Use it to build and test the dashboard before the boards arrive. Not for the checkpoint video.

Run:  .venv/bin/python tools/sim_gateway.py
"""
import json, os, random, ssl, time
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

load_env()
HOST, PORT = os.environ["MQTT_HOST"], int(os.environ.get("MQTT_PORT", "8883"))

client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"moztrap-sim-{random.randint(0, 9999)}")
client.username_pw_set(os.environ["MQTT_USER"], os.environ["MQTT_PASSWORD"])
CA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gateway", "emqxsl-ca.crt")
client.tls_set(ca_certs=CA if os.path.exists(CA) else None, cert_reqs=ssl.CERT_REQUIRED)  # encrypted + server cert checked
client.will_set("moztrap/gateway/online", "0", qos=1, retain=True)
client.connect(HOST, PORT)
client.loop_start()
client.publish("moztrap/gateway/online", "1", qos=1, retain=True)
print(f"connected to {HOST}:{PORT}  (Ctrl+C to stop)")

seq, temp = 0, 30.0
try:
    while True:
        seq += 1
        temp = max(25.0, min(40.0, temp + random.uniform(-0.3, 0.3)))
        msg = {"node_id": "trap-01", "seq": seq, "temp_c": round(temp, 2), "event": "telemetry"}
        client.publish("moztrap/trap-01/status", json.dumps(msg))
        if random.random() < 0.15:
            ev = {"node_id": "trap-01", "seq": seq, "event": "detect", "confidence": round(random.uniform(0.8, 0.99), 2)}
            client.publish("moztrap/trap-01/event", json.dumps(ev))
            print("detect", ev)
        env = {"co2_ppm": random.randint(450, 900), "temp_c": round(random.uniform(26, 31), 1),
               "rh": random.randint(50, 75), "lux": random.randint(0, 300), "presence": random.random() < 0.5}
        client.publish("moztrap/gateway/env", json.dumps(env))
        print("status", msg)
        time.sleep(2)
except KeyboardInterrupt:
    client.publish("moztrap/gateway/online", "0", qos=1, retain=True)
    client.loop_stop(); client.disconnect()
