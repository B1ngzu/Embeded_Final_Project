"""Performance metrics for the report (Marking guide IV: Quantitative Metrics), from REAL stored data.

  python tools/metrics.py                    # last 24 h: packet delivery + uptime, per hour (mean / min / max)
  python tools/metrics.py --hours 48         # a longer window (e.g. the whole field test)
  python tools/metrics.py --latency 30       # also measure latency with 30 probe messages (see below)
  python tools/metrics.py --md docs/metrics.md   # also write the tables as Markdown for the report

How each metric is measured (write this in the report):
  1. Packet delivery rate (node -> gateway -> cloud)
     Every node message carries seq (+1 per message, status and detect share one counter).
     Per node and per hour: received = distinct seq stored in Supabase, expected = max seq - min seq + 1.
     A seq lower than the one before = the node rebooted, a new run starts. delivery = received / expected.
  2. Uptime (gateway -> cloud)
     The gateway publishes moztrap/gateway/env every 5 s. A minute counts as "up" when at least one env
     message from that minute is stored. uptime = up minutes / minutes in the window. Gaps > 60 s are
     listed as outages.
  3. Latency (cloud leg, active probe)
     This laptop publishes N probe messages to moztrap/probe (QoS 1) with its send time and subscribes
     to the same topic: MQTT round trip = time the broker delivers it back (same clock, no sync error).
     The same probes are stored by EMQX -> Supabase; stored latency = Supabase arrival time - send time
     (two clocks: includes the clock offset between this laptop and Supabase, so treat it as approximate).
     Probe rows are deleted afterwards.

Needs SUPABASE_URL + SUPABASE_SERVICE_KEY (and MQTT_* for --latency) in .env.
"""
import argparse, json, os, random, re, ssl, statistics, sys, threading, time
from collections import defaultdict
from datetime import datetime, timedelta, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import line_alert as la          # noqa: E402  (.env loading)
import supabase_check as sc      # noqa: E402  (REST helper)

BKK = timezone(timedelta(hours=7))
PROBE_TOPIC = "moztrap/probe"


def parse_ts(s):
    """PostgREST timestamptz -> aware datetime (pads the fraction for Python 3.10)."""
    m = re.match(r"(.*?\d\d:\d\d:\d\d)(?:\.(\d+))?(.*)$", s)
    frac = (m.group(2) or "0")[:6].ljust(6, "0")
    tz = m.group(3) or "+00:00"
    if tz == "Z":
        tz = "+00:00"
    elif re.fullmatch(r"[+-]\d\d", tz):
        tz += ":00"
    return datetime.fromisoformat(f"{m.group(1)}.{frac}{tz}")


def fetch(rest, key, path, since):
    """All rows of a view/table since `since`, 1000 per request (PostgREST page size)."""
    rows, start = [], 0
    sep = "&" if "?" in path else "?"
    while True:
        url = f"{rest}/{path}{sep}ts=gte.{since.astimezone(timezone.utc).isoformat().replace('+00:00', 'Z')}&order=ts.asc"
        code, page = sc.call("GET", url, key, extra={"Range-Unit": "items", "Range": f"{start}-{start + 999}"})
        if code not in (200, 206) or not isinstance(page, list):
            raise SystemExit(f"{path}: HTTP {code} {page}")
        rows += page
        if len(page) < 1000:
            return rows
        start += 1000


def stats(xs):
    xs = [x for x in xs if x is not None]
    if not xs:
        return None
    return {"n": len(xs), "mean": statistics.fmean(xs), "min": min(xs), "max": max(xs),
            "sd": statistics.pstdev(xs) if len(xs) > 1 else 0.0}


def fmt(s, unit="", dp=1):
    if not s:
        return "no data"
    return (f"mean {s['mean']:.{dp}f}{unit} · min {s['min']:.{dp}f}{unit} · max {s['max']:.{dp}f}{unit}"
            f" · SD {s['sd']:.{dp}f}{unit} (n={s['n']})")


def delivery(rows):
    """rows: [(ts, seq)] of one node in time order -> (received, expected), with reboot = new run."""
    runs, cur, last = [], set(), None
    for _, seq in rows:
        if last is not None and seq < last:
            runs.append(cur)
            cur = set()
        cur.add(seq)
        last = seq
    runs.append(cur)
    recv = sum(len(r) for r in runs if r)
    exp = sum(max(r) - min(r) + 1 for r in runs if r)
    return recv, exp


def hour_key(t):
    return t.astimezone(BKK).strftime("%m-%d %H:00")


def measure_delivery(rest, key, since):
    msgs = defaultdict(list)          # node -> [(ts, seq)]
    for view in ("moztrap_status", "moztrap_detection"):
        for r in fetch(rest, key, f"{view}?select=ts,node,seq", since):
            if r["seq"] is not None:
                msgs[r["node"]].append((parse_ts(r["ts"]), int(r["seq"])))
    out = {}
    for node, rows in sorted(msgs.items()):
        rows.sort()
        recv, exp = delivery(rows)
        per_hour = defaultdict(list)
        for ts, seq in rows:
            per_hour[hour_key(ts)].append((ts, seq))
        hours = {h: delivery(r) for h, r in sorted(per_hour.items())}
        out[node] = {"recv": recv, "exp": exp, "hours": hours,
                     "hour_stats": stats([r / e * 100 for r, e in hours.values() if e])}
    return out


def measure_uptime(rest, key, since, until):
    ts = [parse_ts(r["ts"]) for r in fetch(rest, key, "mqtt_messages?select=ts&topic=eq.moztrap/gateway/env", since)]
    if not ts:
        return None
    start = max(since, ts[0].replace(second=0, microsecond=0))   # count from the first data, not before the test began
    minutes = int((until - start).total_seconds() // 60)
    up = {t.replace(second=0, microsecond=0) for t in ts}
    per_hour = defaultdict(lambda: [0, 0])                        # hour -> [up, total]
    for i in range(minutes):
        m = start + timedelta(minutes=i)
        per_hour[hour_key(m)][1] += 1
        per_hour[hour_key(m)][0] += m in up
    outages = []
    for a, b in zip([start] + ts, ts + [until]):
        if (b - a).total_seconds() > 60:
            outages.append((a, (b - a).total_seconds()))
    total_up = sum(u for u, _ in per_hour.values())
    total = sum(t for _, t in per_hour.values())
    return {"start": start, "minutes": total, "up": total_up, "per_hour": dict(sorted(per_hour.items())),
            "hour_stats": stats([u / t * 100 for u, t in per_hour.values() if t]),
            "outages": outages, "msgs": len(ts)}


def measure_latency(rest, key, n):
    import paho.mqtt.client as mqtt
    for k in ("MQTT_HOST", "MQTT_USER", "MQTT_PASSWORD"):
        if not os.environ.get(k):
            raise SystemExit(f"--latency needs {k} in .env")
    run = f"{random.randint(0, 1 << 30):x}"                       # tells this run's probes from any others
    got, done = {}, threading.Event()

    def on_message(c, u, msg):
        try:
            d = json.loads(msg.payload)
        except ValueError:
            return
        if d.get("run") == run and d.get("i") in sent:
            got[d["i"]] = time.time() * 1000
            if len(got) == n:
                done.set()

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"moztrap-metrics-{run}")
    client.username_pw_set(os.environ["MQTT_USER"], os.environ["MQTT_PASSWORD"])
    ca = la.ROOT / "gateway" / "emqxsl-ca.crt"
    client.tls_set(ca_certs=str(ca) if ca.exists() else None, cert_reqs=ssl.CERT_REQUIRED)
    client.on_message = on_message
    client.connect(os.environ["MQTT_HOST"], int(os.environ.get("MQTT_PORT", "8883")))
    client.loop_start()
    client.subscribe(PROBE_TOPIC, qos=1)
    time.sleep(1.5)                                               # let the subscription settle
    sent = {}
    for i in range(n):
        sent[i] = time.time() * 1000
        client.publish(PROBE_TOPIC, json.dumps({"run": run, "i": i, "t_send": sent[i]}), qos=1)
        time.sleep(0.5)
    done.wait(10)
    client.loop_stop()
    client.disconnect()
    rtt = [got[i] - sent[i] for i in sent if i in got]

    time.sleep(3)                                                 # EMQX -> Supabase is asynchronous
    rows = fetch(rest, key, f"mqtt_messages?select=id,ts,payload&topic=eq.{PROBE_TOPIC}",
                 datetime.now(timezone.utc) - timedelta(minutes=10))
    stored = []
    for r in rows:
        p = r["payload"] if isinstance(r["payload"], dict) else {}
        if p.get("run") == run and isinstance(p.get("t_send"), (int, float)):
            stored.append(parse_ts(r["ts"]).timestamp() * 1000 - p["t_send"])
    code, _ = sc.call("DELETE", f"{rest}/mqtt_messages?topic=eq.{PROBE_TOPIC}", key)
    return {"sent": n, "rtt": stats(rtt), "rtt_lost": n - len(rtt), "stored": stats(stored),
            "stored_n": len(stored), "cleanup": code}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--hours", type=float, default=24, help="window to analyse, ending now (default 24)")
    ap.add_argument("--latency", type=int, metavar="N", help="also send N latency probes (5-200)")
    ap.add_argument("--md", metavar="FILE", help="write the results as Markdown")
    args = ap.parse_args()
    la.load_env()
    base = os.environ.get("SUPABASE_URL", "").strip().rstrip("/")
    key = os.environ.get("SUPABASE_SERVICE_KEY", "").strip()
    if not base.startswith("https://") or not key:
        print("set SUPABASE_URL and SUPABASE_SERVICE_KEY in .env first")
        return 1
    rest = base + "/rest/v1"
    until = datetime.now(timezone.utc)
    since = until - timedelta(hours=max(0.1, args.hours))
    md = [f"# MozTrap metrics", "",
          f"Window: {since.astimezone(BKK):%Y-%m-%d %H:%M} – {until.astimezone(BKK):%Y-%m-%d %H:%M} (Bangkok), "
          f"generated by `tools/metrics.py`", ""]

    print(f"== window {since.astimezone(BKK):%d %b %H:%M} – {until.astimezone(BKK):%d %b %H:%M} (Bangkok)")

    # 1. packet delivery
    print("\n== 1. Packet delivery rate (node -> cloud, from seq)")
    md += ["## 1. Packet delivery rate", "", "| Node | Received / expected | Delivery | Per hour (mean / min / max / SD) |",
           "| --- | --- | --- | --- |"]
    dv = measure_delivery(rest, key, since)
    if not dv:
        print("   no node data in this window")
        md.append("| – | no data | | |")
    for node, d in dv.items():
        pct = d["recv"] / d["exp"] * 100 if d["exp"] else None
        print(f"   {node}: {d['recv']}/{d['exp']} = {pct:.2f}%" if pct is not None else f"   {node}: no seq")
        print(f"      per hour: {fmt(d['hour_stats'], '%', 2)}")
        s = d["hour_stats"]
        md.append(f"| {node} | {d['recv']} / {d['exp']} | {pct:.2f}% | "
                  + (f"{s['mean']:.2f}% / {s['min']:.2f}% / {s['max']:.2f}% / {s['sd']:.2f}" if s else "–") + " |"
                  if pct is not None else f"| {node} | – | – | – |")

    # 2. uptime
    print("\n== 2. Uptime (gateway env every 5 s, per minute)")
    md += ["", "## 2. Uptime", ""]
    up = measure_uptime(rest, key, since, until)
    if not up or not up["minutes"]:
        print("   no gateway data in this window")
        md.append("No gateway data in this window.")
    else:
        pct = up["up"] / up["minutes"] * 100
        print(f"   {up['up']}/{up['minutes']} minutes = {pct:.2f}% (since first data {up['start'].astimezone(BKK):%d %b %H:%M},"
              f" {up['msgs']} env messages)")
        print(f"   per hour: {fmt(up['hour_stats'], '%', 2)}")
        print(f"   outages > 60 s: {len(up['outages'])}")
        for a, sec in up["outages"][:20]:
            print(f"      {a.astimezone(BKK):%d %b %H:%M:%S}  {sec / 60:.1f} min")
        s = up["hour_stats"]
        md += [f"- Uptime: **{pct:.2f}%** ({up['up']} of {up['minutes']} minutes, {up['msgs']} env messages)",
               f"- Per hour: mean {s['mean']:.2f}%, min {s['min']:.2f}%, max {s['max']:.2f}%, SD {s['sd']:.2f}"
               if s else "- Per hour: –",
               f"- Outages longer than 60 s: {len(up['outages'])}"]
        md += [f"  - {a.astimezone(BKK):%d %b %H:%M:%S}, {sec / 60:.1f} min" for a, sec in up["outages"][:20]]

    # 3. latency
    if args.latency:
        n = min(max(args.latency, 5), 200)
        print(f"\n== 3. Latency ({n} probes on {PROBE_TOPIC})")
        lt = measure_latency(rest, key, n)
        print(f"   MQTT round trip (laptop -> EMQX -> laptop): {fmt(lt['rtt'], ' ms', 0)}, lost {lt['rtt_lost']}")
        print(f"   publish -> stored in Supabase (approx., two clocks): {fmt(lt['stored'], ' ms', 0)}")
        print(f"   probe rows deleted (HTTP {lt['cleanup']})")
        md += ["", "## 3. Latency", "",
               f"- MQTT round trip laptop → EMQX → laptop ({lt['sent']} probes, QoS 1): {fmt(lt['rtt'], ' ms', 0)}; lost {lt['rtt_lost']}",
               f"- Publish → stored in Supabase (approximate, includes clock offset): {fmt(lt['stored'], ' ms', 0)}"]

    if args.md:
        Path(args.md).parent.mkdir(parents=True, exist_ok=True)
        Path(args.md).write_text("\n".join(md) + "\n", encoding="utf-8")
        print(f"\nwrote {args.md}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
