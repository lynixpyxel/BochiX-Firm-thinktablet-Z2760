# BochiX Smart Home OS (Lenovo ThinkPad Tablet 2 - 3682)

Minimal custom Linux smart-home wall-panel OS built with **Buildroot (i686)**, **Linux 6.12.117** (Intel Atom Z2760 Clover Trail patches), **32-bit UEFI GRUB2 (`bootia32.efi`)**, and **LVGL v9.2.2** (`efifb` + `evdev`) for the **Lenovo ThinkPad Tablet 2 (Machine Type 3682)**.

> **Internal eMMC Support:** `CONFIG_MMC_BLOCK=y` is enabled so BochiX can be installed permanently onto the internal `SanDisk SEM64G` eMMC (`/dev/mmcblk0`). The firmware **never** touches internal eMMC automatically on boot; it only writes to eMMC when you explicitly run `bochix-install-emmc` and confirm `YA-INSTALL-EMMC`.

---

## Key Features

- **Retro Pixel-Art Boot Splash (`1366x768`):** Custom `BochiX` splash loaded from `/usr/share/bochix/splash.raw` (`XRGB8888`), with boot progress bar and immediate memory release after dismissal.
- **Universal Home Assistant Dashboard (Zero Mock, Zero Reflash):**
  - Driven dynamically by `/etc/bochix/config.json` via Home Assistant REST API (`/api/states` & `/api/services/...`).
  - Supports Bardi smart lights (`light.*` with `brightness_pct` dimmer slider), Windows PC volume (`media_player.*` / `number.*` via HASS.Agent), DIY ESPHome/Tasmota/MQTT relays, scenes, automations, and **PZEM-004T** energy telemetry.
  - **Embedded Web Configurator (`http://<tablet-ip>:8080`):** Manage Home Assistant credentials, auto-fetch HA entities, and add/edit/remove devices from any phone or PC browser on the LAN with instant live hot-reload.
- **Live Weather & SNTP WIB Clock:** Real-time clock synced via SNTP (`WIB-7`) paired with live Open-Meteo HTTPS weather (default: **Haurpanggung, Garut**).
- **Real-Time Power Curve (Watt):** 24-sample rolling Watt graph on **Beranda** and full **Energi** tab (Watt, Volt, Ampere, kWh) fed from Home Assistant PZEM sensors.
- **Material You + Catppuccin Theme Engine (`Tema` Tab):**
  - 6 WCAG AA verified theme presets: **Material You Light** (default), **Material You Dark**, **Catppuccin Latte**, **Catppuccin Frappe**, **Catppuccin Macchiato**, **Catppuccin Mocha**.
  - 5 accent seeds (`Hijau`, `Biru`, `Ungu`, `Amber`, `Coral`) + 3 motion modes (`Bouncy`, `Standar`, `Minimal`), persisted in `/etc/bochix/prefs.json`.
- **On-Device Wi-Fi Manager & Power Menu:** Built-in `wpa_supplicant` scanner, on-screen QWERTY keyboard, saved profile persistence (`/etc/wpa_supplicant.conf`), screen brightness/dimmer control, Restart, Shutdown, and **Auto-OLED Standby** after 10 minutes of inactivity with anti-burn-in drift.

---

## Verified Hardware Status (ThinkPad Tablet 2 - 3682)

| Subsystem | Hardware / ACPI ID | Status on 3682 | Notes |
| :--- | :--- | :--- | :--- |
| CPU | Intel Atom Z2760 (Clover Trail, 32-bit) | Confirmed | Boots via 32-bit UEFI (`bootia32.efi`), `idle=poll` default (C1 tuning option in GRUB) |
| Display | `efifb` `1366x768` 32-bpp | Confirmed | Smooth LVGL rendering + software/hardware dimmer |
| Touchscreen | Atmel maXTouch `ATML1000` (`PNP0C50` on `INT33B1`) | Confirmed | Patches `0004`–`0006` (`ACCESS_POLLING` + runtime PM lock prevent I2C timeout `-110`) |
| Wi-Fi | Broadcom `BCM4330/4` SDIO (`INT33BB`, `_UID 2`) | Confirmed | Patch `0007` + Lenovo `GEW501WW` NVRAM + `brcmfmac feature_disable=0x8280 roamoff=1` (WPA2 verified) |
| USB & Debug LAN | `INT33B6` / `INT33B9` + Realtek `RTL8152` | Confirmed | Patches `0001`–`0002`, Dropbear SSH (`root` / `tpt2`) |
| Cold Reset | Clover Trail SCU `INT33B5` | Confirmed | Patch `0003` enables clean reboot |
| Internal eMMC | SanDisk `SEM64G` (`INT33BA`) | Supported | `CONFIG_MMC_BLOCK=y` + `/usr/sbin/bochix-install-emmc` (GPT + 32-bit UEFI + full ~58 GB ext4) |

---

## Quick Start: Home Assistant & Device Setup

For step-by-step setup instructions (including **Lampu Bardi / Tuya**, **Windows PC Volume via HASS.Agent**, **DIY Relays**, **PZEM-004T ESPHome YAML**, and full `/api/config` JSON schema, written for both humans and AI agents), see:

- **[docs/AI_AGENT_SETUP_HOME_ASSISTANT.md](docs/AI_AGENT_SETUP_HOME_ASSISTANT.md)**
- **[AGENTS.md](AGENTS.md)**

Quick flow after booting BochiX from USB:
1. Open the **Wi-Fi** tab on the tablet and connect to your Wi-Fi network (credentials auto-save to `/etc/wpa_supplicant.conf`).
2. Check the tablet IP address on **Beranda** or **Sistem**, then open `http://<tablet-ip>:8080` from your phone or PC browser.
3. Enter your Home Assistant URL (`http://<ha-ip>:8123`) and Long-Lived Access Token, click **Muat Entity HA**, map your devices/sliders/PZEM sensors, and click **Simpan**. The tablet updates live.

---

## Building the USB Image (Linux / WSL2 Ubuntu)

Buildroot requires a Linux ext4 filesystem (do **not** run Buildroot directly inside `/mnt/e/...` on NTFS).

```bash
# 1. Install Buildroot host dependencies (Ubuntu/Debian)
sudo apt-get update
sudo apt-get install -y \
    build-essential bc bison flex cpio curl file git libncurses-dev \
    libelf-dev libssl-dev patch perl python3 rsync unzip wget xz-utils \
    cmake gawk

# 2. Clone into Linux ext4 filesystem (e.g., ~/bochix)
git clone <your-repo-url> ~/bochix
cd ~/bochix

# Note on Ubuntu 25.x+ with uutils coreutils:
# Ensure GNU install is active if Buildroot warns about uutils install:
# sudo update-alternatives --install /usr/bin/install install /usr/bin/gnuinstall 100

# 3. Build bootable USB image (first build ~20-40 min; app-only rebuild ~15 sec)
chmod +x build.sh
./build.sh
```

Build output:
- `output/images/disk.img` (~258 MB GPT USB image: 64 MB FAT32 ESP with `bootia32.efi` + `grub.cfg` + `bzImage`, plus 192 MB ext4 rootfs).

### Fast App-Only Rebuild (After Editing `src/`)
```bash
rm -rf output/build/tpt2-lvgl-demo-1.0.0
./build.sh
```

---

## Flashing to USB Flash Drive

- **Windows:** Use **Rufus** (DD Image mode if prompted) or **balenaEtcher**, select `output/images/disk.img` (or your copied `images/tpt2-lvgl-usb.img`), and flash to a **USB flash drive**.
- **Linux:**
  ```bash
  lsblk -o NAME,SIZE,TRAN,MODEL
  sudo dd if=output/images/disk.img of=/dev/sdX bs=4M status=progress conv=fsync
  ```
- **Booting ThinkPad Tablet 2:** Plug the USB drive into the full-size USB port, power on while holding **Volume Up** (or press **F12** on a USB keyboard), and choose the USB drive.

---

## Installing Permanently to Internal eMMC (`SanDisk SEM64G`)

> **WARNING:** Installing to internal eMMC will **permanently erase Windows and all existing data** on `/dev/mmcblk0`.

1. Flash `disk.img` to a USB flash drive and boot ThinkPad Tablet 2 from USB first.
2. (Optional) Configure your Wi-Fi, Home Assistant (`:8080`), and Theme on USB first; the installer automatically copies your live `/etc/wpa_supplicant.conf`, `/etc/bochix/config.json`, and `/etc/bochix/prefs.json` to the eMMC.
3. Open a shell on the tablet via SSH (`ssh root@<tablet-ip>`, password `tpt2`) or local USB keyboard (`Ctrl+Alt+F2`), then run:
   ```sh
   bochix-install-emmc
   ```
4. Verify the detected target disk (`/dev/mmcblk0`, e.g. `SEM64G`), then type `YA-INSTALL-EMMC`.
5. The installer creates a clean GPT table (`128 MB` FAT32 ESP with both `/EFI/BOOT/bootia32.efi` and `/EFI/Microsoft/Boot/bootmgfw.efi` for Lenovo 32-bit UEFI compatibility + full remaining ~58 GB `ext4` rootfs), writes a unique `PARTUUID` + `ESP UUID` into `grub.cfg`, and copies the live system.
6. Run `poweroff`, **unplug the USB flash drive**, and power the tablet back on. BochiX will boot directly from internal eMMC (verified on tab **Sistem -> Storage: eMMC Internal**).

---

## Repository Layout

```text
.
├── AGENTS.md                                      # Entrypoint rules for AI agents
├── README.md                                      # Project overview & build guide
├── build.sh                                       # Reproducible Buildroot image builder
├── docs/
│   └── AI_AGENT_SETUP_HOME_ASSISTANT.md           # Complete HA + Bardi + HASS.Agent + PZEM guide
└── br2-external/
    ├── configs/thinkpad_tablet2_3682_defconfig    # Buildroot i686 defconfig
    ├── board/thinkpad-tablet2/
    │   ├── linux.config.fragment                  # Clover Trail kernel config (MMC_BLOCK off)
    │   ├── grub-efi.cfg                           # 32-bit UEFI GRUB entries
    │   ├── genimage-efi.cfg                       # GPT USB disk image layout
    │   ├── patches/linux/0001..0007*.patch        # Z2760 EHCI, SCU, GPIO, I2C, SDIO patches
    │   └── rootfs-overlay/
    │       ├── etc/bochix/config.json             # Default clean BochiX config
    │       ├── etc/modprobe.d/brcmfmac.conf       # BCM4330 WPA2 fix
    │       ├── lib/firmware/brcm/                 # Official Lenovo 3682 BCM4330 NVRAM
    │       └── usr/share/bochix/splash.raw        # 1366x768 retro boot splash
    └── package/
        ├── lvgl/                                  # LVGL v9.2.2 package + lv_conf.h
        └── tpt2-lvgl-demo/src/                    # BochiX C application (UI, HA, WebCfg, Wi-Fi, NTP)
```

---

## Debugging Tips

- **Local debug shell:** Press `Ctrl+Alt+F2` on a USB keyboard (`root` / `tpt2`), or connect over SSH (`ssh root@<tablet-ip>`).
- **Check BochiX logs:** `cat /var/log/tpt2-lvgl-demo.log`
- **Check kernel drivers:** `dmesg | grep -iE 'cloverview|INT33B|i2c_designware|i2c_hid|ATML|brcmfmac|ehci|efifb'`

---

## Credits & References

- Clover Trail kernel patches `0001`–`0005` & `0007` (GPL-2.0): [servidorjarvis1-svg/elitepad-900-linux](https://github.com/servidorjarvis1-svg/elitepad-900-linux)
- Z2760 bootloader & C1 idle tuning notes: [furryalien/acer-iconia-w3-linux](https://github.com/furryalien/acer-iconia-w3-linux)
- UI framework: [LVGL v9.2.2](https://github.com/lvgl/lvgl) (MIT)
- Weather data API: [Open-Meteo](https://open-meteo.com/)
