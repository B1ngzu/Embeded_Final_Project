# MozTrap: AI Mosquito Detection and Trapping System

เครื่องดักยุงอัจฉริยะที่ใช้ AI ฟังเสียงกระพือปีกยุงบน ESP32-S3 แล้วสั่งพัดลมดูดยุงเข้าถุงเฉพาะตอนที่ตรวจพบ ล่อยุงด้วย CO₂ จากยีสต์และความร้อนใกล้เคียงผิวคน ไม่ใช้สารเคมี จึงเปิดใช้ตอนคนนอนอยู่ได้

โปรเจกต์จบวิชา **Embedded System (2110356)** ภาควิชาวิศวกรรมคอมพิวเตอร์ จุฬาลงกรณ์มหาวิทยาลัย ปีการศึกษา 2569 ภายใต้ธีม *Smart Devices*

---

## ปัญหา

ยุงรบกวนการนอนของนิสิตที่อยู่หอพักและคอนโด และเป็นพาหะของโรคอย่างไข้เลือดออก วิธีที่ใช้กันทั่วไปยังไม่ตอบโจทย์

- เครื่องไล่ยุงไฟฟ้าและสเปรย์ปล่อยสารเคมีต่อเนื่องแม้ไม่มียุง และใช้ตอนมีคนอยู่ใกล้ไม่ได้
- เครื่องดักยุงที่ขายทั่วไปส่วนใหญ่ล่อด้วยไฟ UV ซึ่งได้ผลกับยุงน้อย
- ไม่มีข้อมูลว่ามียุงมากแค่ไหน มาช่วงเวลาไหน และวิธีที่ใช้ได้ผลจริงหรือไม่

## จุดต่างจากเครื่องดักยุงทั่วไป

| | เครื่องดักยุงทั่วไป | MozTrap |
| --- | --- | --- |
| ตัวล่อ | ไฟ UV | CO₂ (ยีสต์ + น้ำตาล) และฟิล์มความร้อน ~37°C |
| พัดลมดูด | เปิดตลอดเวลา | AI สั่งเปิดแรงเมื่อตรวจพบยุง |
| ข้อมูล | ไม่มี | จำนวนยุงรายโหนดและรายชั่วโมงบนแดชบอร์ด |
| การตัดสินใจ | ตั้งเวลาหรือเปิดค้าง | AI ทำนายช่วงยุงออก แล้วเปิดตัวล่อล่วงหน้า |

---

## สถาปัตยกรรมระบบ

```mermaid
flowchart LR
  subgraph Node["Sensor node · ESP32-S3 (trap-01)"]
    MIC["INMP441<br/>I2S 16 kHz"] --> AI1["TinyML<br/>mosquito vs noise"]
    DS["DS18B20<br/>1-Wire"] --> PID["Heater PID"]
    AI1 --> CTRL["Actuator control"]
    PID --> HEAT["Heater film<br/>IRLZ44N"]
    CTRL --> FAN["Fan 120 mm<br/>PWM 25 kHz + TACH"]
    CTRL --> SERVO["Servo flap<br/>MG996R"]
    TX["ESP-NOW TX<br/>seq + ACK/retry"]
    MIC --> TX
    DS --> TX
    AI1 --> TX
    LD["LD2410C<br/>OUT → interrupt"] --> TX
  end

  subgraph GW["Gateway · ESP32-S3"]
    RX["ESP-NOW RX<br/>callback → queue"] --> ACK["ackTask (prio 5)<br/>ACK + dedup"]
    ACK --> PQ[["pubQueue"]]
    SCD["SCD40<br/>I2C 0x62"] --> ENV["publishEnv()<br/>every 5 s"]
    BH["BH1750<br/>I2C 0x23"] --> ENV
    PQ --> PUB["loop(): MQTT publish<br/>PubSubClient + TLS"]
    ENV --> PUB
    BUF[("Flash buffer<br/>(planned)")]
  end

  subgraph Cloud["Cloud"]
    EMQX["EMQX Serverless<br/>MQTT broker"]
    DB[("Data logger / DB<br/>(planned, M5)")]
  end

  TX -- "ESP-NOW (2.4 GHz)<br/>packed struct Msg" --> RX
  ACK -- "ACK (same seq)" --> TX
  PUB -- "MQTT over TLS :8883<br/>moztrap/#" --> EMQX
  EMQX -- "MQTT over WSS :8084" --> DASH["Web dashboard<br/>dashboard/index.html"]
  EMQX --> DB
  EMQX --> LINE["LINE Messaging API<br/>(planned, M6)"]
  PUB -. "lure on/off (planned)" .-> TX
```

| ชั้น | อุปกรณ์ / บริการ | หน้าที่ |
| --- | --- | --- |
| Sensor node | ESP32-S3 DevKitC-1 N16R8 | อ่านไมค์และอุณหภูมิ รัน AI คุมพัดลม เซอร์โว ฮีตเตอร์ ส่งข้อมูลไป gateway ผ่าน ESP-NOW (M3: ไม่ส่งขึ้น cloud ตรง) |
| Gateway | ESP32-S3 DevKitC-1 N16R8 | รับ ESP-NOW ตอบ ACK ตัด duplicate อ่าน sensor ของตัวเอง แล้ว publish JSON ผ่าน MQTT/TLS |
| Cloud | EMQX Serverless (`*.emqxsl.com`) | MQTT broker, TLS 8883 สำหรับ gateway, WSS 8084 (`/mqtt`) สำหรับ dashboard |
| Dashboard | `dashboard/index.html` (mqtt.js + Chart.js) | subscribe `moztrap/#` แสดงค่าแบบ real-time, สถานะออนไลน์จาก LWT, อัตราแพ็กเก็ตหายจาก `seq` |

### Data flow

```mermaid
sequenceDiagram
  autonumber
  participant N as Node (trap-01)
  participant G as Gateway
  participant B as EMQX (cloud)
  participant D as Dashboard

  G->>B: CONNECT (TLS, user/pass, LWT online=0)
  G->>B: PUBLISH moztrap/gateway/online = 1 (retained)
  D->>B: CONNECT (WSS) + SUBSCRIBE moztrap/#

  loop ทุก ~2 s
    N->>N: อ่าน DS18B20 + INMP441 (RMS dBFS)
    N->>G: ESP-NOW Msg {type=DATA, seq, temp_c, sound_dbfs, ...}
    G-->>N: ESP-NOW Msg {type=ACK, seq}
    Note over N,G: ไม่ได้ ACK ใน 250 ms → ส่งซ้ำ (สูงสุด 3 ครั้ง)<br/>LOST 5 ครั้งติด → node เปลี่ยน channel หา gateway
    G->>G: dedup ด้วย (node_id, seq)
    G->>B: PUBLISH moztrap/trap-01/status (JSON)
    B->>D: moztrap/trap-01/status
  end

  loop ทุก 5 s
    G->>G: อ่าน SCD40, BH1750
    G->>B: PUBLISH moztrap/gateway/env (JSON)
    B->>D: moztrap/gateway/env
  end

  Note over G,B: gateway หลุด → broker ส่ง LWT online=0 → dashboard ขึ้น "ออฟไลน์"
```

### Closed loop ของ AI

1. **ตรวจจับยุงบนโหนด (on-device):** โมเดลจำแนกเสียง 2 คลาส `mosquito` / `noise` รันบน ESP32-S3 ทุก 250 ms
   - นับเป็น "เจอยุง" เมื่อความมั่นใจ ≥ 0.8 อย่างน้อย 3 ใน 5 หน้าต่างล่าสุด
   - จากนั้นเปิดฝาช่องดัก เปิดพัดลมเต็มรอบ 10 วินาที แล้วปิด รอ 1 วินาทีให้เงียบก่อนฟังต่อ
2. **ทำนายช่วงยุงออกบนเกตเวย์:** ใช้เวลา อุณหภูมิ ความชื้น แสง CO₂ การมีคนอยู่ และจำนวนยุงย้อนหลัง ทำนายจำนวนยุงในอีก 30 นาที แล้วสั่งเปิดหรือปิดตัวล่อ (ฮีตเตอร์ + พัดลมรอบต่ำ) ของแต่ละโหนด

> เสียงพัดลมของเครื่องเองกลบเสียงยุง ระบบจึงฟังสลับกับดูด (duty cycle) ไม่ฟังระหว่างที่พัดลมทำงานแรง

---

## ฮาร์ดแวร์

### เซนเซอร์ (5 ชนิด)

| ตำแหน่ง | อุปกรณ์ | หน้าที่ | อินเทอร์เฟซ |
| --- | --- | --- | --- |
| โหนด | INMP441 | ฟังเสียงกระพือปีกยุง | I2S |
| โหนด | DS18B20 (probe) | วัดอุณหภูมิฟิล์มความร้อน | 1-Wire |
| โหนด | LD2410C | ตรวจว่ามีคนอยู่ในห้อง (mmWave 24 GHz) · ย้ายจากเกตเวย์ 6 ธ.ค. เพราะต้องใช้ 5V จาก LM2596 ฝั่งโหนด | OUT (+ UART ไว้ดูระยะ) |
| เกตเวย์ | SCD40 | CO₂ อุณหภูมิ ความชื้นของห้อง | I2C (0x62) |
| เกตเวย์ | BH1750 | ความเข้มแสง | I2C (0x23) |

### ตัวขับ

| อุปกรณ์ | หน้าที่ | ควบคุมด้วย |
| --- | --- | --- |
| Arctic P12 Pro PST (120 mm, 4-pin) | ดูดยุงลงถุงตาข่าย | PWM 25 kHz + อ่าน TACH |
| MG996R | เปิดปิดฝาช่องดัก กันยุงหนีตอนพัดลมหยุด | PWM 50 Hz |
| ฟิล์ม polyimide 12V 4.5W | ตัวล่อความร้อน ~37°C | IRLZ44N + PID |

### ส่วนอื่น

- ESP32-S3 DevKitC-1 N16R8 × 2 (โหนด + เกตเวย์)
- ท่ออะคริลิกใส ID 114 / OD 120 mm ยาว 25 ซม., ถุงไนลอน 100 mesh
- ชุดผลิต CO₂ จากยีสต์, แผ่นเทปฟอยล์อะลูมิเนียมกระจายความร้อน
- อะแดปเตอร์ 12V 2A, LM2596 (12V → 5V), IRLZ44N, ตัวเก็บประจุ 10000 µF, ตัวต้านทาน 4.7 kΩ

### วงจร

ภาพรวมการต่อสายบนบอร์ดทดลอง (ซ้าย = โหนด, ขวา = เกตเวย์) ดูแบบหมุน/ซูมได้ที่ [`hardware/circuit-3d.html`](hardware/circuit-3d.html) (ดาวน์โหลดแล้วเปิดในเบราว์เซอร์)

![MozTrap circuit 3D](hardware/circuit-3d.png)

**ไฟเลี้ยง**

```mermaid
flowchart LR
  AD["Adapter 12V 2A"] --> R12(("12V rail"))
  R12 --> LM["LM2596<br/>ตั้ง 5.0V ก่อนต่อโหลด"]
  R12 --> FANP["พัดลม ขา 2 (+12V)"]
  R12 --> HTR["ฟิล์มความร้อน สาย A"]
  HTR --> Q["IRLZ44N Drain"]
  Q --> GND(("GND รวม"))
  LM --> R5(("5V rail"))
  R5 --> ESPN["ESP32 โหนด ขา 5V"]
  R5 --> SV["MG996R (+)"]
  R5 --> CAP["10000 µF"]
  R5 --> LDV["LD2410C VCC (5V)"]
  ESPN --> R33(("3V3 ของโหนด"))
  R33 --> MICV["INMP441 VDD"]
  R33 --> DSV["DS18B20 +"]
  USB["USB 5V"] --> ESPG["ESP32 เกตเวย์"]
  ESPG --> I2CV["SCD40 / BH1750 VCC (3V3)"]
```

**สัญญาณ**

```mermaid
flowchart LR
  subgraph N["ESP32-S3 โหนด"]
    G4[GPIO4]; G5[GPIO5]; G6[GPIO6]; G7[GPIO7]
    G15[GPIO15]; G16[GPIO16]; G17[GPIO17]; G18[GPIO18]
    G8[GPIO8]; G9[GPIO9]; G10[GPIO10]
  end
  G4 -- SCK --> MIC[INMP441]
  G5 -- WS --> MIC
  MIC -- SD --> G6
  G7 <-->|1-Wire DAT| DS[DS18B20]
  G15 -- "PWM 25 kHz" --> FAN[Arctic P12 Pro PST]
  FAN -- "TACH (4.7k pull-up)" --> G16
  G17 -- "PWM 50 Hz" --> SV[MG996R]
  G18 -- "Gate (4.7k pull-down)" --> Q[IRLZ44N]
  LD[LD2410C] -- "OUT (HIGH = มีคน)" --> G8
  LD -- "UART TX 256000" --> G9
  G10 -- "UART RX" --> LD

  subgraph G["ESP32-S3 เกตเวย์"]
    H15[GPIO15 SDA]; H16[GPIO16 SCL]
  end
  H15 <-->|I2C| SCD[SCD40 0x62]
  H16 --> SCD
  H15 <-->|I2C| BH[BH1750 0x23]
  H16 --> BH
```

### การต่อขา

ขาสัญญาณทั้งหมดอยู่บนหัวต่อ **J1** ของ DevKitC-1

**โหนด**

| ขา ESP32 | ต่อกับ | หมายเหตุ |
| --- | --- | --- |
| GPIO4 | INMP441 SCK | I2S BCLK |
| GPIO5 | INMP441 WS | I2S LRCLK |
| GPIO6 | INMP441 SD | ขา L/R ของไมค์ต่อ GND |
| GPIO7 | DS18B20 DAT | บอร์ดโมดูลมี pull-up 4.7 kΩ แล้ว |
| GPIO15 | พัดลม ขา 4 (PWM) | วัดแรงดันขานี้ก่อนต่อ ถ้าราว 5V ให้ขับผ่าน MOSFET แบบ open-drain |
| GPIO16 | พัดลม ขา 3 (TACH) | 4.7 kΩ pull-up ไป 3V3, interrupt |
| GPIO17 | MG996R signal | ไฟเลี้ยงเซอร์โว 5V จาก LM2596 |
| GPIO18 | IRLZ44N Gate | 4.7 kΩ จาก Gate ลง GND |
| GPIO8 | LD2410C OUT | HIGH = มีคน, interrupt · VCC ของ LD2410C จากราง 5V (LM2596) ห้ามใช้ 3V3 |
| GPIO9 | LD2410C TX | UART1 RX 256000 · ใช้กับ `tests/ld2410_test` ดูระยะ |
| GPIO10 | LD2410C RX | UART1 TX |

**เกตเวย์**

| ขา ESP32 | ต่อกับ | หมายเหตุ |
| --- | --- | --- |
| GPIO15 | SDA (SCD40, BH1750) | `Wire.begin(15, 16)` |
| GPIO16 | SCL (SCD40, BH1750) | |

> ก่อนจ่ายไฟครั้งแรก: ตั้ง LM2596 ให้ออก 5.0V ก่อนต่อโหลด, GND ทุกจุดต้องต่อรวมกัน, อย่าจ่ายไฟ USB กับขา 5V พร้อมกัน

---

## โครงสร้าง repository

```
.
├── node/              # เฟิร์มแวร์โหนด: ESP-NOW + ACK/retry, DS18B20, INMP441, LD2410C (→ TinyML, actuator)
├── gateway/           # เฟิร์มแวร์เกตเวย์: ackTask, dedup, MQTT/TLS + LWT, SCD40/BH1750 (LD2410C ย้ายไปโหนดแล้ว)
│   └── emqxsl-ca.crt  # root CA ของ EMQX (DigiCert Global Root G2)
├── dashboard/         # index.html: MQTT over WSS + Chart.js
├── ai/
│   ├── audio/         # ข้อมูลเสียง + ไลบรารีจาก Edge Impulse
│   └── predict/       # โมเดลทำนายช่วงยุงออก
├── hardware/          # circuit-3d.html (โมเดลวงจร 3D), circuit-3d.png
├── tests/mic_test/    # ทดสอบไมค์ INMP441 อย่างเดียว
├── tools/             # setup_mac.sh, sim_gateway.py (mock สำหรับเทสเท่านั้น)
├── docs/              # HANDOFF.md, CHECKSHEET.md (คำสั่งเช็ก/flash/debug)
└── README.md
```

---

## เริ่มต้นใช้งาน

### 1. เฟิร์มแวร์

ต้องมี [arduino-cli](https://arduino.github.io/arduino-cli/) + ESP32 core 3.x (macOS: `tools/setup_mac.sh` ติดตั้งให้ครบ)

1. Clone repository แล้วคัดลอก `gateway/secrets.example.h` → `gateway/secrets.h` และ `node/secrets.example.h` → `node/secrets.h` แล้วกรอกค่า (ไฟล์ `secrets.h` อยู่ใน `.gitignore` ห้าม commit)
   ```c
   // gateway/secrets.h
   #define WIFI_SSID      "..."   // 2.4 GHz เท่านั้น
   #define WIFI_PASSWORD  "..."
   #define MQTT_HOST      "xxxxxxxx.ala.asia-southeast1.emqxsl.com"
   #define MQTT_PORT      8883
   #define MQTT_USER      "..."
   #define MQTT_PASSWORD  "..."
   #define MQTT_CA_CERT   R"PEM(...)PEM"   // เนื้อหา gateway/emqxsl-ca.crt
   ```
2. เลือก FQBN ตามช่องที่เสียบ
   ```bash
   FQBN_USB=esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc       # ช่อง USB (usbmodem*)
   FQBN_COM=esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default   # ช่อง COM (usbserial-*)
   ```
3. แฟลช gateway ก่อน แล้วจด `Gateway MAC` กับ `Wi-Fi channel` จาก Serial
   ```bash
   tools/bin/arduino-cli compile --fqbn $FQBN_USB -u -p /dev/cu.usbmodemXXXX gateway
   ```
4. ใส่ MAC/channel ลง `node/secrets.h` แล้วแฟลช node
   ```bash
   tools/bin/arduino-cli compile --fqbn $FQBN_COM -u -p /dev/cu.usbserial-XXXX node
   ```

คำสั่งเช็กและวิธีแก้ปัญหาทั้งหมดอยู่ใน [`docs/CHECKSHEET.md`](docs/CHECKSHEET.md)

### 2. โมเดลเสียง

1. Clone โปรเจกต์สาธารณะ [Mosquito detection using TinyML](https://studio.edgeimpulse.com/public/66054/latest) เข้าบัญชี Edge Impulse
2. เพิ่มคลิปยุงลาย (*Aedes aegypti*, *Aedes albopictus*) จาก [HumBugDB](https://zenodo.org/record/4904800) แปลงเป็น 16 kHz
3. เพิ่มเสียง noise ที่อัดด้วย INMP441 ในห้องจริง (แอร์ พัดลม เสียงพูด)
4. ใช้ MFE + NN classifier, quantize เป็น int8
5. Export เป็น **Arduino library** แล้ววางไว้ใน `ai/audio/`

### 3. คลาวด์และแดชบอร์ด

เปิด `dashboard/index.html` ในเบราว์เซอร์ ใส่ host, WSS port 8084, user/รหัส ของ EMQX แล้วกดเชื่อมต่อ (subscribe `moztrap/#`)

---

## รูปแบบข้อมูล

**โหนด ↔ เกตเวย์ (ESP-NOW, packed struct ใน `msg.h` ต้องเหมือนกันทั้งสองฝั่ง)**

```c
typedef struct __attribute__((packed)) {
  uint8_t  type;        // MSG_DATA = 1, MSG_ACK = 2
  uint8_t  event;       // EV_TELEMETRY = 0, EV_DETECT = 1
  uint32_t seq;         // +1 ต่อข้อความใหม่, ส่งซ้ำใช้เลขเดิม
  char     node_id[12]; // "trap-01"
  float    temp_c;      // DS18B20 (NaN ถ้าไม่มี probe)
  float    confidence;  // ความมั่นใจของ AI ตอน EV_DETECT
  float    sound_dbfs;  // ระดับเสียง RMS จาก INMP441
  uint8_t  presence;    // LD2410C บนโหนด: 1 = มีคน, 0 = ไม่มี
} Msg;
```

- โหนดส่ง `MSG_DATA` แล้วรอ `MSG_ACK` ที่มี `seq` เดียวกัน 250 ms, ส่งซ้ำสูงสุด 3 ครั้ง
- เกตเวย์ ACK ทุกข้อความ (รวมตัวซ้ำ) แต่ publish เฉพาะ `seq` ใหม่ของแต่ละ `node_id`

**MQTT topics (เกตเวย์ → EMQX)**

| Topic | ตัวอย่าง payload |
| --- | --- |
| `moztrap/<node_id>/status` | `{"node_id":"trap-01","seq":62,"temp_c":28.4,"sound_dbfs":-36.9,"presence":1,"event":"telemetry","rx_ms":227178}` |
| `moztrap/<node_id>/event` | `{"node_id":"trap-01","seq":63,"temp_c":28.4,"sound_dbfs":-18.2,"presence":1,"event":"detect","confidence":0.91,"rx_ms":229180}` |
| `moztrap/gateway/env` | `{"co2_ppm":812,"temp_c":27.9,"rh":61.5,"lux":143,"ms":231180}` |
| `moztrap/gateway/online` | `1` / `0` (retained, `0` มาจาก LWT ตอนเกตเวย์หลุด) |
| `moztrap/<node_id>/cmd` | คำสั่งเปิดปิดตัวล่อ (planned) |

ค่าที่ sensor ยังไม่ได้ต่อหรืออ่านไม่ได้จะเป็น `null`

---

## Embedded Engineering Depth

| ข้อ | สิ่งที่ทำ |
| --- | --- |
| E1 RTOS multitasking | เกตเวย์: ESP-NOW callback → `rxQueue` → `ackTask` (priority 5) → `pubQueue` → `loop()` publish ทำให้ ACK ไม่ต้องรอ TLS · โหนด (planned): task รับเสียง (I2S DMA), inference, ควบคุมตัวขับ |
| E2 Interrupt-driven I/O | โหนด: นับรอบพัดลมจาก TACH และรับการเปลี่ยนสถานะ OUT ของ LD2410C ด้วย interrupt |
| E4 Reliable communication | ESP-NOW พร้อม `seq` + ACK + retry 3×250 ms, dedup ที่เกตเวย์, โหนดหา channel ใหม่เองเมื่อหลุด, MQTT reconnect แบบ non-blocking + LWT · (planned) พักข้อมูลลง flash ตอนออฟไลน์ |
| E5 Security | MQTT over TLS ตรวจ certificate ด้วย root CA, username/password, ความลับอยู่ใน `secrets.h` / `.env` ที่ไม่ commit |
| E7 On-device AI | โมเดลตรวจจับเสียงยุงรันบน ESP32-S3 |

---

## การทดสอบ

ติดตั้งจริงในห้องพักของสมาชิก ทดสอบต่อเนื่องอย่างน้อย 24 ชั่วโมง และในห้องจริงอย่างน้อย 7 คืน

| Metric | วิธีวัด |
| --- | --- |
| AI precision / recall | เทียบจำนวนที่ AI ตรวจพบกับจำนวนยุงในถุงที่นับด้วยมือ และทดสอบกับเสียงที่อัดเองใน 3 สภาพ: ห้องเงียบ เปิดแอร์ มีคนคุยกัน |
| Packet delivery rate | นับ `seq` ที่เกตเวย์ได้รับเทียบกับที่โหนดส่ง |
| End-to-end latency | เวลาจากตรวจพบยุงถึงพัดลมทำงาน และถึงแสดงบนแดชบอร์ด |
| Uptime | ทดสอบต่อเนื่องอย่างน้อย 24 ชั่วโมง |

กรณีล้มเหลวที่ทดสอบ: Wi-Fi หลุด, คลาวด์ล่ม, ถอดเซนเซอร์ระหว่างทำงาน, ไฟดับ

ผลการทดสอบอยู่ใน `docs/`

---

## ความปลอดภัย

- ตะแกรงครอบพัดลม และ timeout ของพัดลมกับเซอร์โว
- จำกัด duty ของฮีตเตอร์ในเฟิร์มแวร์ และตัดอัตโนมัติเมื่อเกิน 40°C
- ขวดยีสต์วางบนถาดรอง แยกจากวงจร และมีทางระบายแรงดัน
- ไฟบ้านเข้าผ่านอะแดปเตอร์สำเร็จรูปเท่านั้น

---

## ทีม

| สมาชิก | บทบาท |
| --- | --- |
| [ชื่อ] | System Architect & Integration, Gateway & Cloud |
| [ชื่อ] | Embedded Developer (Sensor Node) & AI |
| [ชื่อ] | Dashboard Developer, Project Manager & Test Lead |

---

## อ้างอิงและเครดิต

- Kiskin et al., *HumBugDB: A Large-scale Acoustic Mosquito Dataset*, NeurIPS Datasets and Benchmarks 2021 · [humbug.ox.ac.uk](https://humbug.ox.ac.uk/article/neurips) · [Zenodo](https://zenodo.org/record/4904800) · [GitHub](https://github.com/HumBug-Mosquito/HumBugDB)
- Shankar-16, *Mosquito detection using TinyML* (Edge Impulse public project) · [studio.edgeimpulse.com/public/66054](https://studio.edgeimpulse.com/public/66054/latest)
- M. Rovai et al., *wingbeat-mosquito-tinyml*, ACM Conference on Information Technology for Social Good 2022 · [GitHub](https://github.com/Mjrovai/wingbeat-mosquito-tinyml)
