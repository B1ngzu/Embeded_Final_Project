# MozTrap Check Sheet

คำสั่งทั้งหมดรันจากโฟลเดอร์โปรเจกต์:

```bash
cd ~/Documents/01_Uni/EMBED/Embed_finalproject
```

## 0. ข้อมูลอ้างอิง

|                               | บอร์ด A = Node                     | บอร์ด B = Gateway                |
| ----------------------------- | --------------------------------------- | ------------------------------------- |
| MAC                           | `d8:85:ac:d5:07:5c`                   | `d8:85:ac:d4:ea:30`                 |
| ช่องที่เห็น Serial | **COM** (`/dev/cu.usbserial-*`) | **USB** (`/dev/cu.usbmodem*`) |
| FQBN ที่ flash ไว้      | `...,CDCOnBoot=default`               | `...,CDCOnBoot=cdc`                 |

- FQBN เต็ม: `esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=<cdc|default>`
  - เสียบช่อง USB ใช้ `cdc` / เสียบช่อง COM ใช้ `default` (ถ้าใช้ผิด จะไม่เห็น Serial แต่บอร์ดยังทำงาน)
- Wi-Fi: hotspot มือถือ **2.4 GHz** (iPhone: เปิด Maximize Compatibility)
- ESP-NOW channel = channel ของ hotspot (node หา channel เองถ้า LOST 5 ครั้งติด)

## 1. หาพอร์ต / เช็กว่าเป็นบอร์ดไหน

```bash
ls /dev/cu.usb*
tools/bin/arduino-cli board list
~/Library/Arduino15/packages/esp32/tools/esptool_py/*/esptool --port <PORT> read-mac
```

- [ ] เจอพอร์ต `usbserial-*` (COM) หรือ `usbmodem*` (USB)
- [ ] MAC ตรงกับบอร์ดที่ตั้งใจ (`d5:07:5c` = A, `d4:ea:30` = B)

## 2. ดู Serial

```bash
.venv/bin/python -m serial.tools.miniterm <PORT> 115200      # ออก: Ctrl+]
# หรือ
tools/bin/arduino-cli monitor -p <PORT> -c baudrate=115200   # ออก: Ctrl+C
```

ไม่มีอะไรขึ้น → กด **RST** บนบอร์ด / เช็กว่าเสียบถูกช่อง (ดูตารางข้อ 0)
เปิด Serial ค้างไว้จะ upload ไม่ได้ ให้ปิดก่อน

## 3. Compile / Flash

```bash
FQBN_USB=esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc
FQBN_COM=esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=default

# compile อย่างเดียว
tools/bin/arduino-cli compile --fqbn $FQBN_USB gateway
tools/bin/arduino-cli compile --fqbn $FQBN_COM node

# compile + upload (เลือก FQBN ตามช่องที่เสียบ)
tools/bin/arduino-cli compile --fqbn $FQBN_USB -u -p /dev/cu.usbmodem1101 gateway
tools/bin/arduino-cli compile --fqbn $FQBN_COM -u -p /dev/cu.usbserial-A5069RR4 node
```

- [ ] ขึ้น `Hard resetting via RTS pin...` = flash สำเร็จ

- linker error แปลกๆ (`undefined reference to Print::...`) → เติม `--clean`
- upload ไม่ติดทางช่อง USB → กด **BOOT ค้าง → กด RST → ปล่อย BOOT** แล้ว upload ใหม่ เสร็จแล้วกด RST

## 4. Gateway (บอร์ด B) ต้องเห็นใน Serial

```
BH1750 ok/NOT FOUND  SCD40 ok/NOT FOUND
Wi-Fi connecting....
Gateway MAC D8:85:AC:D4:EA:30  Wi-Fi channel 6  IP ...
MQTT connecting... ok
pub moztrap/gateway/env {...}            ← ทุก 5 วิ
pub moztrap/trap-01/status {...}         ← ทุกครั้งที่ node ส่งมา
```

- [ ] `MQTT connecting... ok`
- [ ] `pub moztrap/gateway/env` ทุก 5 วิ
- [ ] `pub moztrap/trap-01/status` (ถ้า node เปิดอยู่)
- [ ] จด **Wi-Fi channel** ไว้ (ถ้าเปลี่ยน node จะหาเอง แต่ใส่ใน `node/secrets.h` จะเร็วกว่า)

| อาการ                           | สาเหตุ / แก้                                                                           |
| ------------------------------------ | ----------------------------------------------------------------------------------------------- |
| `Wi-Fi connecting.....` ไม่จบ | hotspot ปิด / เป็น 5 GHz / ชื่อหรือรหัสใน `gateway/secrets.h` ผิด     |
| `MQTT ... failed rc=-2`            | เน็ต hotspot ไม่ออก / host ผิด                                                     |
| `failed rc=4` หรือ `rc=5`    | user/รหัส EMQX ผิด                                                                       |
| `NOT FOUND`                        | ยังไม่ต่อ sensor หรือสาย I2C (SDA=15, SCL=16) ผิด → ค่าเป็น `null` |

## 5. Node (บอร์ด A) ต้องเห็นใน Serial

```
DS18B20 found: 1
INMP441 I2S ok
ESP-NOW channel -> 6
seq 20  temp 28.5 C  sound -41.8 dBFS  ACK  (ok 20 / fail 0)
```

- [ ] `INMP441 I2S ok`
- [ ] ทุกบรรทัดลงท้าย **`ACK`**, `fail` ไม่เพิ่ม
- [ ] ปรบมือแล้ว `sound` ขึ้นจาก ~−40 เป็น ~−20 dBFS
- [ ] (ถ้าต่อแล้ว) `DS18B20 found: 1` และ `temp` เป็นตัวเลข ไม่ใช่ `nan`

| อาการ                                                   | สาเหตุ / แก้                                                                                 |
| ------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------- |
| `LOST` ทุกบรรทัด                                  | gateway ไม่มีไฟ/ไม่ออนไลน์ → ดูข้อ 4 หรือ dashboard                        |
| `no ACK ... attempt 1` บ้าง แต่จบด้วย `ACK` | retry ทำงานปกติ                                                                              |
| `ESP-NOW channel -> N` วนไปเรื่อยๆ              | หา gateway ไม่เจอ → เช็ก gateway ออนไลน์ +`GATEWAY_MAC` ใน `node/secrets.h` |
| `temp nan`                                                 | ยังไม่ต่อ DS18B20 / ไม่มี pull-up 4.7k (DAT=GPIO7)                                      |
| `sound -120`                                               | ไมค์ไม่มีสัญญาณ → เช็กสาย SCK=4, WS=5, SD=6, L/R=GND, VDD=3V3                  |
| `INMP441 I2S FAILED`                                       | เริ่ม I2S ไม่ได้ → เช็กโค้ด/ขา                                                  |

## 6. Dashboard

เปิด `dashboard/index.html` → ใส่รหัส → เชื่อมต่อ (กด **Cmd+Shift+R** ก่อนทุกครั้ง เพื่อล้างหน้าเก่า)

- [ ] เกตเวย์ = **ออนไลน์**
- [ ] "โหนด trap-01 ล่าสุด" ไม่เกิน ~5 วิที่แล้ว
- [ ] การ์ดเสียงขยับตามเสียงจริง
- [ ] "แพ็กเก็ตหาย (จาก seq)" ≈ 0 %
- [ ] log ด้านล่าง: `moztrap/trap-01/status` มี `seq` เพิ่มทีละ 1, `moztrap/gateway/env` ทุก 5 วิ

- ค่าเป็น `–` = sensor นั้นยังไม่ได้ต่อ (ได้ `null`)

## 7. ก่อนอัดวิดีโอ Checkpoint (ศุกร์ 20 พ.ย. 23:59, ≤ 2 นาที)

- [ ] **ห้ามรัน** `tools/sim_gateway.py` (ห้ามมี mock)
- [ ] hotspot เปิดค้าง (ค้างหน้า Personal Hotspot ไว้)
- [ ] บอร์ด A และ B ใช้ไฟแยกกัน วางห่างกัน
- [ ] Dashboard กด Cmd+Shift+R แล้วเชื่อมใหม่
- [ ] ลำดับภาพ: sensor จริง → Serial node (`ACK`) → Serial gateway (`pub`) → EMQX console → dashboard ขยับ (ปรบมือ / จับ DS18B20 / บังแสง BH1750)
- [ ] อัปโหลด MyCourseVille

## 8. ก่อน commit (ทุกครั้ง)

```bash
git status
git check-ignore -v gateway/secrets.h node/secrets.h .env    # ต้องขึ้นว่า ignored ทั้ง 3
git diff --cached --name-only | grep -E 'secrets\.h$|\.env$'  # ต้องไม่มีผลลัพธ์
```

- [ ] ไม่มี `secrets.h` / `.env` ในรายการที่จะ commit
- [ ] repo บน GitHub เป็น **private**
