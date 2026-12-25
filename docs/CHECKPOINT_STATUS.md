# CHECKPOINT: Status Perkembangan Sistem BochiX & Home Assistant

**Tanggal Checkpoint:** 2026-12-26 01:28 WIB  
**Status Keseluruhan:** Tablet **BochiX** (eMMC internal `192.168.18.20`) berjalan dengan tab **`Server`** (**Kontrol PC Utama terpisah** + **monitoring 3 server homelab** via Prometheus -> Home Assistant). Metrik **`Lynix Homelab` (`192.168.18.180`)** dan **`Ryo Yamada` (`192.168.18.10`)** sudah tampil LIVE, sedangkan **`Ikuyo` (`192.168.18.67`)** sudah terdaftar di Prometheus, HA, dan BochiX (tinggal pasang `prometheus-node-exporter`).

> **Keamanan:** Dokumen ini sengaja **tidak** menyimpan `ha_token`, kata sandi Wi-Fi, atau kata sandi Mosquitto MQTT agar aman untuk di-commit ke GitHub.

---

## 1. Topologi & Alamat Perangkat Aktif

| Perangkat | Hostname / Peran | IP LAN / Wi-Fi | Port / Akses | Status |
| :--- | :--- | :--- | :--- | :--- |
| **Lenovo ThinkPad Tablet 2 (3682)** | `bochix` (BochiX Smart Home OS, **boot eMMC internal**) | `192.168.18.20` | Web Config `:8080`, SSH `root@192.168.18.20` | **ONLINE & TERHUBUNG KE HA** |
| **Homelab Server 1** | `lynix-homelab` (Debian 13 trixie, `x86_64`) | `192.168.18.180` | SSH key `lymn1x@192.168.18.180`, HA `:8123`, ESPHome `:6052`, Mosquitto `:1883`, Prometheus `:9090`, `node_exporter :9100` | **ONLINE (Metrik LIVE di BochiX)** |
| **Homelab Server 2** | `ryo-yamada` (Debian 13 trixie, `x86_64`) | `192.168.18.10` | SSH `:22`, HTTP `:80`, `node_exporter :9100` | **ONLINE (Metrik LIVE di BochiX)** |
| **Homelab Server 3** | `Ikuyo` (`ikuyo@192.168.18.67`) | `192.168.18.67` | SSH `:22`, target Prometheus `192.168.18.67:9100` siap | **TERDAFTAR (tinggal pasang `prometheus-node-exporter`)** |
| **PC Windows Utama** | NIC `Intel I219-V` (`MAC A8:A1:59:F4:B4:E1`), **HASS.Agent v2.2.1** | `192.168.18.122` | WoL + Shutdown (`switch.pc_utama`), Volume (`media_player.pc_utama`), Sleep (`script.sleep_pc`), Local API `:5115` | **ONLINE & AKTIF PENUH DI BOCHIX** |
| **Lampu WLED (Lampu Server)** | WLED Controller | `192.168.18.50` | Terintegrasi native di Home Assistant (`light.wled`) | **ONLINE & AKTIF DI BOCHIX** |

---

## 2. Status Firmware BochiX (Repo `e:\BochiX Firm`)

- **Commit terbaru sebelum checkpoint:** `0a62046` (`Add on-screen Install eMMC tab (hidden automatically once booted from eMMC)`)
- **Image USB terbaru:** `images/tpt2-lvgl-usb.img` (~290 MB, SHA-256: `051465F0FEF311024EA2E9DE3DA6D3F8918D31D0DC2FF96D4FF9C696844F733F`)
- **Sudah selesai & terverifikasi di hardware ThinkPad Tablet 2 (3682):**
  - Linux 6.12.117 i686 + Clover Trail patches `0001` sampai `0007` (EHCI, SCU cold reset, GPIO `INT33B2`, I2C polling `INT33B1`, SDIO 1.8V `INT33BB`).
  - Touchscreen Atmel maXTouch `ATML1000` stabil (tanpa timeout `-110`).
  - Wi-Fi internal Broadcom `BCM4330/4` (`brcmfmac` + NVRAM resmi Lenovo `GEW501WW` + `feature_disable=0x82800 roamoff=1`), profil tersimpan di `/etc/wpa_supplicant.conf`.
  - Instalasi permanen ke **eMMC internal (`SanDisk SEM64G` / `/dev/mmcblk0`)** lewat halaman UI **Install eMMC** (`emmc_inst.c` + `/usr/sbin/bochix-install-emmc`); tab `Install` otomatis hilang saat boot dari eMMC.
  - Retro boot splash Ryo Yamada (`1366x768`, `/usr/share/bochix/splash.raw`).
  - UI LVGL v9.2.2 dengan **8 tab di eMMC** (`Beranda`, `Ruangan`, `Otomasi`, `Energi`, **`Server`**, `Wi-Fi`, `Tema`, `Sistem`), 6 palet tema (Material You Light/Dark + 4 Catppuccin), cuaca live **Haurpanggung, Garut** (Open-Meteo HTTPS), SNTP WIB, Auto-OLED Standby 10 menit, dan Web Configurator `:8080`.
  - Binary terbaru sudah di-hot-deploy live ke eMMC `/usr/bin/tpt2-lvgl-demo` (MD5 `05e3ecd3677062d568316eefb9ca6c15`).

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
- **Integrasi Aktif:** `mqtt` (`127.0.0.1:1883`, user `bochix`), `hass_agent` (`pc_utama`, **mode MQTT Discovery** agar `media_player.pc_utama` aktif!), `wled` (`192.168.18.50`).
- **`configuration.yaml`:** Mengaktifkan `wake_on_lan:` dan `switch.pc_utama` (`MAC A8:A1:59:F4:B4:E1`, `host: 192.168.18.122`, `broadcast_address: 192.168.18.255`) dengan `turn_off:` memanggil `button.press` -> `button.pc_utama_pc_shutdown`.
- **`scripts.yaml`:**
  - `script.sleep_pc` (**Sleep PC**): memanggil `button.press` -> `button.pc_utama_pc_sleep`.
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
- **Perangkat Aktif (`devices[]` di Beranda — terpisah dari PC Utama agar `Matikan Semua` aman!):**
  1. **Lampu Server** -> `light.wled` (`light`, ruang `Workspace`, `circle` -> `sunny12`)
- **Kontrol PC (`pc_control` di tab `Server`):**
  - **PC Utama:** `wol_entity: switch.pc_utama`, `sleep_entity: button.pc_utama_pc_sleep`, `shutdown_entity: button.pc_utama_pc_shutdown` (konfirmasi 2 langkah).
- **Monitoring Server (`servers[]` di tab `Server`):**
  1. **Lynix Homelab (`192.168.18.180`):** `binary_sensor.srv_180_online`, `sensor.srv_180_{cpu,ram,disk,temp,uptime}` (**LIVE!**)
  2. **Ryo Yamada (`192.168.18.10`):** `binary_sensor.srv_10_online`, `sensor.srv_10_{cpu,ram,disk,temp,uptime}` (**LIVE!**)
  3. **Ikuyo (`192.168.18.67`):** `binary_sensor.srv_67_online`, `sensor.srv_67_{cpu,ram,disk,temp,uptime}` (siap otomatis begitu `prometheus-node-exporter` dipasang di `.67`)
- **Slider Aktif:**
  - `light_slider`: **Lampu Server** (`light.wled`) *(sementara sampai Lampu Bardi masuk HA)*
  - `volume_slider`: **Volume PC** (`media_player.pc_utama`) *(terverifikasi live!)*
- **Adegan Cepat (`scenes[]`):** `Kerja`, `Gaming`, `Tidur`, `Pergi`
- **Otomasi (`automations[]`):**
  1. `Jadwal Lampu Server` (`automation.jadwal_lampu_server`, 19:00-04:00 WIB)
  2. `Sleep PC` (`script.sleep_pc`, ketuk `Jalankan` untuk menidurkan PC)
- **Sensor PZEM (`power_sensor`):** Kosong, menunggu ESP32 + PZEM-004T di-flash.

---

## 5. Checklist Langkah Lanjutan (TODO Setelah Checkpoint)

1. **[ ] Lampu Bardi (Tuya Local):**
   - Selesaikan pairing **Tuya Local** (Cloud-assisted QR via Smart Life / Tuya Smart, tutup paksa app HP saat deteksi IP lokal).
   - Tambahkan entity `light.<lampu_bardi>` ke BochiX (`devices[]` ruang `Kamar` + pindahkan `light_slider` ke Lampu Bardi) dan perluas 4 `scenes.yaml` (`Kerja`, `Gaming`, `Tidur`, `Pergi`).
2. **[x] Volume PC Windows & Shutdown/Sleep (HASS.Agent) — SELESAI!**
   - MQTT (`127.0.0.1:1883`, user `bochix`) & HASS.Agent v2.2.1 (MQTT Discovery) aktif; `media_player.pc_utama` live di slider **Volume PC** BochiX.
   - `button.pc_utama_pc_shutdown` terhubung ke `turn_off` kartu **`PC Utama`** (WoL + Shutdown); `button.pc_utama_pc_sleep` terhubung ke `script.sleep_pc` di tab **Otomasi**.
   - *(Opsional besok: pastikan BIOS ErP Disabled & Wake on PCI-E Enabled + kunci DHCP IP `192.168.18.122` untuk tes WoL dari kondisi mati total.)*
3. **[ ] ESP32 (4 Relay + PZEM-004T v3 + DHT22/DHT11):**
   - Isi `secrets.yaml` di `http://192.168.18.180:6052`, kompilasi & flash `bochix-esp32-node.yaml` ke ESP32 via USB (`web.esphome.io`), lalu adopt di Home Assistant.
   - Mapping 4 relay ke `devices[]` (tentukan nama beban & ruang `Kamar` / `Workspace`) dan 4 entity PZEM ke `power_sensor` agar kurva **Penggunaan Daya (Watt)** & tab **Energi** aktif live.
   - Setelah DHT22/DHT11 dipasang di `GPIO4`, uncomment di YAML -> Install OTA -> tampilkan di tile **Sensor Utama** BochiX.
4. **[ ] Aktifkan Metrik Server 3 (`ikuyo@192.168.18.67`):**
   - Server 2 (**`Ryo Yamada`**, `192.168.18.10`) sudah **LIVE** (`CPU`, `RAM`, `Disk`, `Suhu`, `Uptime`).
   - Untuk Server 3 (**`Ikuyo`**, `192.168.18.67`), jalankan `sudo apt update && sudo apt install -y prometheus-node-exporter` di `.67` -> target Prometheus `server_67`, sensor HA `srv_67_*`, dan kartu BochiX sudah siap sehingga langsung tampil otomatis!
5. **[ ] Push GitHub:**
   - Jalankan `git push` di `e:\BochiX Firm` untuk menyinkronkan commit eMMC, UI Installer, dan Checkpoint ini ke GitHub (dan opsional unggah `images/tpt2-lvgl-usb.img` ke GitHub Releases).
