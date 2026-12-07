"""Check the Supabase side of MozTrap (M5) and export the stored data.

  python tools/supabase_check.py            # security + history check (read-only)
  python tools/supabase_check.py --emqx     # also send the exact request EMQX sends, then delete it again
  python tools/supabase_check.py --export out/   # views -> CSV (status, detection, env, gateway) for the report
  python tools/supabase_check.py --line     # LINE cards built by supabase/line.sql, validated by LINE (sends nothing)

Needs SUPABASE_URL, SUPABASE_ANON_KEY and (for --emqx / --export) SUPABASE_SERVICE_KEY in .env.
"""
import argparse, csv, json, os, sys, urllib.error, urllib.parse, urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import line_alert as la   # noqa: E402  (.env loading)

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def headers(key, extra=None):
    h = {"apikey": key, "Content-Type": "application/json"}
    if key.startswith("eyJ"):                 # legacy JWT keys also go in Authorization
        h["Authorization"] = "Bearer " + key
    h.update(extra or {})
    return h


def call(method, url, key, body=None, extra=None):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(url, data=data, method=method, headers=headers(key, extra))
    try:
        with urllib.request.urlopen(req, timeout=15) as r:
            txt = r.read().decode()
            return r.status, (json.loads(txt) if txt else None)
    except urllib.error.HTTPError as e:
        txt = e.read().decode(errors="replace")
        try:
            return e.code, json.loads(txt)
        except ValueError:
            return e.code, txt[:300]


def check_line(rest, service):
    """Cards are built by the database; LINE's validate endpoint checks them without sending anything."""
    token = os.environ.get("LINE_CHANNEL_ACCESS_TOKEN", "").strip()
    if not service or not token:
        print("--line needs SUPABASE_SERVICE_KEY and LINE_CHANNEL_ACCESS_TOKEN")
        return 1
    now = la.datetime.now().astimezone().isoformat()
    cards = [("daily (yesterday)", "moztrap_line_daily_card", {}),
             ("alert: heater + offline", "moztrap_line_alert_card", {"ev": [
                 {"k": "heater", "txt": "ฮีตเตอร์ trap-01 ร้อน 40.8°C", "t": now},
                 {"k": "offline", "txt": "Gateway ขาดการติดต่อ (LWT)", "t": now}]}),
             ("alert: back online", "moztrap_line_alert_card", {"ev": [
                 {"k": "online", "txt": "Gateway กลับมาออนไลน์ (หายไป 7 นาที)", "t": now}]}),
             ("reply: /ล่าสุด", "moztrap_line_now_card", {})]
    ok = True
    for name, fn, args in cards:
        code, card = call("POST", f"{rest}/rpc/{fn}", service, args)
        if code != 200 or not isinstance(card, dict):
            print(f"[FAIL] {name}: HTTP {code} {card}")
            ok = False
            continue
        good, err = la.line_post(token, "validate/broadcast", [card])
        print(f"[{'OK' if good else 'FAIL'}] {name}: {card.get('altText', '')[:90]} {err}")
        ok &= good
    code, recent = call("POST", f"{rest}/rpc/moztrap_line_recent", service, {"n": 5})
    print(f"last cards sent by Supabase (HTTP {code}):")
    for r in recent if isinstance(recent, list) else []:
        print(f"   {r['ts'][:19]} {r['kind']:<5} LINE {r['status_code']} {(r['alt'] or '')[:60]}")
    print("ALL OK" if ok else "SOME CHECKS FAILED")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--emqx", action="store_true", help="insert one test message like EMQX does, then delete it")
    ap.add_argument("--export", metavar="DIR", help="export the views to CSV")
    ap.add_argument("--line", action="store_true",
                    help="build the LINE cards in Supabase (supabase/line.sql) and let LINE validate them; sends nothing")
    args = ap.parse_args()
    la.load_env()
    base = os.environ.get("SUPABASE_URL", "").strip().rstrip("/")
    anon = os.environ.get("SUPABASE_ANON_KEY", "").strip()
    service = os.environ.get("SUPABASE_SERVICE_KEY", "").strip()
    if not base.startswith("https://") or "xxxxxxxx" in base or not anon:
        print("set SUPABASE_URL and SUPABASE_ANON_KEY in .env first")
        return 1
    rest = base + "/rest/v1"
    ok = True

    if args.line:
        return check_line(rest, service)

    if args.export:
        if not service:
            print("--export needs SUPABASE_SERVICE_KEY")
            return 1
        out = Path(args.export)
        out.mkdir(parents=True, exist_ok=True)
        for view in ("moztrap_status", "moztrap_detection", "moztrap_env", "moztrap_gateway"):
            rows, start = [], 0
            while True:      # PostgREST returns at most 1000 rows per request
                code, page = call("GET", f"{rest}/{view}?select=*&order=ts.asc", service,
                                  extra={"Range-Unit": "items", "Range": f"{start}-{start + 999}"})
                if code not in (200, 206) or not isinstance(page, list):
                    print(f"{view}: HTTP {code} {page}")
                    return 1
                rows += page
                if len(page) < 1000:
                    break
                start += 1000
            path = out / f"{view.removeprefix('moztrap_')}.csv"
            with open(path, "w", newline="", encoding="utf-8-sig") as f:   # BOM: Thai-safe in Excel
                if rows:
                    w = csv.DictWriter(f, fieldnames=list(rows[0]))
                    w.writeheader()
                    w.writerows(rows)
            print(f"{path}: {len(rows)} rows")
        return 0

    # 1. the public key must NOT be able to read or write raw messages
    code, body = call("GET", f"{rest}/mqtt_messages?select=id&limit=1", anon)
    hidden = code in (401, 403) or (code == 200 and body == [])
    print(f"[{'OK' if hidden else 'FAIL'}] anon key cannot read mqtt_messages (HTTP {code})")
    ok &= hidden
    code, body = call("POST", f"{rest}/mqtt_messages", anon, {"topic": "moztrap/x/status", "payload": {}})
    blocked = code in (401, 403)
    print(f"[{'OK' if blocked else 'FAIL'}] anon key cannot insert into mqtt_messages (HTTP {code})")
    ok &= blocked

    # 2. optional: the exact request EMQX sends (rule SELECT topic, payload + body template)
    if args.emqx:
        if not service:
            print("--emqx needs SUPABASE_SERVICE_KEY")
            return 1
        payload = '{"node_id":"trap-test","seq":1,"event":"detect","confidence":0.9}'   # raw MQTT payload text
        body_text = '{"topic":"moztrap/trap-test/event","payload":' + payload + '}'        # EMQX body template result
        req = urllib.request.Request(f"{rest}/mqtt_messages", data=body_text.encode(), method="POST",
                                     headers=headers(service, {"Prefer": "return=representation"}))
        try:
            with urllib.request.urlopen(req, timeout=15) as r:
                row = json.loads(r.read().decode())[0]
            print(f"[OK] service key insert like EMQX (id {row['id']}, payload stored as {type(row['payload']).__name__})")
            code, _ = call("DELETE", f"{rest}/mqtt_messages?id=eq.{row['id']}", service)
            print(f"[{'OK' if code in (200, 204) else 'FAIL'}] test row deleted (HTTP {code})")
        except urllib.error.HTTPError as e:
            print(f"[FAIL] service key insert: HTTP {e.code} {e.read().decode(errors='replace')[:300]}")
            ok = False

    # 3. the dashboard's call
    code, h = call("POST", f"{rest}/rpc/moztrap_history", anon, {})
    good = code == 200 and isinstance(h, dict) and len(h.get("hours", {}).get("det") or []) == 24
    print(f"[{'OK' if good else 'FAIL'}] anon key can run moztrap_history() (HTTP {code}, {len(json.dumps(h))} bytes)")
    ok &= good
    if good:
        d = h["delivery"]
        print(f"     today {h['today']} · 7 days {h['week']} · total {h['total']} · messages 24 h {h['msgs24']}"
              f" · delivery {d['recv']}/{d['exp']}")
    else:
        print("     ", h)
    print("ALL OK" if ok else "SOME CHECKS FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
