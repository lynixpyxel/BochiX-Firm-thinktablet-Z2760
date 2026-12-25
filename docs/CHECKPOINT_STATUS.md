# CHECKPOINT: Status Perkembangan Sistem BochiX & Home Assistant

**Tanggal Checkpoint:** 2026-12-26 00:46 WIB  
**Status Keseluruhan:** Tablet **BochiX** sudah terinstal permanen di eMMC internal dan terhubung live ke **Home Assistant** di homelab; perangkat awal (Lampu Server WLED + Wake-on-LAN PC Utama + 4 Adegan Cepat + 1 Otomasi) sudah aktif dan terverifikasi.

> **Keamanan:** Dokumen ini sengaja **tidak** menyimpan `ha_token`, kata sandi Wi-Fi, atau kata sandi Mosquitto MQTT agar aman untuk di-commit ke GitHub.

---

## 1. Topologi & Alamat Perangkat Aktif

| Perangkat | Hostname / Peran | IP LAN / Wi-Fi | Port / Akses | Status |
| :--- | :--- | :--- | :--- | :--- |
| **Lenovo ThinkPad Tablet 2 (3682)** | `bochix` (BochiX Smart Home OS, **boot eMMC internal**) | `192.168.18.20` | Web Config `:8080`, SSH `root@192.168.18.20` | **ONLINE & TERHUBUNG KE HA** |
| **Homelab Server** | `lynix-homelab` (Debian 13 trixie, `x86_64`) | `192.168.18.180` | SSH key `lymn1x@192.168.18.180`, HA `:8123`, ESPHome `:6052`, Mosquitto MQTT `:1883` | **ONLINE** |
| **PC Windows Utama** | NIC `Intel I219-V` (`MAC A8:A1:59:F4:B4:E1`) | `192.168.18.122` | Wake-on-LAN (`switch.pc_utama`), ping `OK` | **ONLINE (WoL aktif)** |
| **Lampu WLED (Lampu Server)** | WLED Controller | `192.168.18.50` | Terintegrasi native di Home Assistant (`light.wled`) | **ONLINE & AKTIF DI BOCHIX** |

---

## 2. Status Firmware BochiX (Repo `e:\BochiX Firm`)

- **Commit terbaru sebelum checkpoint:** `0a62046` (`Add on-screen Install eMMC tab (hidden automatically once booted from eMMC)`)
- **Image USB terbaru:** `images/tpt2-lvgl-usb.img` (~290 MB, SHA-256: `B2DDE5127C392ED59DB3AD6D216A25A3E2DA3B5E078631EACE3BC16C270AA0EE`)
- **Sudah selesai & terverifikasi di hardware ThinkPad Tablet 2 (3682):**
  - Linux 6.12.117 i686 + Clover Trail patches `0001` sampai `0007` (EHCI, SCU cold reset, GPIO `INT33B2`, I2C polling `INT33B1`, SDIO 1.8V `INT33BB`).
  - Touchscreen Atmel maXTouch `ATML1000` stabil (tanpa timeout `-110`).
  - Wi-Fi internal Broadcom `BCM4330/4` (`brcmfmac` + NVRAM resmi Lenovo `GEW501WW` + `feature_disable=0x82800 roamoff=1`), profil tersimpan di `/etc/wpa_supplicant.conf`.
  - Instalasi permanen ke **eMMC internal (`SanDisk SEM64G` / `/dev/mmcblk0`)** lewat halaman UI **Install eMMC** (`emmc_inst.c` + `/usr/sbin/bochix-install-emmc`); tab `Install` otomatis hilang saat boot dari eMMC.
  - Retro boot splash Ryo Yamada (`1366x768`, `/usr/share/bochix/splash.raw`).
  - UI LVGL v9.2.2 dengan 7 tab (`Beranda`, `Ruangan`, `Otomasi`, `Energi`, `Wi-Fi`, `Tema`, `Sistem`), 6 palet tema (Material You Light/Dark + 4 Catppuccin), cuaca live **Haurpanggung, Garut** (Open-Meteo HTTPS), SNTP WIB, Auto-OLED Standby 10 menit, dan Web Configurator `:8080`.

---

## 3. Status Server Home Assistant & ESPHome (`192.168.18.180`)

### A. Docker Compose (`/home/lymn1x/homeassistant/docker-compose.yml`)
- `homeassistant` (`ghcr.io/home-assistant/home-assistant:stable`, `network_mode: host`, `TZ=Asia/Jakarta`, config di `/home/lymn1x/homeassistant/config`) -> `http://192.168.18.180:8123`
- `esphome` (`ghcr.io/esphome/esphome:stable`, `network_mode: host`, `TZ=Asia/Jakarta`, config di `/home/lymn1x/homeassistant/esphome`) -> `http://192.168.18.180:6052`
- **MQTT Broker:** `mosquitto.service` native systemd sudah berjalan di port `1883` (`allow_anonymous false`, `/etc/mosquitto/passwd`).

### B. Custom Components Terpasang (`/home/lymn1x/homeassistant/config/custom_components/`)
- `hacs` -> `v2.0.5`
- `hass_agent` -> `v2.1.2`
- `tuya_local` -> `v2026.12.0`

### C. Konfigurasi Aktif di Home Assistant
- **`configuration.yaml`:** Mengaktifkan `wake_on_lan:` dan `switch.pc_utama` (`MAC A8:A1:59:F4:B4:E1`, `host: 192.168.18.122`, `broadcast_address: 192.168.18.255`).
- **`automations.yaml`:**
  - `automation.jadwal_lampu_server` (**Jadwal Lampu Server**): otomatis nyalakan `light.wled` pukul `19:00:00` WIB dan matikan pukul `04:00:00` WIB (tombol manual `Jalankan` mengikuti jendela waktu saat ini).
- **`scenes.yaml`:**
  - `scene.mode_kerja` (`Kerja`, WLED ON 82%)
  - `scene.mode_gaming` (`Gaming`, WLED ON 100%)
  - `scene.mode_tidur` (`Tidur`, WLED ON 15%)
  - `scene.mode_pergi` (`Pergi`, WLED OFF)

### D. Rancangan Firmware ESPHome Siap Flash (`/home/lymn1x/homeassistant/esphome/bochix-esp32-node.yaml`)
- Tervalidasi di `ESPHome 2026.12.2` untuk board **ESP32 (`esp32dev`)**:
  - **4 Relay (Active-LOW `inverted: true`):** `GPIO25`, `GPIO26`, `GPIO27`, `GPIO33` (`Relay 1`..`Relay 4`)
  - **Sensor Daya PZEM-004T v3 (UART2):** `TX=GPIO17` -> RX PZEM, `RX=GPIO16` -> TX PZEM (`PZEM Daya`, `PZEM Tegangan`, `PZEM Arus`, `PZEM Energi`, `PZEM Frekuensi`, `PZEM Power Factor`)
  - **Slot Sensor DHT22/DHT11 (belum dipasang, masih di-comment):** `GPIO4` (`Suhu Ruangan`, `Kelembapan Ruangan`)
- `secrets.yaml` masih berisi placeholder `wifi_ssid` / `wifi_password` (perlu diisi Wi-Fi 2.4 GHz lewat tombol **SECRETS** di ESPHome `:6052` sebelum flash).

---

## 4. Konfigurasi Live Tablet BochiX Saat Ini (`192.168.18.20:8080`)

- **Home Assistant:** Terhubung ke `http://192.168.18.180:8123` (Long-Lived Token `BochiX Tablet` tersimpan lokal di `/etc/bochix/config.json` tablet).
- **Ruangan Direncanakan:** `Kamar` dan `Workspace` (ruangan PC; bisa diganti ke `Studio` / `Homelab` / `Setup PC` kapan saja).
- **Perangkat Aktif (`devices[]`):**
  1. **Lampu Server** -> `light.wled` (`light`, ruang `Workspace`, `circle` -> `sunny12`)
  2. **PC Utama** -> `switch.pc_utama` (`switch`, ruang `Workspace`, `square` -> `clover4`)
- **Slider Aktif:**
  - `light_slider`: **Lampu Server** (`light.wled`) *(sementara sampai Lampu Bardi masuk HA)*
  - `volume_slider`: **Volume PC** *(kosong, menunggu HASS.Agent)*
- **Adegan Cepat (`scenes[]`):** `Kerja`, `Gaming`, `Tidur`, `Pergi`
- **Otomasi (`automations[]`):** `Jadwal Lampu Server` (`automation.jadwal_lampu_server`)
- **Sensor PZEM (`power_sensor`):** Kosong, menunggu ESP32 + PZEM-004T di-flash.

---

## 5. Checklist Langkah Lanjutan (TODO Setelah Checkpoint)

1. **[ ] Lampu Bardi (Tuya Local):**
   - Selesaikan pairing **Tuya Local** (Cloud-assisted QR via Smart Life / Tuya Smart, tutup paksa app HP saat deteksi IP lokal).
   - Tambahkan entity `light.<lampu_bardi>` ke BochiX (`devices[]` ruang `Kamar` + pindahkan `light_slider` ke Lampu Bardi) dan perluas 4 `scenes.yaml` (`Kerja`, `Gaming`, `Tidur`, `Pergi`).
2. **[ ] Volume PC Windows & Shutdown/Sleep (HASS.Agent):**
   - Aktifkan integrasi **MQTT** (`127.0.0.1:1883`) dan **HASS.Agent** di HA.
   - Instal aplikasi **HASS.Agent** di PC Windows (`192.168.18.122`), aktifkan **Media Player** (`media_player.<nama_pc>`) dan opsional tombol Sleep/Shutdown.
   - Mapping `media_player.<nama_pc>` ke `volume_slider` BochiX, dan hubungkan `turn_off:` pada `switch.pc_utama` di `configuration.yaml`.
   - Verifikasi pengaturan Wake-on-LAN di BIOS (ErP Disabled, Wake on PCI-E Enabled) & Windows Device Manager (`Intel I219-V`).
3. **[ ] ESP32 (4 Relay + PZEM-004T v3 + DHT22/DHT11):**
   - Isi `secrets.yaml` di `http://192.168.18.180:6052`, kompilasi & flash `bochix-esp32-node.yaml` ke ESP32 via USB (`web.esphome.io`), lalu adopt di Home Assistant.
   - Mapping 4 relay ke `devices[]` (tentukan nama beban & ruang `Kamar` / `Workspace`) dan 4 entity PZEM ke `power_sensor` agar kurva **Penggunaan Daya (Watt)** & tab **Energi** aktif live.
   - Setelah DHT22/DHT11 dipasang di `GPIO4`, uncomment di YAML -> Install OTA -> tampilkan di tile **Sensor Utama** BochiX.
4. **[ ] Push GitHub:**
   - Jalankan `git push` di `e:\BochiX Firm` untuk menyinkronkan commit eMMC, UI Installer, dan Checkpoint ini ke GitHub (dan opsional unggah `images/tpt2-lvgl-usb.img` ke GitHub Releases).
