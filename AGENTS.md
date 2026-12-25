# AGENTS.md - Panduan Cepat untuk AI Agent (BochiX)

Dokumen ini adalah titik masuk utama bagi AI agent yang membantu mengembangkan firmware **BochiX Smart Home OS** atau membantu pengguna menghubungkan tablet **BochiX** ke **Home Assistant** dan perangkat IoT rumah.

## Aturan Keamanan Wajib
1. **Jangan pernah menulis ke eMMC internal (`/dev/mmcblk0`) secara otomatis** tanpa perintah eksplisit pengguna. `CONFIG_MMC_BLOCK=y` sudah diaktifkan atas persetujuan eksplisit pengguna untuk instalasi permanen lewat skrip interaktif `/usr/sbin/bochix-install-emmc` (yang mewajibkan konfirmasi `YA-INSTALL-EMMC`).
2. **Jangan pernah commit rahasia** ke Git (`ha_token` Home Assistant, kata sandi Wi-Fi nyata, atau file backup `/etc/wpa_supplicant.conf` dari tablet).
3. **Jangan commit file image besar** (`images/*.img`, `output/`, `buildroot-*/`) karena melebihi batas 100 MB GitHub.

## Tugas yang Paling Sering Diminta

### 1. Setup Home Assistant & Perangkat IoT (Bardi, PC Volume, Relay DIY, PZEM-004T)
Baca panduan operasional lengkap dan status checkpoint terbaru di:
- **[docs/CHECKPOINT_STATUS.md](docs/CHECKPOINT_STATUS.md)** (status live server, IP, entity aktif, & daftar TODO lanjutan)
- **[docs/AI_AGENT_SETUP_HOME_ASSISTANT.md](docs/AI_AGENT_SETUP_HOME_ASSISTANT.md)** (runbook arsitektur, skema JSON, & API)

Ringkasan cepat:
- **Tidak perlu recompile atau flash ulang firmware** untuk menambah/mengubah perangkat, adegan, otomasi, sensor, atau lokasi cuaca.
- Ubah konfigurasi live via HTTP API bawaan tablet di port `8080`:
  - `GET http://<ip-tablet>:8080/api/config`
  - `POST http://<ip-tablet>:8080/api/config` (langsung simpan ke `/etc/bochix/config.json` + hot-reload UI)
  - `POST http://<ip-tablet>:8080/api/ha-entities` (proxy daftar semua `entity_id` dari Home Assistant)
- Akses SSH debug tablet (jika diperlukan): `ssh root@<ip-tablet>` (password default: `tpt2`), log aplikasi di `/var/log/tpt2-lvgl-demo.log`.

### 2. Modifikasi & Rebuild Firmware (WSL2 / Linux)
- Sumber aplikasi LVGL: `br2-external/package/tpt2-lvgl-demo/src/`
- Overlay rootfs: `br2-external/board/thinkpad-tablet2/rootfs-overlay/`
- Kernel patches (Intel Atom Z2760 Clover Trail): `br2-external/board/thinkpad-tablet2/patches/linux/`
- Build ulang cepat (WSL2 Ubuntu, filesystem ext4 Linux, bukan langsung di `/mnt/...`):
  - Hapus hanya `output/build/tpt2-lvgl-demo-1.0.0` (jangan hapus cache kernel `linux-6.12.117`), lalu jalankan `./build.sh`.
- Output image USB: `output/images/disk.img` (disalin lokal ke `images/tpt2-lvgl-usb.img`).
