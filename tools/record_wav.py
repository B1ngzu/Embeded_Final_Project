"""Record what board node's mic hears into a WAV file (same audio the model gets).

Board must run tests/mic_record/mic_record.ino. Close the Arduino Serial Monitor first.

Run:  python tools/record_wav.py COM5 quiet.wav        (Windows)
      python tools/record_wav.py /dev/cu.usbserial-XXXX quiet.wav   (Mac)

The board records 5 s, then sends it as base64 text (~20 s). Output is a 16 kHz mono 16-bit WAV,
ready to upload to Edge Impulse (Data acquisition -> Upload data).
"""
import base64, math, struct, sys, time, wave
import serial

RATE = 16000

port, out = sys.argv[1], sys.argv[2]
s = serial.Serial()
s.port, s.baudrate, s.timeout = port, 115200, 1
s.dtr = s.rts = False          # do not hold the board in reset while the port is open
s.open()
time.sleep(0.3)
s.reset_input_buffer()

s.write(b"r")
deadline = time.time() + 15     # 5 s of recording + margin
while True:
    line = s.readline().strip()
    if line.startswith(b"REC "):
        n = int(line.split()[1])
        break
    if time.time() > deadline:
        sys.exit("no reply - is tests/mic_record on the board, and is the Serial Monitor closed?")

chunks, deadline = [], time.time() + 60
while True:
    line = s.readline().strip()
    if line == b"END":
        break
    if line:
        chunks.append(base64.b64decode(line))
    if time.time() > deadline:
        sys.exit("transfer timed out")
s.close()

data = b"".join(chunks)
if len(data) != n * 2:
    sys.exit(f"got {len(data)} bytes, expected {n * 2}")

with wave.open(out, "wb") as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(data)

samples = struct.unpack(f"<{n}h", data)
rms = math.sqrt(sum(x * x for x in samples) / n)
peak = max(abs(x) for x in samples)
dbfs = 20 * math.log10(rms / 32768) if rms >= 1 else -96.0
print(f"saved {out}: {n / RATE:.1f} s   level {dbfs:.1f} dBFS   peak {peak}")
