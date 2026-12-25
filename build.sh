#!/usr/bin/env bash
# Build bootable 32-bit UEFI USB image (output/images/disk.img) for
# Lenovo ThinkPad Tablet 2 (Machine Type 3682, Intel Atom Z2760 Clover Trail).
#
# Run inside Linux or WSL2 (Ubuntu/Debian), NOT native Windows cmd/PowerShell.
# Supports booting from USB and permanent install to internal eMMC via bochix-install-emmc.
set -euo pipefail

# Buildroot rejects PATH entries containing spaces (common in WSL2 via Windows PATH).
export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
BR_VER="${BR_VER:-2026.08.3}"
BR_TAR="buildroot-${BR_VER}.tar.xz"
BR_URL="https://buildroot.org/downloads/${BR_TAR}"
BR_DIR="${ROOT_DIR}/buildroot-${BR_VER}"
OUT_DIR="${ROOT_DIR}/output"
EXT_DIR="${ROOT_DIR}/br2-external"

# Ensure scripts inside br2-external are executable (useful when copied from NTFS/Windows)
chmod +x \
    "${EXT_DIR}/board/thinkpad-tablet2/post-build.sh" \
    "${EXT_DIR}/board/thinkpad-tablet2/post-image.sh" \
    "${EXT_DIR}/board/thinkpad-tablet2/rootfs-overlay/usr/sbin/tpt2-wifi-action" \
    "${EXT_DIR}/board/thinkpad-tablet2/rootfs-overlay/usr/sbin/bochix-install-emmc" \
    "${EXT_DIR}/board/thinkpad-tablet2/rootfs-overlay/etc/init.d/S45wifi" \
    "${EXT_DIR}/board/thinkpad-tablet2/rootfs-overlay/etc/init.d/S99lvgl-demo"

if [ ! -d "${BR_DIR}" ]; then
    echo "==> Downloading Buildroot ${BR_VER}..."
    curl -fL --retry 3 -o "${ROOT_DIR}/${BR_TAR}" "${BR_URL}"
    tar -xf "${ROOT_DIR}/${BR_TAR}" -C "${ROOT_DIR}"
    rm -f "${ROOT_DIR}/${BR_TAR}"
fi

echo "==> Configuring thinkpad_tablet2_3682_defconfig..."
make -C "${BR_DIR}" \
    O="${OUT_DIR}" \
    BR2_EXTERNAL="${EXT_DIR}" \
    thinkpad_tablet2_3682_defconfig

echo "==> Building image (toolchain + Linux 6.12.117 + LVGL 9.2.2 + GRUB IA32)..."
make -C "${BR_DIR}" \
    O="${OUT_DIR}" \
    BR2_EXTERNAL="${EXT_DIR}"

echo "==> Verifying critical kernel options and EFI artifacts..."
KCFG="${OUT_DIR}/build/linux-6.12.117/.config"
for sym in \
    CONFIG_X86_32=y \
    CONFIG_MATOM=y \
    CONFIG_FB_EFI=y \
    CONFIG_GPIO_CLOVERVIEW=y \
    CONFIG_I2C_DESIGNWARE_PLATFORM=y \
    CONFIG_I2C_HID_ACPI=y \
    CONFIG_HID_MULTITOUCH=y \
    CONFIG_USB_EHCI_HCD_PLATFORM=y \
    CONFIG_CLOVERVIEW_SCU_RESET=y \
    CONFIG_USB_RTL8152=y \
    CONFIG_MMC=y \
    CONFIG_MMC_BLOCK=y \
    CONFIG_MMC_SDHCI_ACPI=y \
    CONFIG_BRCMFMAC=m \
    CONFIG_BRCMFMAC_SDIO=y \
    CONFIG_ACPI_VIDEO=y; do
    if ! grep -q "^${sym}$" "${KCFG}"; then
        echo "ERROR: expected ${sym} in ${KCFG}" >&2
        exit 1
    fi
done

if grep -q "^CONFIG_PINCTRL_BAYTRAIL=" "${KCFG}"; then
    echo "ERROR: CONFIG_PINCTRL_BAYTRAIL must NOT be enabled!" >&2
    exit 1
fi

ls -lh \
    "${OUT_DIR}/images/efi-part/EFI/BOOT/bootia32.efi" \
    "${OUT_DIR}/images/bzImage" \
    "${OUT_DIR}/images/disk.img"

echo ""
echo "SUCCESS! Flash ${OUT_DIR}/images/disk.img to a USB flash drive."
echo "Boot from USB, then run 'bochix-install-emmc' (via SSH or Ctrl+Alt+F2) to install permanently onto internal eMMC."
