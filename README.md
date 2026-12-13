# Smart Pet Feeder

Project terdiri dari:
- `firmware/smart_pet_feeder.ino` — firmware NodeMCU ESP8266
- `backend/server.js` — Express API + SQLite + Telegram
- `backend/public/` — Web Dashboard
- `data/` — database dibuat otomatis saat server dijalankan

## A. Perangkat keras

Ikuti pin yang sudah dirakit:
| Komponen | Pin NodeMCU |
|---|---|
| RTC DS3231 SDA / SCL | D2 / D1 |
| RTC VCC / GND | 3V3 / GND |
| FC-51 OUT / VCC / GND | D7 / 3V3 / GND |
| Servo signal / VCC / GND | D5 / VU 5V USB / GND |
| HC-SR04 TRIG / ECHO | D0 / D6 |
| HC-SR04 VCC / GND | 3V3* / GND |

`*` Gunakan 3V3 tanpa level shifter hanya jika modul HC-SR04 yang dimiliki memang terbukti kompatibel dengan logika 3.3V pada ECHO. Banyak HC-SR04 standar mengeluarkan ECHO 5V dan dapat merusak ESP8266. Jika belum terverifikasi, jangan sambungkan ECHO langsung.

Servo sebaiknya memakai suplai 5V yang stabil dan GND bersama NodeMCU. Jangan biarkan servo menahan mekanisme yang macet; sesuaikan sudut buka/tutup agar tidak menyentuh batas mekanis.

## B. Menjalankan backend (Windows)

1. Install Node.js versi 18 atau lebih baru.
2. Ekstrak folder project.
3. Buka terminal di folder `Smart-Pet-Feeder`.
4. Jalankan:
   ```bash
   npm install
   ```
5. Salin `.env.example` menjadi `.env`.
6. Edit `.env`:
   - `DEVICE_API_KEY`: ganti dengan kunci rahasia sendiri.
   - `TELEGRAM_BOT_TOKEN` dan `TELEGRAM_CHAT_ID`: isi untuk mengaktifkan Telegram.
7. Jalankan:
   ```bash
   npm start
   ```
8. Buka `http://localhost:3000`.

## C. Menemukan IP komputer untuk ESP8266

Jalankan `ipconfig` di Command Prompt. Cari IPv4 Address pada adapter Wi-Fi yang sama dengan jaringan NodeMCU, misalnya `192.168.1.10`.

Pada firmware ubah:
- `WIFI_SSID`
- `WIFI_PASSWORD`
- `SERVER_BASE`, contoh `http://192.168.1.10:3000`
- `DEVICE_API_KEY` harus sama dengan `.env`.

Komputer dan NodeMCU harus berada di jaringan Wi-Fi yang sama. Izinkan Node.js pada Windows Firewall untuk jaringan Private. Jangan gunakan `localhost` pada SERVER_BASE karena itu menunjuk ke ESP8266 sendiri.

## D. Upload firmware

Arduino IDE:
- Board: NodeMCU 1.0 (ESP-12E Module)
- Install ESP8266 board package.
- Install library RTClib by Adafruit.
- Install ArduinoJson versi 6.x.
- Gunakan Servo library yang kompatibel dengan ESP8266.
- Buka `firmware/smart_pet_feeder.ino`, isi kredensial Wi-Fi dan URL backend, lalu upload.
- Serial Monitor: 115200 baud.

## E. Telegram Bot

1. Buka Telegram dan chat `@BotFather`.
2. Jalankan `/newbot`, ikuti instruksi, salin token bot.
3. Buka chat bot yang baru dibuat dan tekan Start.
4. Untuk memperoleh chat ID, buka:
   `https://api.telegram.org/bot<TOKEN>/getUpdates`
   Ganti `<TOKEN>` dengan token bot. Cari nilai `message.chat.id`.
5. Isi token dan chat ID di `.env`, lalu restart backend.

Jangan membagikan token bot atau API key ke orang lain.

## F. Uji sistem dengan aman

1. Jalankan backend dan buka dashboard.
2. Pastikan perangkat muncul online setelah firmware terhubung.
3. Uji sensor dengan objek di depan FC-51 dan HC-SR04.
4. Pastikan pembacaan jarak masuk akal. Ambang awal 15 cm berarti sensor menganggap pakan tersedia jika permukaan pakan lebih dekat dari 15 cm; sesuaikan berdasarkan posisi sensor dan wadah.
5. Untuk uji servo, lepaskan dulu horn dari mekanisme atau pastikan pintu bergerak bebas. Atur sudut tertutup/terbuka dari dashboard.
6. Uji manual feed. Perangkat hanya menerima perintah jika sensor ultrasonik memberi jarak valid dan jaraknya di bawah ambang.
7. Uji jadwal dengan waktu yang dekat dan amati Serial Monitor.

## G. Batasan versi ini

- Dashboard ditujukan untuk demonstrasi pada jaringan lokal; belum memiliki login pengguna atau HTTPS.
- Bot Telegram mengirim notifikasi jika token dan chat ID diisi.
- RTC adalah sumber waktu jadwal. Pastikan waktu DS3231 sudah benar (WITA).
- Sistem menggunakan FC-51 aktif LOW.
- Pengukuran HC-SR04 adalah jarak permukaan pakan, bukan berat pakan.
- Firmware menyimpan tanggal eksekusi jadwal di EEPROM agar tidak mengulang slot yang sama setelah restart.
- Untuk demonstrasi, jadwal dua kali sehari dan sesi menunggu hewan maksimal 30 menit (dapat diubah dari dashboard).
- Lakukan pengawasan saat pengujian mekanik; jangan biarkan servo berdengung/tertahan atau menjadi panas.
