# Pengukur Formaldehida Ruangan Baru Dicat — ESP32 + Sensor ZE08-CH2O + OLED SSD1306

Baru cat kamar, kepalamu pusing tapi baunya sudah hilang? Formaldehida
dari cat, lem, dan furnitur baru terus menguap ke udara kamar — dan baunya
yang menyengat bisa hilang sebelum kadarnya turun di bawah ambang aman.
Alat kecil ini mengukur kadar formaldehida (CH2O) di udara kamar dan
menampilkannya sebagai angka di OLED, plus buzzer begitu angka melewati
ambang WHO, supaya kamu tahu kapan membuka jendela dan kapan kamar sudah
aman ditiduri.

> 🎥 **Video demo (YouTube Shorts):** https://www.youtube.com/shorts/WhIy2z5FamE

## Angka yang dipakai alat ini

Sensor ZE08-CH2O (Winsen, manual v1.7) mengukur formaldehida pada rentang
0–5 ppm dengan resolusi 0,01 ppm (10 ppb), lewat UART 9600 baud — tiap
1 detik ia mengirim bingkai data 9 byte berisi konsentrasi dalam ppb.
Datasheet memberi faktor konversi **1 ppm CH2O = 1,25 mg/m3**, jadi alat
ini menampilkan kadar dalam mg/m3: `mg/m3 = ppb / 1000 × 1,25`.

Pedoman WHO untuk formaldehida di udara dalam ruang adalah **0,1 mg/m3**
(rata-rata 30 menit), sama dengan 0,08 ppm atau 80 ppb. Karena itu alat
ini memakai tiga status:

- **AMAN** di bawah 0,05 mg/m3 (40 ppb, setengah ambang WHO) — buzzer diam.
- **WASPADA** 0,05 sampai 0,1 mg/m3 — buzzer diam, waktunya membuka jendela.
- **BAHAYA** di atas 0,1 mg/m3 (80 ppb) — buzzer pasif berbunyi nada 2 kHz
  pola 300 ms bunyi + 700 ms diam, sampai angka turun di bawah ambang.

Selama 3 menit pertama (pemanasan sensor, sesuai datasheet) OLED
menampilkan PEMANASAN dan buzzer tetap diam — bacaannya belum stabil.
Lima bacaan terakhir dirata-rata supaya angka di OLED tidak
lompat-lompat, dan kalau tidak ada bingkai valid selama 5 detik, OLED
menampilkan NO SENSOR (cek wiring UART).

## Cara kerja

ZE08-CH2O bekerja dalam mode active upload (bawaan pabrik): tiap 1 detik
ia mengirim bingkai 9 byte lewat UART — byte awal 0xFF, kode gas 0x17,
satuan ppb 0x04, konsentrasi ppb di byte 4–5, rentang penuh di byte 6–7,
dan checksum di byte 8 (`(~jumlah byte 1..7 + 1) & 0xFF`). ESP32 membaca
bingkai itu di UART2 (GPIO16 terima, GPIO17 kirim), memeriksa checksum
dan kode gasnya, mengambil konsentrasi ppb, mengubahnya ke mg/m3, lalu
menampilkan angka + status di OLED SSD1306 128x64 tiap detik. Semua
perhitungan dan ambang ada di bagian atas sketch, tanpa magic number.

## Wiring

| Komponen | Pin modul | ESP32 / lain |
|---|---|---|
| Modul ZE08-CH2O | Vin | 5V |
| Modul ZE08-CH2O | GND | GND |
| Modul ZE08-CH2O | TXD | GPIO16 (RX2 ESP32) |
| Modul ZE08-CH2O | RXD | GPIO17 (TX2 ESP32) |
| OLED SSD1306 128x64 I2C (0x3C) | SDA | GPIO21 |
| OLED SSD1306 128x64 I2C (0x3C) | SCL | GPIO22 |
| OLED SSD1306 128x64 I2C (0x3C) | VCC | 3V3 |
| OLED SSD1306 128x64 I2C (0x3C) | GND | GND |
| Buzzer pasif | + | GPIO25 |
| Buzzer pasif | − | GND |
| ESP32 | USB | Adaptor USB 5V |

**Perhatian:** TXD modul harus ke pin RX ESP32 dan RXD modul ke pin TX
ESP32 — jangan dibalik, keduanya pemancar. Modul bekerja pada 3,7–5,5 V
dan UART-nya berlevel 3,3 V; jangan catu modul dari pin 3V3 ESP32.

Skema lengkap: [`schematic.png`](schematic.png)

## Konfigurasi

Semua pengaturan ada di bagian atas sketch
[`PengukurFormaldehidaZe08Ch2o/PengukurFormaldehidaZe08Ch2o.ino`](PengukurFormaldehidaZe08Ch2o/PengukurFormaldehidaZe08Ch2o.ino):

- `PIN_SENSOR_RX = 16`, `PIN_SENSOR_TX = 17` — UART2 ESP32 ke modul
- `BAUD_SENSOR = 9600` — kecepatan UART sensor (8N1, sesuai datasheet)
- `PPB_PER_PPM = 1000,0`, `MG_PER_M3_PER_PPM = 1,25` — konversi satuan
- `AMBANG_WASPADA_MG_M3 = 0,05`, `AMBANG_BAHAYA_MG_M3 = 0,10` — ambang
  status (ambang bahaya = pedoman WHO 0,1 mg/m3)
- `WAKTU_PEMANASAN_MS = 180000` — pemanasan sensor 3 menit
- `JUMLAH_RATA_RATA = 5`, `INTERVAL_TAMPIL_MS = 1000` — rata-rata dan
  interval tampil di OLED
- `FREKUENSI_ALARM_HZ = 2000`, `DURASI_BUNYI_MS = 300`,
  `DURASI_DIAM_MS = 700` — pola bunyi buzzer pasif saat BAHAYA

## Verifikasi compile

Sketch terverifikasi compile dengan Arduino CLI 1.6.0, ESP32 core 4.0.0:

- Sketch memakai **337.967 byte (25%)** dari program storage
- Variabel global memakai **25.004 byte (7%)** dari dynamic memory
- Library: Adafruit SSD1306 2.5.18, Adafruit GFX Library 2.0.0,
  Adafruit BusIO 1.17.4 (lihat folder `libraries/`)

## Library yang dipakai

- Adafruit SSD1306 2.5.18 — lihat `libraries/Adafruit_SSD1306.zip`
- Adafruit GFX Library 2.0.0 — lihat `libraries/Adafruit_GFX_Library.zip`
- Adafruit BusIO 1.17.4 — lihat `libraries/Adafruit_BusIO.zip`
