/**
 * Minimal LVGL v9.2.2 configuration for Lenovo ThinkPad Tablet 2 (3682)
 * Material You Expressive IoT OS (Light Mode + Sage Pastel default)
 */
#ifndef LV_CONF_H
#define LV_CONF_H

/* Color depth: 32-bit matches standard UEFI GOP efifb */
#define LV_COLOR_DEPTH 32

/* Use glibc malloc/string/sprintf */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/* Refresh & input polling cadence (16ms -> up to 60 FPS) */
#define LV_DEF_REFR_PERIOD 16
#define LV_DPI_DEF         155 /* 10.1" 1366x768 */

/* Single-threaded main loop */
#define LV_USE_OS LV_OS_NONE

/* Software renderer */
#define LV_USE_DRAW_SW 1
#define LV_DRAW_SW_DRAW_UNIT_CNT 1

/* Logging to stderr/logfile */
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* Fonts for clear Material You hierarchy on 1366x768 */
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

/* Layout & widget set */
#define LV_USE_FLEX         1
#define LV_USE_GRID         1
#define LV_USE_ARC          1
#define LV_USE_BAR          1
#define LV_USE_BUTTON       1
#define LV_USE_BUTTONMATRIX 1
#define LV_USE_CHART        1
#define LV_USE_IMAGE        1
#define LV_USE_KEYBOARD     1
#define LV_USE_LABEL        1
#define LV_USE_SLIDER       1
#define LV_USE_SWITCH       1
#define LV_USE_TEXTAREA     1
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 0

/* Linux Display Driver: fbdev (/dev/fb0) */
#define LV_USE_LINUX_FBDEV 1
#define LV_LINUX_FBDEV_BSD 0
#define LV_LINUX_FBDEV_RENDER_MODE LV_DISPLAY_RENDER_MODE_PARTIAL
#define LV_LINUX_FBDEV_BUFFER_COUNT 2
#define LV_LINUX_FBDEV_BUFFER_SIZE 60

/* Linux Input Driver: evdev (/dev/input/event*) */
#define LV_USE_EVDEV 1

/* Disable unused demos/examples */
#define LV_BUILD_EXAMPLES 0
#define LV_USE_DEMO_WIDGETS 0
#define LV_USE_DEMO_BENCHMARK 0

#endif /* LV_CONF_H */
