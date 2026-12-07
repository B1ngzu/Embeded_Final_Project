"""LINE alerts for MozTrap (M6).

Subscribes to moztrap/# on EMQX (same broker and topics as the dashboard) and sends ONE LINE
card (Flex Message) that sums up everything that happened, through the Messaging API "broadcast"
call, so everyone who added the bot as a friend gets it. No webhook or user ID is needed.

What goes on the card:
  - mosquitoes detected (moztrap/<node>/event, event=detect): count, time span, AI confidence
  - events: heater too hot (status temp_c >= HEATER_ALERT_C), gateway offline / back online (LWT)
  - status now: gateway online?, heater temperature per node, mosquitoes today

Anti-spam: at most one card per ALERT_COOLDOWN_S. The first event after a quiet period is sent
at once; everything that happens inside the cooldown is collected into the next card.
LINE's free plan also has a small monthly quota (counted per friend).

Run:
  python tools/line_alert.py             # real LINE messages (needs LINE_CHANNEL_ACCESS_TOKEN)
  python tools/line_alert.py --dry-run   # print messages instead of sending
  python tools/line_alert.py --selftest  # no MQTT, no LINE: replay fake messages offline
  python tools/line_alert.py --validate  # ask LINE to check the card layouts, sends nothing
  python tools/line_alert.py --preview   # send one sample card with every section (1 message)

Settings come from .env (see .env.example).
"""
import argparse, json, os, queue, random, ssl, sys, time, urllib.error, urllib.request
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINE_API = "https://api.line.me/v2/bot/message"

if hasattr(sys.stdout, "reconfigure"):  # Thai + emoji on a Windows console
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def load_env(path=ROOT / ".env"):
    if path.exists():
        for line in path.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                v = v.strip()
                if len(v) >= 2 and v[0] == v[-1] and v[0] in "\"'":   # KEY="value" is common in .env files
                    v = v[1:-1]
                os.environ.setdefault(k.strip(), v)


def hhmm(t):
    return datetime.fromtimestamp(t).strftime("%H:%M:%S")


def thai_date(t):
    d = datetime.fromtimestamp(t)
    months = ["ม.ค.", "ก.พ.", "มี.ค.", "เม.ย.", "พ.ค.", "มิ.ย.", "ก.ค.", "ส.ค.", "ก.ย.", "ต.ค.", "พ.ย.", "ธ.ค."]
    return f"{d.day} {months[d.month - 1]} {d.year + 543} · {d:%H:%M:%S}"


# ---------------------------------------------------------------- the card
#
# Look: same palette as the dashboard (navy + lime). Layout borrows from LINE's Flex Showcase
# "Receipt" (grey label / bold value rows) and "Transit" (timeline with dots and lines), with
# smart-home style stat tiles on top so the state can be read in one glance.

NAVY, LIME, INK, MUTED, GREY, LINE_C, PANEL = "#0F1626", "#C5F82A", "#0F1626", "#4A5470", "#8590A8", "#E1E6EF", "#F4F6FA"
OK, OK_BG, BAD, BAD_BG, WARN, WARN_BG = "#3D6B00", "#E9F6D2", "#C4283A", "#FDE6E8", "#8A5700", "#FDF0D6"

# kind -> (emoji, title, pill text, pill bg, pill fg, timeline dot). The card follows the most serious kind.
STYLE = {
    "heater":   ("🔥", "ฮีตเตอร์ร้อนเกิน", "ต้องตรวจสอบ", "#F76B15", "#FFFFFF", "#F76B15"),
    "offline":  ("📴", "Gateway ขาดการติดต่อ", "ออฟไลน์", "#E5484D", "#FFFFFF", "#E5484D"),
    "mosquito": ("🦟", "ตรวจพบยุง", "ดักแล้ว", LIME, NAVY, "#E5484D"),
    "online":   ("✅", "Gateway กลับมาออนไลน์", "ปกติ", LIME, NAVY, "#46A758"),
    "test":     ("🧪", "ทดสอบการแจ้งเตือน", "ทดสอบ", "#3E63DD", "#FFFFFF", "#3E63DD"),
}
SEVERITY = ["heater", "offline", "mosquito", "online", "test"]


@dataclass
class Report:
    """Everything one card shows."""
    t: float
    mosq_total: int = 0
    mosq_rows: list = field(default_factory=list)    # [(label, value)]
    mosq_caption: str = ""
    mosq_span: tuple = ()                            # (first, last) detection time
    events: list = field(default_factory=list)       # [(kind, text, t)] heater / offline / online
    status: list = field(default_factory=list)       # [(label, value, color)] state right now (text form)
    gateway: object = None                           # True / False / None (unknown)
    heaters: dict = field(default_factory=dict)      # node -> last heater °C
    heater_limit: float = 40.0
    today_count: object = None
    note: str = ""

    @property
    def kind(self):
        kinds = [k for k, _, _ in self.events] + (["mosquito"] if self.mosq_total else [])
        return min(kinds, key=SEVERITY.index) if kinds else "test"

    @property
    def n_topics(self):
        return len(self.events) + (1 if self.mosq_total else 0)

    def title(self):
        if self.kind == "mosquito":
            return f"เจอยุง {self.mosq_total} ครั้ง"
        return STYLE[self.kind][1]

    def headline(self):
        extra = self.n_topics - 1
        return f"{STYLE[self.kind][0]} {self.title()}" + (f" (+{extra} เรื่อง)" if extra > 0 else "")

    def text(self):
        """Plain text: dry-run output, the notification preview (altText) and the fallback."""
        out = [f"MozTrap · {self.headline()}"]
        if self.mosq_total:
            out.append(f"🦟 ยุง {self.mosq_total} ครั้ง · {self.mosq_caption}")
            out += [f"   {k}: {v}" for k, v in self.mosq_rows]
        for kind, text, t in self.events:
            out.append(f"{STYLE[kind][0]} {hhmm(t)} {text}")
        if self.status:
            out.append("สถานะตอนนี้: " + " · ".join(f"{k} {v}" for k, v, _ in self.status))
        if self.note:
            out.append("💡 " + self.note)
        out.append(f"เวลา {hhmm(self.t)}")
        return "\n".join(out)

    # -- flex building blocks --

    @staticmethod
    def _tile(label, value, sub, fg, bg):
        return {"type": "box", "layout": "vertical", "flex": 1, "backgroundColor": bg, "cornerRadius": "12px",
                "paddingAll": "10px", "spacing": "xs", "contents": [
                    {"type": "text", "text": label, "size": "xxs", "color": MUTED, "wrap": True},
                    {"type": "text", "text": value, "size": "lg", "weight": "bold", "color": fg, "wrap": True},
                    {"type": "text", "text": sub, "size": "xxs", "color": MUTED, "wrap": True}]}

    @staticmethod
    def _row(k, v):
        return {"type": "box", "layout": "horizontal", "contents": [
            {"type": "text", "text": k, "size": "sm", "color": GREY, "flex": 0},
            {"type": "text", "text": str(v), "size": "sm", "color": INK, "weight": "bold", "align": "end",
             "wrap": True}]}

    @staticmethod
    def _step(time_txt, text, dot, last):
        """One stop of the Transit-style timeline: time | dot + line | text."""
        rail = [{"type": "box", "layout": "vertical", "width": "10px", "height": "10px", "cornerRadius": "5px",
                 "backgroundColor": dot, "contents": [{"type": "filler"}]}]
        if not last:
            rail.append({"type": "box", "layout": "horizontal", "flex": 1, "contents": [
                {"type": "filler"},
                {"type": "box", "layout": "vertical", "width": "2px", "backgroundColor": LINE_C,
                 "contents": [{"type": "filler"}]},
                {"type": "filler"}]})
        return {"type": "box", "layout": "horizontal", "spacing": "md", "contents": [
            {"type": "text", "text": time_txt, "size": "xs", "color": GREY, "flex": 0, "gravity": "top"},
            {"type": "box", "layout": "vertical", "width": "10px", "paddingTop": "4px", "contents": rail},
            {"type": "text", "text": text, "size": "sm", "color": INK, "wrap": True, "flex": 1,
             "margin": "none", "gravity": "top"},
        ], "paddingBottom": "none" if last else "md"}

    def flex(self, dashboard_url=""):
        emoji, _, pill, pill_bg, pill_fg, _ = STYLE[self.kind]

        # header: brand + status pill, then the one-line answer to "what happened?"
        sub = []
        if self.mosq_span:
            a, b = self.mosq_span
            sub.append(hhmm(a)[:5] if a == b else f"{hhmm(a)[:5]}–{hhmm(b)[:5]}")
        elif self.events:
            sub.append(hhmm(self.events[0][2])[:5])
        if self.n_topics > 1:
            sub.append(f"รวม {self.n_topics} เรื่อง")
        header = {"type": "box", "layout": "vertical", "backgroundColor": NAVY, "paddingAll": "16px",
                  "spacing": "sm", "contents": [
            {"type": "box", "layout": "horizontal", "contents": [
                {"type": "box", "layout": "horizontal", "spacing": "sm", "flex": 1, "alignItems": "center", "contents": [
                    {"type": "box", "layout": "vertical", "width": "8px", "height": "8px", "cornerRadius": "4px",
                     "backgroundColor": LIME, "contents": [{"type": "filler"}]},
                    {"type": "text", "text": "MOZTRAP", "size": "xs", "weight": "bold", "color": LIME}]},
                {"type": "box", "layout": "vertical", "flex": 0, "backgroundColor": pill_bg, "cornerRadius": "20px",
                 "paddingStart": "10px", "paddingEnd": "10px", "paddingTop": "2px", "paddingBottom": "2px",
                 "contents": [{"type": "text", "text": pill, "size": "xxs", "weight": "bold", "color": pill_fg}]}]},
            {"type": "text", "text": f"{emoji} {self.title()}", "size": "xl", "weight": "bold", "color": "#FFFFFF",
             "wrap": True, "margin": "md"},
            {"type": "text", "text": " · ".join(sub) or thai_date(self.t), "size": "xs", "color": GREY}]}

        # stat tiles: mosquitoes / heater / gateway, colored by state
        node, temp = next(iter(sorted(self.heaters.items())), (None, None))
        hot = temp is not None and temp >= self.heater_limit
        today = f"วันนี้ {self.today_count}" if self.today_count is not None else "วันนี้ –"
        gw = {True: ("ออนไลน์", OK, OK_BG), False: ("ออฟไลน์", BAD, BAD_BG), None: ("ไม่ทราบ", MUTED, PANEL)}[self.gateway]
        tiles = {"type": "box", "layout": "horizontal", "spacing": "sm", "contents": [
            self._tile("ยุงรอบนี้", f"{self.mosq_total}", today,
                       BAD if self.mosq_total else INK, BAD_BG if self.mosq_total else PANEL),
            self._tile("ฮีตเตอร์", "–" if temp is None else f"{temp:.1f}°", "เกินขีด!" if hot else "ปกติ 35–37°",
                       WARN if hot else INK, WARN_BG if hot else PANEL),
            self._tile("Gateway", gw[0], "MQTT", gw[1], gw[2])]}
        body = [tiles]

        # receipt-style detail rows for the mosquito part
        if self.mosq_total:
            body += [{"type": "separator", "margin": "xl", "color": LINE_C},
                     {"type": "text", "text": "รายละเอียดการตรวจจับ", "size": "xs", "weight": "bold", "color": MUTED,
                      "margin": "lg"},
                     {"type": "text", "text": self.mosq_caption, "size": "xs", "color": GREY, "wrap": True},
                     {"type": "box", "layout": "vertical", "spacing": "sm", "margin": "md",
                      "contents": [self._row(k, v) for k, v in self.mosq_rows]}]

        # transit-style timeline for the other events
        if self.events:
            steps = [self._step(hhmm(t)[:5], f"{STYLE[k][0]} {text}", STYLE[k][5], i == len(self.events) - 1)
                     for i, (k, text, t) in enumerate(self.events)]
            body += [{"type": "separator", "margin": "xl", "color": LINE_C},
                     {"type": "text", "text": "ไทม์ไลน์", "size": "xs", "weight": "bold", "color": MUTED, "margin": "lg"},
                     {"type": "box", "layout": "vertical", "margin": "md", "contents": steps}]

        # callout with an accent bar when someone has to act
        if self.note:
            body.append({"type": "box", "layout": "horizontal", "margin": "xl", "backgroundColor": WARN_BG,
                         "cornerRadius": "8px", "contents": [
                             {"type": "box", "layout": "vertical", "width": "4px", "backgroundColor": "#F76B15",
                              "contents": [{"type": "filler"}]},
                             {"type": "box", "layout": "vertical", "flex": 1, "paddingAll": "10px", "contents": [
                                 {"type": "text", "text": "ควรทำ", "size": "xxs", "weight": "bold", "color": WARN},
                                 {"type": "text", "text": self.note, "size": "xs", "color": WARN, "wrap": True}]}]})

        footer = [{"type": "text", "text": thai_date(self.t), "size": "xxs", "color": GREY, "align": "center"}]
        if dashboard_url.startswith("https://"):   # LINE only opens https links
            footer.insert(0, {"type": "button", "style": "primary", "height": "sm", "color": NAVY,
                              "action": {"type": "uri", "label": "เปิด Dashboard", "uri": dashboard_url}})
        bubble = {"type": "bubble", "size": "mega", "header": header,
                  "body": {"type": "box", "layout": "vertical", "paddingAll": "16px", "contents": body},
                  "footer": {"type": "box", "layout": "vertical", "spacing": "sm", "paddingAll": "12px",
                             "contents": footer}}
        return {"type": "flex", "altText": self.text()[:400], "contents": bubble}


# ---------------------------------------------------------------- MQTT -> report

class Alerter:
    """Collects MQTT messages into Reports. No I/O here, so it can be tested with a fake clock."""

    def __init__(self, cooldown_s=300, heater_alert_c=40.0):
        self.cooldown_s = cooldown_s
        self.heater_alert_c = heater_alert_c
        self.last_sent = None             # time of the last card
        self.mosq = {}                    # node -> detections not yet reported
        self.mosq_conf = []
        self.mosq_since = None
        self.mosq_last = None
        self.events = []                  # [(kind, text, t)] not yet reported
        self.gateway_online = None        # None until the first online message
        self.hot = set()                  # nodes whose heater alert is active
        self.heater_c = {}                # node -> last heater temperature
        self.today = None
        self.today_count = 0              # detections since midnight (while this script runs)

    def on_message(self, topic, payload, now, retained=False):
        """Returns a list with at most one Report to send now."""
        parts = topic.split("/")
        if len(parts) != 3 or parts[0] != "moztrap":
            return []
        _, node, kind = parts

        if node == "gateway" and kind == "online":
            self._online(payload.strip() == "1", now, retained)
            return self._maybe_send(now)

        try:
            d = json.loads(payload)
        except ValueError:
            return []
        if not isinstance(d, dict):
            return []
        node = str(d.get("node_id") or node)
        temp = d.get("temp_c")
        if isinstance(temp, (int, float)):
            self.heater_c[node] = temp

        if kind == "event" and d.get("event") == "detect":
            self._detect(node, d.get("confidence"), now)
        elif kind == "status":
            self._heater(node, temp, now)
        return self._maybe_send(now)

    def tick(self, now):
        """Call about once a second: sends what was collected once the cooldown is over."""
        return self._maybe_send(now)

    def _maybe_send(self, now):
        if not (self.mosq or self.events):
            return []
        if self.last_sent is not None and now - self.last_sent < self.cooldown_s:
            return []
        return [self._report(now)]

    # -- collecting --

    def _detect(self, node, conf, now):
        day = datetime.fromtimestamp(now).date()
        if day != self.today:
            self.today, self.today_count = day, 0
        self.today_count += 1
        self.mosq[node] = self.mosq.get(node, 0) + 1
        if isinstance(conf, (int, float)) and 0 <= conf <= 1:
            self.mosq_conf.append(conf)
        if self.mosq_since is None:
            self.mosq_since = now
        self.mosq_last = now

    def _online(self, online, now, retained):
        before, self.gateway_online = self.gateway_online, online
        if before is None and (retained or online):
            return                         # state at start-up, not a change
        if before != online:
            self.events.append(("online", "Gateway กลับมาออนไลน์", now) if online
                               else ("offline", "Gateway ขาดการติดต่อ (LWT)", now))

    def _heater(self, node, temp, now):
        if not isinstance(temp, (int, float)):
            return
        if temp >= self.heater_alert_c and node not in self.hot:
            self.hot.add(node)
            self.events.append(("heater", f"ฮีตเตอร์ {node} ร้อน {temp:.1f}°C", now))
        elif temp < self.heater_alert_c - 2 and node in self.hot:   # 2 °C band so it does not flap
            self.hot.discard(node)

    # -- building the card --

    def _report(self, now):
        r = Report(t=now, events=list(self.events))
        total = sum(self.mosq.values())
        if total:
            r.mosq_total = total
            r.mosq_rows.append(("เครื่องดัก", ", ".join(
                f"{n} ({c})" if len(self.mosq) > 1 else n for n, c in sorted(self.mosq.items()))))
            if self.mosq_conf:
                best = max(self.mosq_conf)
                r.mosq_rows.append(("ความมั่นใจ AI", f"{round(best * 100)}%" if total == 1 else f"สูงสุด {round(best * 100)}%"))
            if total == 1:
                r.mosq_caption = "AI ได้ยินเสียงกระพือปีกยุง เครื่องเปิดพัดลมดูดแล้ว"
            else:
                mins = max(1, round((now - self.mosq_since) / 60))
                r.mosq_caption = f"ในช่วง {mins} นาทีที่ผ่านมา"
                r.mosq_rows.append(("ช่วงเวลา", f"{hhmm(self.mosq_since)[:5]} – {hhmm(now)[:5]}"))

            r.mosq_span = (self.mosq_since, self.mosq_last)
        r.gateway = self.gateway_online
        r.heaters = dict(self.heater_c)
        r.heater_limit = self.heater_alert_c
        r.today_count = self.today_count if self.today is not None else None

        gw = {True: "ออนไลน์", False: "ออฟไลน์", None: "ไม่ทราบ"}[self.gateway_online]
        r.status.append(("Gateway", gw, INK))
        for node, temp in sorted(self.heater_c.items()):
            hot = temp >= self.heater_alert_c
            r.status.append((f"ฮีตเตอร์ {node}", f"{temp:.1f}°C" + (" ⚠" if hot else ""), INK))
        if self.today is not None:
            r.status.append(("ยุงวันนี้", f"{self.today_count} ครั้ง", INK))

        kinds = {k for k, _, _ in self.events}
        if "heater" in kinds:
            r.note = "เฟิร์มแวร์ควรตัดฮีตเตอร์เอง ถ้ายังร้อนขึ้นให้ถอดปลั๊กเครื่อง"
        elif self.gateway_online is False:
            r.note = "เช็กไฟเลี้ยงและ Wi-Fi ของ gateway"

        self.mosq.clear()
        self.mosq_conf.clear()
        self.mosq_since = None
        self.events.clear()
        self.last_sent = now
        return r


# ---------------------------------------------------------------- LINE

def line_post(token, path, messages):
    """POST to the Messaging API. path: 'broadcast' sends, 'validate/broadcast' only checks."""
    body = json.dumps({"messages": messages}).encode()
    req = urllib.request.Request(f"{LINE_API}/{path}", data=body, method="POST", headers={
        "Content-Type": "application/json", "Authorization": f"Bearer {token}"})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status == 200, ""
    except urllib.error.HTTPError as e:
        detail = e.read().decode(errors="replace")[:500]
        if e.code == 429:
            detail = "quota or rate limit reached: " + detail
        return False, f"HTTP {e.code} {detail}"
    except OSError as e:
        return False, str(e)


def line_broadcast(token, text):
    """Plain text message (kept for quick tests)."""
    return line_post(token, "broadcast", [{"type": "text", "text": text[:5000]}])


def send_report(token, report, dashboard_url=""):
    ok, err = line_post(token, "broadcast", [report.flex(dashboard_url)])
    if not ok and err.startswith("HTTP 400"):           # card rejected: still get the news out
        ok, err2 = line_broadcast(token, report.text())
        err = f"card rejected ({err}); text fallback {'sent' if ok else 'failed: ' + err2}"
    return ok, err


def samples(now):
    """Example cards for --validate / --preview: [full card with every section, mosquito-only card]."""
    a = Alerter(cooldown_s=900)   # everything after the first detection lands on the card sent at `now`
    a.on_message("moztrap/gateway/online", "1", now - 900, retained=True)
    first = a.on_message("moztrap/trap-01/event", '{"node_id":"trap-01","event":"detect","confidence":0.91,"temp_c":36.4}', now - 900)
    for i, c in enumerate((0.84, 0.93, 0.88)):
        a.on_message("moztrap/trap-01/event", f'{{"event":"detect","confidence":{c}}}', now - 600 + i * 60)
    a.on_message("moztrap/trap-01/status", '{"temp_c":40.8}', now - 500)
    a.on_message("moztrap/gateway/online", "0", now - 400)
    a.on_message("moztrap/gateway/online", "1", now - 300)
    full = a.tick(now)
    return full + first


# ---------------------------------------------------------------- self-test

def selftest():
    """Replays a made-up night against a fake clock and prints what would be sent."""
    a = Alerter(cooldown_s=300, heater_alert_c=40.0)
    t0 = time.time()
    script = [
        (0, "moztrap/gateway/online", "1", True),
        (10, "moztrap/trap-01/status", '{"node_id":"trap-01","temp_c":36.5}', False),
        (20, "moztrap/trap-01/event", '{"node_id":"trap-01","event":"detect","confidence":0.91}', False),
        (60, "moztrap/trap-01/event", '{"node_id":"trap-01","event":"detect","confidence":0.85}', False),
        (90, "moztrap/trap-01/event", '{"node_id":"trap-01","event":"detect","confidence":0.88}', False),
        (120, "moztrap/trap-01/status", '{"node_id":"trap-01","temp_c":40.4}', False),
        (130, "moztrap/trap-01/status", '{"node_id":"trap-01","temp_c":40.8}', False),
        (200, "moztrap/trap-01/status", '{"node_id":"trap-01","temp_c":36.0}', False),
        (250, "moztrap/gateway/online", "0", False),
        (400, "moztrap/gateway/online", "1", False),
        (500, "moztrap/trap-01/event", "not json", False),
    ]
    sent = []
    for sec in range(0, 1000):
        now = t0 + sec
        for at, topic, payload, retained in script:
            if at == sec:
                sent += [(sec, m) for m in a.on_message(topic, payload, now, retained)]
        sent += [(sec, m) for m in a.tick(now)]
    for sec, m in sent:
        print(f"--- t={sec}s ---\n{m.text()}\n")
    # t=20 first detection goes out at once; detections at 60/90 + heater (120) + offline (250) are
    # collected into ONE card at t=320; back online (400) waits for the next window (t=620).
    got = [(sec, m.kind, m.mosq_total, [k for k, _, _ in m.events]) for sec, m in sent]
    expect = [(20, "mosquito", 1, []), (320, "heater", 2, ["heater", "offline"]), (620, "online", 0, ["online"])]
    ok = got == expect and ("ยุงวันนี้", "3 ครั้ง", INK) in sent[1][1].status
    for _, m in sent:                              # every card must stay within LINE's size limit
        ok = ok and len(json.dumps(m.flex("https://example.com"))) < 30000 and len(m.flex()["altText"]) <= 400
    print("SELFTEST", "PASS" if ok else f"FAIL: got {got}")
    return 0 if ok else 1


# ---------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dry-run", action="store_true", help="print messages instead of sending them to LINE")
    ap.add_argument("--selftest", action="store_true", help="offline test with fake messages")
    ap.add_argument("--validate", action="store_true", help="let LINE check the card layouts; sends nothing")
    ap.add_argument("--preview", action="store_true", help="send one sample card with every section")
    args = ap.parse_args()
    if args.selftest:
        return selftest()

    load_env()
    token = os.environ.get("LINE_CHANNEL_ACCESS_TOKEN", "").strip()
    dashboard_url = os.environ.get("DASHBOARD_URL", "").strip()

    if args.validate or args.preview:
        if not token:
            print("LINE_CHANNEL_ACCESS_TOKEN is not set in .env")
            return 1
        cards = samples(time.time())
        if args.preview:
            cards = cards[:1]                      # just the full card: one message
        bad = 0
        for r in cards:
            ok, err = line_post(token, "validate/broadcast" if args.validate else "broadcast", [r.flex(dashboard_url)])
            bad += not ok
            print(f"{r.headline()}: {'OK' if ok else 'FAILED ' + err}")
        return 1 if bad else 0

    import paho.mqtt.client as mqtt

    dry = args.dry_run or os.environ.get("LINE_DRY_RUN", "0") == "1"
    missing = [k for k in ("MQTT_HOST", "MQTT_USER", "MQTT_PASSWORD")
               if not os.environ.get(k) or os.environ[k].startswith("xxxxxxxx") or os.environ[k] == "your-password"]
    if missing:
        print(f"missing in .env: {', '.join(missing)} (copy .env.example to .env and fill it in)")
        return 1
    if not dry and not token:
        print("LINE_CHANNEL_ACCESS_TOKEN is not set in .env (or run with --dry-run)")
        return 1
    host, port = os.environ["MQTT_HOST"], int(os.environ.get("MQTT_PORT", "8883"))
    alerter = Alerter(cooldown_s=int(os.environ.get("ALERT_COOLDOWN_S", "300")),
                      heater_alert_c=float(os.environ.get("HEATER_ALERT_C", "40")))
    inbox = queue.Queue()   # paho thread -> main thread, so a slow LINE call never blocks MQTT

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"moztrap-line-{random.randint(0, 99999)}")
    client.username_pw_set(os.environ["MQTT_USER"], os.environ["MQTT_PASSWORD"])
    ca = ROOT / "gateway" / "emqxsl-ca.crt"
    client.tls_set(ca_certs=str(ca) if ca.exists() else None, cert_reqs=ssl.CERT_REQUIRED)

    def on_connect(c, userdata, flags, reason, props):
        if reason.is_failure:
            hint = " -> check MQTT_USER / MQTT_PASSWORD in .env" if "authori" in str(reason).lower() else ""
            print(f"[{hhmm(time.time())}] MQTT connect FAILED: {reason}{hint}")
            return
        print(f"[{hhmm(time.time())}] MQTT connected, subscribing moztrap/#")
        c.subscribe("moztrap/#", qos=1)

    def on_disconnect(c, userdata, flags, reason, props):
        print(f"[{hhmm(time.time())}] MQTT disconnected ({reason}), paho will reconnect")

    def on_message(c, userdata, msg):
        inbox.put((msg.topic, msg.payload.decode(errors="replace"), bool(msg.retain)))

    client.on_connect, client.on_disconnect, client.on_message = on_connect, on_disconnect, on_message
    client.reconnect_delay_set(1, 30)
    client.connect_async(host, port)
    client.loop_start()
    print(f"LINE alerts {'DRY-RUN (not sending)' if dry else 'ON'} · max 1 card / {alerter.cooldown_s}s · "
          f"heater alert {alerter.heater_alert_c}°C · Ctrl+C to stop")

    def send(report):
        if dry:
            print(f"[{hhmm(time.time())}] (dry-run) would send card:\n{report.text()}\n")
            return
        ok, err = send_report(token, report, dashboard_url)
        print(f"[{hhmm(time.time())}] LINE {'sent' if ok else 'FAILED'}: {report.headline()} {err}")

    try:
        while True:
            try:
                topic, payload, retained = inbox.get(timeout=1)
                for report in alerter.on_message(topic, payload, time.time(), retained):
                    send(report)
            except queue.Empty:
                pass
            for report in alerter.tick(time.time()):
                send(report)
    except KeyboardInterrupt:
        pass
    finally:
        client.loop_stop()
        client.disconnect()
    return 0


if __name__ == "__main__":
    sys.exit(main())
