# MozTrap Dashboard

เปิดใช้: `open dashboard/index.html` → กด **⚙ ตั้งค่า** → ใส่ host / port `8084` / user / password → เชื่อมต่อ
(ไม่ต้องมี server, เปิดผ่าน `file://` ได้เลย · password ไม่ถูกเก็บ)

## โครงสร้าง

```text
dashboard/
├── index.html          markup ทั้งหน้า + SVG icon sprite + ลำดับการโหลดไฟล์
├── css/                โหลดตามลำดับนี้ (responsive ต้องอยู่ท้ายสุด)
│   ├── theme.css       color tokens light/dark, ฟอนต์, base
│   ├── layout.css      sidebar + main column
│   ├── components.css  flow bar, tiles, charts, gauge, recent, event log, toast
│   └── responsive.css  breakpoints (≤1360, ≤900, ≤640 px)
└── js/                 classic <script> (ไม่ใช่ ES module เพื่อให้เปิด file:// ได้) · ลำดับสำคัญ
    ├── config.js       ค่าคงที่ (SOUND_THRESHOLD_DBFS, SND_POINTS, ...) + helper ตรวจค่าจาก MQTT
    ├── ui.js           sidebar, ปุ่มตั้งค่า, theme, flow bar, tile(), gauge()
    ├── charts.js       Chart.js: เสียง, spectrum, อุณหภูมิ + recolor ตามธีม
    ├── panels.js       event log, ยุงที่ตรวจพบล่าสุด, toast, ตัวจับ "ขาดการติดต่อ"
    ├── handlers.js     packet loss จาก seq, onStatus / onEvent / onEnv
    └── connection.js   mqtt.connect (WSS), event ของ client, เริ่มต้นหน้า
```

ไฟล์ JS ใช้ global scope ร่วมกัน: ไฟล์หลังเรียกของไฟล์ก่อนได้ ถ้าเพิ่มไฟล์ใหม่ให้ใส่ใน `index.html` ตามลำดับ dependency

## Library (CDN, pin version)

- mqtt.js 5.10.1, Chart.js 4.4.1, ฟอนต์ IBM Plex Sans Thai (Google Fonts)

## กฎ

- ห้ามใส่ mock data ในหน้า (ทดสอบด้วย `tools/sim_gateway.py` แทน)
- ข้อมูลจาก MQTT ใส่ DOM ด้วย `textContent` เท่านั้น ห้าม `innerHTML`
