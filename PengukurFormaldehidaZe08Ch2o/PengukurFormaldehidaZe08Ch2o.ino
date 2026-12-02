// PengukurFormaldehidaZe08Ch2o — Pengukur formaldehida ruangan baru dicat
// (ESP32 + sensor ZE08-CH2O + OLED SSD1306 + buzzer pasif)
// ---------------------------------------------------------------------------
// Cat, lem, dan furnitur baru menguapkan formaldehida (CH2O) ke udara kamar.
// Baunya yang menyengat bisa hilang sebelum kadarnya turun di bawah ambang,
// jadi hidung tidak bisa dipercaya — alat ini mengukur kadarnya dan
// menampilkannya sebagai angka di OLED, supaya kamu tahu kapan membuka
// jendela dan kapan kamar sudah aman ditiduri.
//
// Cara kerja: sensor ZE08-CH2O mengirim bingkai data 9 byte lewat UART
// tiap 1 detik (mode active upload, bawaan pabrik). ESP32 membaca bingkai
// itu di UART2, memeriksa checksum, mengambil konsentrasi dalam ppb,
// lalu mengubahnya ke mg/m3 memakai faktor konversi datasheet
// (1 ppm CH2O = 1,25 mg/m3). Lima bacaan terakhir dirata-rata supaya
// angka di OLED tidak lompat-lompat. Hasilnya tampil di OLED tiap detik.
//
// Status di OLED (ambang dari pedoman WHO untuk formaldehida di udara
// dalam ruang — 0,1 mg/m3 rata-rata 30 menit — sama dengan 80 ppb):
//   AMAN     di bawah 0,05 mg/m3 (40 ppb)  -> buzzer diam
//   WASPADA  0,05 sampai 0,1 mg/m3         -> buzzer diam, layar berkedip
//   BAHAYA   di atas 0,1 mg/m3 (80 ppb)    -> buzzer pasif berbunyi
// Selama 3 menit pertama (pemanasan sensor, sesuai datasheet) status
// menampilkan PEMANASAN dan buzzer tetap diam — bacaannya belum stabil.
//
// Bingkai data ZE08-CH2O (9 byte, 9600 baud 8N1, manual Winsen v1.7):
//   byte 0: 0xFF (awal bingkai)
//   byte 1: 0x17 (nama gas CH2O)
//   byte 2: 0x04 (satuan ppb)
//   byte 3: jumlah desimal (0)
//   byte 4-5: konsentrasi ppb (high, low)
//   byte 6-7: rentang penuh ppb (high, low; 5000 = 5 ppm)
//   byte 8: checksum = (~jumlah byte 1..7 + 1) & 0xFF
// Contoh bingkai 0,037 ppm: FF 17 04 00 00 25 13 88 25.
//
// Wiring (lihat schematic.png):
//   Modul ZE08-CH2O  Vin -> 5V, GND -> GND,
//                     TXD -> GPIO16 (RX2 ESP32), RXD -> GPIO17 (TX2 ESP32)
//   OLED SSD1306 128x64 I2C (0x3C)  SDA -> GPIO21, SCL -> GPIO22,
//                     VCC -> 3V3, GND -> GND
//   Buzzer pasif  (+) -> GPIO25, (-) -> GND
//   ESP32 dicatu USB 5V.
//   PERHATIAN: modul ZE08-CH2O bekerja pada 3,7-5,5 V dan UART-nya
//   berlevel 3,3 V — jangan catu modul dari pin 3V3 ESP32, dan jangan
//   hubungkan TXD modul ke pin TX ESP32 (keduanya pemancar): TXD modul
//   harus ke pin RX ESP32, RXD modul ke pin TX ESP32.
//
// Library yang dipakai:
//   Adafruit SSD1306 2.5.18 (lihat folder libraries/)
//   Adafruit GFX Library 2.0.0 (lihat folder libraries/)
//   Adafruit BusIO 1.17.4 (lihat folder libraries/)
// ---------------------------------------------------------------------------

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>

// ------------------------- Konfigurasi -------------------------------------
// Pin UART2 untuk sensor ZE08-CH2O (Serial2 ESP32).
constexpr uint8_t PIN_SENSOR_RX = 16;  // terima data dari TXD modul
constexpr uint8_t PIN_SENSOR_TX = 17;  // kirim perintah ke RXD modul

// Pin I2C OLED (pin default Wire ESP32).
constexpr uint8_t PIN_OLED_SDA = 21;
constexpr uint8_t PIN_OLED_SCL = 22;

// Buzzer pasif (butuh gelombang PWM dari ESP32, bukan tegangan tetap).
constexpr uint8_t PIN_BUZZER = 25;

// Kecepatan UART sensor (datasheet: 9600 baud, 8 data, 1 stop, tanpa paritas).
constexpr uint32_t BAUD_SENSOR = 9600;

// OLED SSD1306 128x64, alamat I2C 0x3C.
constexpr uint8_t OLED_ALAMAT  = 0x3C;
constexpr uint8_t OLED_LEBAR    = 128;
constexpr uint8_t OLED_TINGGI   = 64;
constexpr int8_t  OLED_RESET    = -1;  // reset berbagi dengan pin RST ESP32

// Bingkai data sensor.
constexpr uint8_t PANJANG_BINGKAI   = 9;    // 9 byte per bingkai
constexpr uint8_t BYTE_AWAL         = 0xFF; // byte 0: penanda awal bingkai
constexpr uint8_t KODE_GAS_CH2O     = 0x17; // byte 1: nama gas CH2O
constexpr uint8_t KODE_SATUAN_PPB   = 0x04; // byte 2: satuan ppb
constexpr uint8_t INDEKS_KONSENTRASI_HI = 4;  // byte 4: ppb (high)
constexpr uint8_t INDEKS_KONSENTRASI_LO = 5;  // byte 5: ppb (low)
constexpr uint8_t INDEKS_CHECKSUM      = 8;  // byte 8: checksum

// Konversi satuan (datasheet Winsen: 1 ppm CH2O = 1,25 mg/m3).
constexpr float PPB_PER_PPM        = 1000.0f;
constexpr float MG_PER_M3_PER_PPM  = 1.25f;

// Ambang status (pedoman WHO: 0,1 mg/m3 = 80 ppb; WASPADA mulai dari
// setengah ambang WHO, 0,05 mg/m3 = 40 ppb).
constexpr float AMBANG_WASPADA_MG_M3 = 0.05f;
constexpr float AMBANG_BAHAYA_MG_M3  = 0.10f;

// Pemanasan sensor (datasheet: maksimal 3 menit) — selama ini status
// menampilkan PEMANASAN dan buzzer diam, karena bacaan belum stabil.
constexpr uint32_t WAKTU_PEMANASAN_MS = 180000UL;  // 3 menit

// Perilaku baca dan tampil.
constexpr uint8_t  JUMLAH_RATA_RATA   = 5;     // 5 bacaan terakhir dirata-rata
constexpr uint32_t INTERVAL_TAMPIL_MS = 1000;  // tampil tiap 1 detik
constexpr uint32_t BATAS_TANPA_DATA_MS = 5000; // 5 detik tanpa bingkai = sensor hilang

// Buzzer pasif: nada alarm 2000 Hz, pola bunyi 300 ms + diam 700 ms.
constexpr uint16_t FREKUENSI_ALARM_HZ = 2000;
constexpr uint8_t  RESOLUSI_PWM_BIT   = 8;
constexpr uint32_t DURASI_BUNYI_MS    = 300;
constexpr uint32_t DURASI_DIAM_MS     = 700;

// ------------------------- Status ------------------------------------------
enum class StatusUdara : uint8_t {
  PEMANASAN,  // sensor masih pemanasan (3 menit pertama)
  AMAN,       // di bawah 0,05 mg/m3
  WASPADA,    // 0,05 sampai 0,1 mg/m3
  BAHAYA,     // di atas 0,1 mg/m3
  TANPA_DATA  // tidak ada bingkai valid selama 5 detik
};

// ------------------------- State -------------------------------------------
Adafruit_SSD1306 oled(OLED_LEBAR, OLED_TINGGI, &Wire, OLED_RESET);

uint8_t bingkai[PANJANG_BINGKAI];   // buffer satu bingkai sensor
uint8_t posisiBingkai = 0;          // posisi tulis berikutnya di buffer
bool sinkronBingkai = false;        // true bila byte 0xFF sudah ditemukan

uint16_t riwayatPpb[JUMLAH_RATA_RATA] = {0};  // ring buffer bacaan ppb
uint8_t indeksRiwayat = 0;          // posisi tulis ring buffer
uint8_t jumlahRiwayat = 0;          // bacaan yang sudah terkumpul
uint32_t waktuBingkaiTerakhirMs = 0;  // millis() saat bingkai valid terakhir
uint32_t waktuMulaiMs = 0;          // millis() saat alat dinyalakan
uint32_t waktuTampilTerakhirMs = 0; // millis() saat OLED terakhir diperbarui
bool buzzerBunyi = false;           // true bila nada alarm sedang dibunyikan
uint32_t waktuBuzzerBerubahMs = 0;  // millis() saat pola buzzer terakhir berubah

// ------------------------- Sensor ------------------------------------------
// Hitung checksum bingkai: (~jumlah byte 1..7 + 1) & 0xFF (manual v1.7).
uint8_t hitungChecksum(const uint8_t *data) {
  uint16_t jumlah = 0;
  for (uint8_t i = 1; i < PANJANG_BINGKAI - 1; i++) {
    jumlah += data[i];
  }
  return static_cast<uint8_t>((~jumlah + 1) & 0xFF);
}

// Cek bingkai lengkap: byte awal, kode gas, satuan, dan checksum benar.
bool bingkaiValid(const uint8_t *data) {
  if (data[0] != BYTE_AWAL) return false;
  if (data[1] != KODE_GAS_CH2O) return false;
  if (data[2] != KODE_SATUAN_PPB) return false;
  return data[INDEKS_CHECKSUM] == hitungChecksum(data);
}

// Ambil konsentrasi ppb dari byte 4-5 bingkai.
uint16_t bacaPpb(const uint8_t *data) {
  return static_cast<uint16_t>(
      (data[INDEKS_KONSENTRASI_HI] << 8) | data[INDEKS_KONSENTRASI_LO]);
}

// Konversi ppb ke mg/m3: ppm = ppb / 1000, lalu x 1,25 mg/m3 per ppm.
float ppbKeMgPerM3(uint16_t ppb) {
  return (ppb / PPB_PER_PPM) * MG_PER_M3_PER_PPM;
}

// Baca semua byte yang tersedia di UART2 dan kumpulkan menjadi bingkai.
// Mengembalikan true bila satu bingkai valid baru saja diterima.
bool bacaSensor() {
  bool bingkaiBaru = false;
  while (Serial2.available() > 0) {
    const uint8_t b = static_cast<uint8_t>(Serial2.read());
    if (!sinkronBingkai) {
      // Cari byte awal 0xFF; byte lain sebelum itu dibuang.
      if (b == BYTE_AWAL) {
        sinkronBingkai = true;
        bingkai[0] = b;
        posisiBingkai = 1;
      }
      continue;
    }
    bingkai[posisiBingkai++] = b;
    if (posisiBingkai >= PANJANG_BINGKAI) {
      sinkronBingkai = false;
      posisiBingkai = 0;
      if (bingkaiValid(bingkai)) {
        const uint16_t ppb = bacaPpb(bingkai);
        riwayatPpb[indeksRiwayat] = ppb;
        indeksRiwayat = (indeksRiwayat + 1) % JUMLAH_RATA_RATA;
        if (jumlahRiwayat < JUMLAH_RATA_RATA) jumlahRiwayat++;
        waktuBingkaiTerakhirMs = millis();
        bingkaiBaru = true;
      }
      // Bingkai tidak valid dibuang begitu saja; sinkronisasi dicari
      // ulang dari byte 0xFF berikutnya.
    }
  }
  return bingkaiBaru;
}

// Rata-rata ppb dari bacaan yang terkumpul (0 bila belum ada bacaan).
float rataRataPpb() {
  if (jumlahRiwayat == 0) return 0.0f;
  uint32_t jumlah = 0;
  for (uint8_t i = 0; i < jumlahRiwayat; i++) {
    jumlah += riwayatPpb[i];
  }
  return static_cast<float>(jumlah) / jumlahRiwayat;
}

// ------------------------- Status & alarm ----------------------------------
// Tentukan status dari kadar rata-rata dan umur alat (pemanasan / tanpa data).
StatusUdara tentukanStatus(float mgPerM3, uint32_t sekarangMs) {
  if (sekarangMs - waktuMulaiMs < WAKTU_PEMANASAN_MS) {
    return StatusUdara::PEMANASAN;
  }
  if (sekarangMs - waktuBingkaiTerakhirMs > BATAS_TANPA_DATA_MS) {
    return StatusUdara::TANPA_DATA;
  }
  if (mgPerM3 > AMBANG_BAHAYA_MG_M3) return StatusUdara::BAHAYA;
  if (mgPerM3 >= AMBANG_WASPADA_MG_M3) return StatusUdara::WASPADA;
  return StatusUdara::AMAN;
}

// Atur buzzer pasif: hanya BAHAYA yang berbunyi, pola 300 ms bunyi +
// 700 ms diam. Status lain mematikan nada.
void aturBuzzer(StatusUdara status, uint32_t sekarangMs) {
  if (status != StatusUdara::BAHAYA) {
    if (buzzerBunyi) {
      ledcWriteTone(PIN_BUZZER, 0);
      buzzerBunyi = false;
    }
    return;
  }
  const uint32_t durasiFaseMs = buzzerBunyi ? DURASI_BUNYI_MS : DURASI_DIAM_MS;
  if (sekarangMs - waktuBuzzerBerubahMs >= durasiFaseMs) {
    buzzerBunyi = !buzzerBunyi;
    waktuBuzzerBerubahMs = sekarangMs;
    ledcWriteTone(PIN_BUZZER, buzzerBunyi ? FREKUENSI_ALARM_HZ : 0);
  }
}

// ------------------------- Tampilan OLED -----------------------------------
// Tampilkan kadar + status di OLED 128x64.
void tampilkanOled(float mgPerM3, float ppb, StatusUdara status) {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);

  // Baris judul.
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.print(F("FORMALDEHIDA CH2O"));

  // Angka besar: kadar mg/m3 (3 angka di belakang koma).
  oled.setTextSize(2);
  oled.setCursor(0, 16);
  oled.print(mgPerM3, 3);
  oled.setTextSize(1);
  oled.print(F(" mg/m3"));

  // Baris ppb (satuan asli sensor).
  oled.setCursor(0, 38);
  oled.print(ppb, 0);
  oled.print(F(" ppb  (ambang 0,10)"));

  // Baris status di bawah.
  oled.setTextSize(2);
  oled.setCursor(0, 48);
  switch (status) {
    case StatusUdara::PEMANASAN: oled.print(F("PEMANASAN")); break;
    case StatusUdara::AMAN:      oled.print(F("AMAN")); break;
    case StatusUdara::WASPADA:   oled.print(F("WASPADA")); break;
    case StatusUdara::BAHAYA:    oled.print(F("BAHAYA!")); break;
    case StatusUdara::TANPA_DATA: oled.print(F("NO SENSOR")); break;
  }
  oled.display();
}

// ------------------------- setup / loop ------------------------------------
void setup() {
  Serial.begin(115200);
  Serial2.begin(BAUD_SENSOR, SERIAL_8N1, PIN_SENSOR_RX, PIN_SENSOR_TX);

  // Buzzer pasif: pasang kanal PWM ke pin (core ESP32 4.x: ledcAttach).
  ledcAttach(PIN_BUZZER, FREKUENSI_ALARM_HZ, RESOLUSI_PWM_BIT);
  ledcWriteTone(PIN_BUZZER, 0);

  // OLED I2C di pin default (SDA 21, SCL 22).
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ALAMAT)) {
    Serial.println(F("OLED tidak ditemukan di 0x3C, cek wiring I2C!"));
    while (true) {
      delay(1000);
    }
  }
  oled.clearDisplay();
  oled.display();

  waktuMulaiMs = millis();
  waktuBingkaiTerakhirMs = millis();
  waktuTampilTerakhirMs = millis();
  waktuBuzzerBerubahMs = millis();

  Serial.println(F("Pengukur formaldehida ZE08-CH2O siap."));
  Serial.println(F("Pemanasan sensor 3 menit, baca stabil setelah itu."));
}

void loop() {
  const uint32_t sekarangMs = millis();

  bacaSensor();
  const float ppbRataRata = rataRataPpb();
  const float mgPerM3 = ppbKeMgPerM3(static_cast<uint16_t>(ppbRataRata + 0.5f));
  const StatusUdara status = tentukanStatus(mgPerM3, sekarangMs);

  aturBuzzer(status, sekarangMs);

  if (sekarangMs - waktuTampilTerakhirMs >= INTERVAL_TAMPIL_MS) {
    waktuTampilTerakhirMs = sekarangMs;
    tampilkanOled(mgPerM3, ppbRataRata, status);
    Serial.print(F("CH2O: "));
    Serial.print(ppbRataRata, 0);
    Serial.print(F(" ppb = "));
    Serial.print(mgPerM3, 3);
    Serial.println(F(" mg/m3"));
  }
}
