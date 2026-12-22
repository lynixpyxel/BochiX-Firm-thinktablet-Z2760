# AI Agent Runbook: Setup Home Assistant & Koneksi Perangkat ke BochiX

Dokumen ini dirancang khusus agar **AI agent** (atau pengguna dibantu AI agent) dapat menghubungkan panel tablet **BochiX Smart Home OS** ke **Home Assistant** serta mengintegrasikan seluruh perangkat rumah tangga secara cepat, akurat, dan **tanpa perlu kompilasi atau flash ulang firmware**.

---

## 1. Arsitektur Koneksi

```text
[Tablet ThinkPad Tablet 2: BochiX OS]
   |-- Embedded Web Configurator (:8080)  <-- HP / PC / AI Agent (HTTP REST)
   |-- Open-Meteo HTTPS API               --> Cuaca live (default: Haurpanggung, Garut)
   |-- SNTP UDP (:123)                    --> Sinkronisasi jam WIB (UTC+7)
   '-- Home Assistant REST API (:8123)    --> [Server Home Assistant]
                                                |-- Lampu Bardi (Tuya / LocalTuya) -> light.*
                                                |-- Volume PC Windows (HASS.Agent) -> media_player.* / number.*
                                                |-- Relay IoT Rakitan (ESPHome / MQTT / Tasmota) -> switch.* / light.* / fan.*
                                                '-- Sensor PZEM-004T (ESPHome / MQTT / Tasmota)  -> sensor.*
```

Prinsip penting:
- **BochiX tidak berkomunikasi langsung** ke cloud Tuya, Windows PC, atau ESP32/ESP8266. Semua perangkat disatukan dulu di **Home Assistant**, lalu BochiX mengontrol dan memantau semuanya lewat Home Assistant REST API (`/api/states` & `/api/services/...`).
- Setiap kali `config.json` diperbarui lewat Web Configurator (`POST /api/config`), BochiX **otomatis memuat ulang tampilan secara live** (hot-reload) tanpa restart aplikasi dan tanpa flash USB ulang.

---

## 2. Interface Kontrol BochiX untuk AI Agent

### A. HTTP API Web Configurator (Port `8080`, Direkomendasikan)
Alamat IP tablet dapat dilihat di tablet pada:
- Kartu setup di tab **Beranda** (jika belum ada perangkat), atau
- Tab **Sistem** -> bagian **Web Config & Home Assistant**, atau
- Tab **Wi-Fi** -> **Alamat IP**.

Endpoint yang tersedia di `http://<ip-tablet>:8080`:

| Method | Endpoint | Fungsi |
| :--- | :--- | :--- |
| `GET` | `/` | Halaman Web Configurator responsif (untuk browser HP/PC) |
| `GET` | `/api/config` | Membaca isi mentah `/etc/bochix/config.json` |
| `POST` | `/api/config` | Memvalidasi JSON, menyimpan atomik ke `/etc/bochix/config.json`, lalu memicu hot-reload UI & HA polling |
| `POST` | `/api/ha-entities` | Body `{"ha_url":"...","ha_token":"..."}` -> mem-proxy `GET <ha_url>/api/states` dan mengembalikan `{"ok":true,"entities":["light.xxx", ...]}` |

Contoh uji cepat dari terminal (curl / Python):
```bash
# 1. Cek konfigurasi saat ini
curl -s http://<ip-tablet>:8080/api/config

# 2. Ambil daftar semua entity_id dari Home Assistant lewat tablet
curl -s -X POST http://<ip-tablet>:8080/api/ha-entities \
  -H "Content-Type: application/json" \
  -d '{"ha_url":"http://192.168.18.10:8123","ha_token":"LONG_LIVED_TOKEN"}'

# 3. Push konfigurasi baru (langsung hot-reload di layar tablet!)
curl -s -X POST http://<ip-tablet>:8080/api/config \
  -H "Content-Type: application/json" \
  --data-binary @config.json
```

### B. Akses SSH Debug (Opsional)
- **Host:** `root@<ip-tablet>`
- **Password default:** `tpt2`
- **File konfigurasi:** `/etc/bochix/config.json`
- **File preferensi tema/kecerahan:** `/etc/bochix/prefs.json`
- **File profil Wi-Fi tersimpan:** `/etc/wpa_supplicant.conf`
- **Log aplikasi BochiX:** `/var/log/tpt2-lvgl-demo.log`
- **Restart manual service (jika dibutuhkan):** `/etc/init.d/S99lvgl-demo restart`

---

## 3. Spesifikasi Lengkap `/etc/bochix/config.json`

### Batas Kapasitas (Hard Limits di `bochix_cfg.h`)
- `devices`: maksimal **16** item (`BX_MAX_DEVICES`)
- `scenes`: maksimal **4** item (`BX_MAX_SCENES`)
- `automations`: maksimal **8** item (`BX_MAX_AUTOS`)
- `sensors`: maksimal **4** item (`BX_MAX_SENSORS`)
- `poll_interval_sec`: `1` sampai `60` detik (default `3`)
- `idle_oled_min`: `0` (nonaktif) atau `>= 1` menit (default `10`)

### Daftar Nilai `type` yang Didukung pada `devices[]`
| `type` | Ikon di Kartu | Perilaku Saat Diketuk |
| :--- | :--- | :--- |
| `light` | Lampu (`EYE_OPEN`) | `POST /api/services/light/toggle` (juga tampilkan `%` kecerahan jika atribut `brightness` tersedia) |
| `switch` | Daya (`POWER`) | `POST /api/services/switch/toggle` |
| `fan` | Kipas (`REFRESH`) | `POST /api/services/fan/toggle` |
| `lock` | Kunci (`OK`) | `POST /api/services/lock/lock` atau `lock/unlock` (badge `KUNCI` / `BUKA`) |
| `input_boolean` | Saklar (`CHARGE`) | `POST /api/services/input_boolean/toggle` |

> **Catatan Domain Otomatis:** `ha_client.c` mengekstrak domain langsung dari prefix sebelum titik pada `entity_id` (misal `switch.relay_pompa` -> domain `switch`). Pastikan `entity_id` valid sesuai Home Assistant.

### Daftar 12 Key `shape` yang Valid (`shape_off`, `shape_on`, `shape`)
Gunakan string lowercase berikut (dari `bochix_cfg.c`):
`circle`, `square`, `slanted`, `arch`, `oval`, `pill`, `triangle`, `diamond`, `clover4`, `cookie9`, `soft_burst`, `sunny12`

### Mapping Service Home Assistant yang Dipanggil BochiX (`ha_client.c`)
| Komponen UI BochiX | Field di `config.json` | Panggilan REST API ke Home Assistant |
| :--- | :--- | :--- |
| Kartu perangkat (tap) | `devices[i].entity_id` | `POST /api/services/<domain>/toggle` (atau `lock`/`unlock` untuk `lock`) |
| Slider Lampu Bardi (lepas jari) | `light_slider.entity_id` | Jika `0%`: `light/turn_off`; jika `1..100%`: `light/turn_on` dengan `{"entity_id":"...","brightness_pct":N}` |
| Slider Volume PC (lepas jari) | `volume_slider.entity_id` | Jika `media_player.*`: `media_player/volume_set` (`volume_level: 0.00..1.00`); jika `number.*`/`input_number.*`: `<domain>/set_value` (`value: 0..100`) |
| Tombol Adegan Cepat | `scenes[i].entity_id` | `POST /api/services/<domain>/turn_on` (mendukung `scene.*` maupun `script.*`) |
| Switch Otomasi | `automations[i].entity_id` | `POST /api/services/automation/toggle` |
| Tombol `Jalankan` Otomasi | `automations[i].entity_id` | `automation/trigger` (atau `script/turn_on` jika domain `script`) |
| Tombol `Matikan Semua` | Semua `devices[]` aktif | Memanggil `<domain>/turn_off` untuk tiap perangkat (kecuali `lock` yang tidak ikut dimatikan) |
| Kurva Watt & Tab Energi | `power_sensor.*` | Membaca `state` numerik dari `power_entity` (rolling 24 sampel), `voltage_entity`, `current_entity`, `energy_entity` |

---

## 4. Playbook Langkah demi Langkah untuk AI Agent

Ikuti urutan ini saat membantu pengguna melakukan setup pertama kali:

### Langkah 1: Pastikan Jaringan & IP Tablet
1. Minta pengguna menyambungkan tablet BochiX ke Wi-Fi rumah (tab **Wi-Fi**) atau LAN.
2. Catat IP tablet (misal `192.168.18.19`) dan IP server Home Assistant (misal `192.168.18.10:8123`).
3. Verifikasi port `8080` tablet hidup:
   ```bash
   curl -s http://<ip-tablet>:8080/api/config
   ```

### Langkah 2: Buat Long-Lived Access Token di Home Assistant
Pandu pengguna di web Home Assistant (`http://<ip-ha>:8123`):
1. Klik **nama profil** di pojok kiri bawah.
2. Buka tab **Security** -> gulir ke bawah ke bagian **Long-Lived Access Tokens**.
3. Klik **Create Token**, beri nama `BochiX Tablet`, lalu salin token (hanya ditampilkan sekali).
4. Uji koneksi HA langsung dari tablet lewat proxy BochiX:
   ```bash
   curl -s -X POST http://<ip-tablet>:8080/api/ha-entities \
     -H "Content-Type: application/json" \
     -d '{"ha_url":"http://<ip-ha>:8123","ha_token":"<TOKEN>"}'
   ```
   Jika berhasil, respon berisi `"ok":true` dan array `"entities":[...]`. Simpan daftar entity ini untuk memetakan perangkat di langkah berikut!

### Langkah 3: Integrasi Lampu Bardi (Ekosistem Tuya)
Ada 2 opsi di Home Assistant (tanyakan preferensi pengguna):
- **Opsi 3A - Tuya Resmi (Paling Cepat, Butuh Internet):**
  1. Pastikan lampu sudah paired di aplikasi **Bardi Smart Home** atau **Smart Life / Tuya Smart**.
  2. Di Home Assistant: **Settings -> Devices & Services -> Add Integration -> Tuya** -> login dengan QR/akun Tuya/Smart Life.
  3. Temukan entity lampu (misal `light.lampu_bardi_kamar`).
- **Opsi 3B - LocalTuya / Tuya Local (100% LAN Lokal, Respons Instan):**
  1. Instal HACS -> **Tuya Local** (atau **LocalTuya**).
  2. Dapatkan `Device ID` + `Local Key` dari Tuya IoT Platform / `tinytuya wizard`, lalu tambahkan lampu sebagai device `light` lokal.
- **Mapping ke BochiX (`config.json`):**
  - Masukkan `entity_id` lampu Bardi ke **`light_slider.entity_id`** agar slider kecerahan di Beranda langsung mengatur `brightness_pct` (0% mematikan, 1-100% menyalakan & meredupkan).
  - Opsional: masukkan juga ke array `devices[]` (`type: "light"`) jika ingin tombol kartu ON/OFF cepat di grid perangkat.

### Langkah 4: Integrasi Volume PC Windows (via HASS.Agent)
Untuk mengatur volume speaker PC Windows dari slider **Volume PC** di BochiX:
1. Instal **HASS.Agent** di PC Windows (rilis resmi terbaru dari GitHub `hass-agent/HASS.Agent`) + pasang integrasi pendamping **HASS.Agent** di Home Assistant (via HACS) dan aktifkan **MQTT Broker (Mosquitto)** di Home Assistant.
2. Di aplikasi **HASS.Agent** pada Windows:
   - Hubungkan **Home Assistant API** (URL + Token) dan **MQTT** (IP Broker HA).
   - Aktifkan fitur **Media Player** (ini akan otomatis membuat entitas `media_player.<nama_pc>` di Home Assistant yang mendukung `volume_level` dan service `media_player.volume_set`).
   - *Alternatif tanpa Media Player:* Buat **Command** tipe `SetVolume` (atau `number` entity 0-100). BochiX mendukung keduanya secara otomatis: `media_player.*` memakai `media_player.volume_set` (`0.00..1.00`), sedangkan `number.*` / `input_number.*` memakai `set_value` (`0..100`).
3. Pastikan **Windows Firewall** mengizinkan koneksi lokal dari server Home Assistant ke port HASS.Agent (`5115` jika memakai Local API).
4. **Mapping ke BochiX (`config.json`):**
   - Isi **`volume_slider.entity_id`** dengan `media_player.<nama_pc>` (misal `media_player.pc_idham`).

### Langkah 5: Integrasi Relay IoT Rakitan Sendiri (ESP32 / ESP8266)
Tanyakan ke pengguna firmware apa yang dipakai di relay DIY-nya:
- **Jika ESPHome (Direkomendasikan):**
  - Tambahkan komponen `switch:` dengan `platform: gpio`, lalu adopt di Home Assistant (**Settings -> Devices & Services -> ESPHome**).
  - Entitas otomatis muncul sebagai `switch.<nama_relay>` (atau `light.*` jika memakai `platform: binary` / `output`).
- **Jika Tasmota / Arduino MQTT Manual:**
  - Pastikan broker **Mosquitto** aktif di Home Assistant dan integrasi **MQTT** terpasang.
  - Aktifkan MQTT Discovery (`SetOption19 0` di Tasmota + integrasi Tasmota, atau definisikan `mqtt: switch:` di `configuration.yaml` Home Assistant untuk sketch Arduino/ESP custom).
- **Mapping ke BochiX (`config.json`):**
  - Tambahkan setiap relay ke array `devices[]` dengan `name`, `room` (otomatis menjadi filter tab **Ruangan**!), `entity_id`, `type`, `shape_off`, dan `shape_on`.

### Langkah 6: Integrasi Sensor Daya PZEM-004T v3
Contoh konfigurasi **ESPHome** siap pakai untuk **PZEM-004T v3** (ESP32/ESP8266 via UART, ganti pin `tx_pin`/`rx_pin` sesuai wiring pengguna):

```yaml
uart:
  tx_pin: GPIO17   # ESP8266: misal GPIO14 (D5)
  rx_pin: GPIO16   # ESP8266: misal GPIO12 (D6)
  baud_rate: 9600
  stop_bits: 1

sensor:
  - platform: pzemac
    update_interval: 3s
    current:
      name: "PZEM Arus"
    voltage:
      name: "PZEM Tegangan"
    energy:
      name: "PZEM Energi"
    power:
      name: "PZEM Daya"
    frequency:
      name: "PZEM Frekuensi"
    power_factor:
      name: "PZEM Power Factor"
```

Setelah aktif di Home Assistant, biasanya muncul 4 entity:
- `sensor.pzem_daya` (Watt)
- `sensor.pzem_tegangan` (Volt)
- `sensor.pzem_arus` (Ampere)
- `sensor.pzem_energi` (kWh)

**Mapping ke BochiX (`config.json`):**
- Isi blok **`power_sensor`** (`power_entity`, `voltage_entity`, `current_entity`, `energy_entity`).
- BochiX akan otomatis:
  - Menampilkan grafik kurva **Penggunaan Daya (Watt)** real-time (24 sampel + angka puncak) di **Beranda** dan tab **Energi**.
  - Menampilkan 4 nilai PZEM (Daya, Tegangan, Arus, Energi) di tab **Energi** dan tile **Sensor Utama** (jika `sensors[].entity_id` dikosongkan, tile otomatis fallback membaca `power_sensor`).

### Langkah 7: Contoh Lengkap `config.json` Siap Pakai
AI agent dapat menyusun JSON seperti contoh di bawah (sesuaikan `ha_url`, `ha_token`, dan semua `entity_id` dengan hasil `POST /api/ha-entities`), lalu kirim langsung ke `POST http://<ip-tablet>:8080/api/config`:

```json
{
  "ha_url": "http://192.168.18.10:8123",
  "ha_token": "PASTE_LONG_LIVED_ACCESS_TOKEN_DI_SINI",
  "poll_interval_sec": 3,
  "idle_oled_min": 10,
  "weather": {
    "name": "Haurpanggung, Garut",
    "lat": -7.2167,
    "lon": 107.9000
  },
  "light_slider": {
    "name": "Lampu Bardi",
    "entity_id": "light.lampu_bardi_kamar"
  },
  "volume_slider": {
    "name": "Volume PC",
    "entity_id": "media_player.pc_utama"
  },
  "power_sensor": {
    "power_entity": "sensor.pzem_daya",
    "voltage_entity": "sensor.pzem_tegangan",
    "current_entity": "sensor.pzem_arus",
    "energy_entity": "sensor.pzem_energi"
  },
  "devices": [
    {
      "name": "Lampu Bardi",
      "room": "Kamar",
      "entity_id": "light.lampu_bardi_kamar",
      "type": "light",
      "shape_off": "circle",
      "shape_on": "sunny12"
    },
    {
      "name": "Relay Kipas",
      "room": "Kamar",
      "entity_id": "switch.relay_kipas",
      "type": "fan",
      "shape_off": "oval",
      "shape_on": "clover4"
    },
    {
      "name": "Relay Meja PC",
      "room": "Kerja",
      "entity_id": "switch.relay_meja_pc",
      "type": "switch",
      "shape_off": "square",
      "shape_on": "soft_burst"
    }
  ],
  "scenes": [
    { "name": "Kerja", "entity_id": "scene.mode_kerja" },
    { "name": "Santai", "entity_id": "scene.mode_santai" },
    { "name": "Tidur", "entity_id": "scene.mode_tidur" }
  ],
  "automations": [
    {
      "name": "Lampu Malam",
      "desc": "Redupkan Lampu Bardi saat malam",
      "entity_id": "automation.lampu_malam",
      "shape": "arch"
    }
  ],
  "sensors": [
    { "name": "Daya", "entity_id": "sensor.pzem_daya", "unit": "W", "shape": "sunny12" },
    { "name": "Tegangan", "entity_id": "sensor.pzem_tegangan", "unit": "V", "shape": "clover4" },
    { "name": "Arus", "entity_id": "sensor.pzem_arus", "unit": "A", "shape": "arch" },
    { "name": "Energi", "entity_id": "sensor.pzem_energi", "unit": "kWh", "shape": "circle" }
  ]
}
```

### Langkah 8: Verifikasi Pasca-Push
1. Cek respon `POST /api/config` mengembalikan `{"ok":true}`.
2. Pastikan di layar tablet (dalam <= 3 detik):
   - Status **Home Assistant** di kartu Beranda berubah menjadi `Terhubung`.
   - Kartu perangkat muncul sesuai `devices[]` dan tab **Ruangan** otomatis menampilkan filter ruangan unik.
   - Uji ketuk 1 relay -> lampu/relay fisik menyala dan kartu morph shape ke `shape_on`.
   - Uji geser & lepas slider **Lampu Bardi** -> kecerahan lampu berubah.
   - Uji geser & lepas slider **Volume PC** -> volume Windows berubah.
   - Cek kurva **Penggunaan Daya (Watt)** mulai menggambar titik sampel dari PZEM.

---

## 5. Panduan Troubleshooting Cepat untuk AI Agent

| Gejala | Kemungkinan Penyebab | Cara Periksa & Solusi |
| :--- | :--- | :--- |
| Status HA: `HTTP 401` | Token salah / kedaluwarsa / ada spasi di ujung | Buat ulang Long-Lived Access Token di HA; pastikan tidak ada newline/spasi di `ha_token`. |
| Status HA: `tidak dapat dijangkau` | Salah IP/port, beda subnet/VLAN, atau firewall server HA memblokir port `8123` | Cek `ha_url` format `http://IP:8123` (tanpa `/api` dan tanpa slash akhir); uji `curl` dari SSH tablet. |
| Kartu tampil `...` / `Menunggu HA` | Typo `entity_id` atau perangkat di HA sedang `unavailable` | Panggil `POST /api/ha-entities` untuk melihat nama `entity_id` persis seperti di HA. |
| Slider Lampu Bardi tidak merespons | Integrasi Tuya cloud delay atau entity bukan domain `light.*` | Cek di Developer Tools -> States HA apakah atribut `brightness` (0-255) ada; pertimbangkan Tuya Local untuk respons LAN. |
| Slider Volume PC tidak mengubah suara | HASS.Agent offline / MQTT putus / entity `media_player` tidak aktif | Pastikan HASS.Agent running di tray Windows dan status `media_player.<pc>` di HA bukan `unavailable`. |
| Grafik Watt flat di `0` / `-` | `power_entity` salah atau nilai state bukan angka (`unknown`) | Pastikan `power_sensor.power_entity` mengarah ke sensor Watt numerik (misal `sensor.pzem_daya`). |
| Cuaca Haurpanggung tampil `Menunggu jaringan` | Tablet belum punya akses internet/DNS keluar | Cek koneksi Wi-Fi / gateway router; Open-Meteo memakai HTTPS ke `api.open-meteo.com`. |
| Web Config `:8080` tidak bisa dibuka | IP tablet berubah atau HP beda jaringan Wi-Fi | Cek IP terbaru di tab **Sistem** atau tab **Wi-Fi** pada tablet; pastikan `tpt2-lvgl-demo` berjalan (`ps` via SSH). |
