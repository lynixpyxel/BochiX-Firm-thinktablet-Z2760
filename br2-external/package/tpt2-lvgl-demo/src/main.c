/*
 * BochiX Smart Home OS (LVGL v9.2.2) for Lenovo ThinkPad Tablet 2 (3682)
 *
 * Features:
 * - Retro 1366x768 boot splash (/usr/share/bochix/splash.raw, freed after boot)
 * - Universal Home Assistant REST API integration driven by /etc/bochix/config.json
 * - Embedded HTTP Web Configurator on port 8080 (live hot-reload, zero firmware reflash)
 * - Live Open-Meteo weather (default: Haurpanggung, Garut) + SNTP WIB clock
 * - Real PZEM-004T Watt power curve on Beranda & Energi tabs (zero mock numbers)
 * - 6 WCAG-AA verified theme presets (Material You Light/Dark + 4 Catppuccin flavors) x 5 seeds
 * - Auto-OLED Standby after 10 min idle with anti-burn-in pixel drift
 */
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/input.h>
#include <math.h>
#include <net/if.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "m3_shapes.h"
#include "wifi_mgr.h"
#include "ntp_sync.h"
#include "bochix_cfg.h"
#include "ha_client.h"
#include "web_cfg.h"
#include "emmc_inst.h"

#define BITS_PER_LONG (sizeof(unsigned long) * 8)
#define NBITS(x) ((((x) - 1) / BITS_PER_LONG) + 1)
#define TEST_BIT(bit, arr) (((arr)[(bit) / BITS_PER_LONG] >> ((bit) % BITS_PER_LONG)) & 1UL)

#define NUM_TABS      9
#define NUM_SEEDS     5
#define MAX_LOGS      5
#define MAX_ROOMS     8
#define SPLASH_PATH   "/usr/share/bochix/splash.raw"
#define SPLASH_W      1366
#define SPLASH_H      768

typedef struct {
    const char *name;
    uint32_t swatch;
    uint32_t primary;
    uint32_t on_primary;
    uint32_t primary_container;
    uint32_t on_primary_container;
} seed_colors_t;

typedef struct {
    const char *label;
    const char *sub;
    uint32_t surface;
    uint32_t surface_low;
    uint32_t surface_card;
    uint32_t surface_high;
    uint32_t surface_highest;
    uint32_t outline;
    uint32_t outline_var;
    uint32_t text_primary;
    uint32_t text_secondary;
    uint32_t ok_fg;
    uint32_t ok_bg;
    uint32_t danger_fg;
    uint32_t danger_bg;
    uint32_t err_fg;
    uint32_t focus;
    seed_colors_t seeds[NUM_SEEDS];
} theme_preset_t;

/* All 6 themes x 5 seeds verified >= 5.14:1 WCAG AA contrast */
static const theme_preset_t THEMES[THEME_COUNT] = {
    [THEME_M3_LIGHT] = {
        .label = "Material You Light",
        .sub   = "Tonal cerah (default)",
        .surface = 0xF4FAF2, .surface_low = 0xEBF4E8, .surface_card = 0xFFFFFF,
        .surface_high = 0xE3EFE0, .surface_highest = 0xD3E2CF,
        .outline = 0x8EA38B, .outline_var = 0xC9D9C5,
        .text_primary = 0x181D17, .text_secondary = 0x424E41,
        .ok_fg = 0x175C32, .ok_bg = 0xD4F3DC,
        .danger_fg = 0xFFFFFF, .danger_bg = 0xB3261E, .err_fg = 0x9E1C16, .focus = 0x1B5EA8,
        .seeds = {
            { "Hijau", 0x9BD9AC, 0x2D6A45, 0xFFFFFF, 0xBEEBC8, 0x0C381E },
            { "Biru",  0x90BFF9, 0x1B5EA8, 0xFFFFFF, 0xCBE2FF, 0x062C58 },
            { "Ungu",  0xC5B5F7, 0x5E47A6, 0xFFFFFF, 0xE2D7FF, 0x26155B },
            { "Amber", 0xF2C96B, 0x8C5800, 0xFFFFFF, 0xFCE1A6, 0x362000 },
            { "Coral", 0xF5A4BE, 0xA4375C, 0xFFFFFF, 0xFFD6E2, 0x4C0E25 },
        },
    },
    [THEME_M3_DARK] = {
        .label = "Material You Dark",
        .sub   = "Tonal gelap hemat mata",
        .surface = 0x111318, .surface_low = 0x161920, .surface_card = 0x1B1E25,
        .surface_high = 0x252932, .surface_highest = 0x303540,
        .outline = 0x565D6D, .outline_var = 0x2D323D,
        .text_primary = 0xE4E7EE, .text_secondary = 0xA8B0C2,
        .ok_fg = 0x9BE0AF, .ok_bg = 0x1E3325,
        .danger_fg = 0x3B0807, .danger_bg = 0xF2B8B5, .err_fg = 0xF2B8B5, .focus = 0x93C5FD,
        .seeds = {
            { "Hijau", 0x9AD9AC, 0x9AD9AC, 0x0B361C, 0x20472C, 0xC6F2D1 },
            { "Biru",  0xA8C7FA, 0xA8C7FA, 0x062E6F, 0x1F3C6B, 0xCFE4FF },
            { "Ungu",  0xCFC2FF, 0xCFC2FF, 0x33206D, 0x3E2E70, 0xE9DDFF },
            { "Amber", 0xF6CE6B, 0xF6CE6B, 0x3E2800, 0x523C0E, 0xFFE8A3 },
            { "Coral", 0xFFB0C8, 0xFFB0C8, 0x5E1133, 0x612540, 0xFFD9E3 },
        },
    },
    [THEME_CTP_LATTE] = {
        .label = "Catppuccin Latte",
        .sub   = "Pastel terang lembut",
        .surface = 0xEFF1F5, .surface_low = 0xE6E9EF, .surface_card = 0xFFFFFF,
        .surface_high = 0xDCE0E8, .surface_highest = 0xCCD0DA,
        .outline = 0x8C8FA1, .outline_var = 0xBCC0CC,
        .text_primary = 0x4C4F69, .text_secondary = 0x5C5F77,
        .ok_fg = 0x266B1A, .ok_bg = 0xD8F0D2,
        .danger_fg = 0xFFFFFF, .danger_bg = 0xC01235, .err_fg = 0xB80E31, .focus = 0x1E56C4,
        .seeds = {
            { "Hijau", 0x40A02B, 0x266B1A, 0xFFFFFF, 0xCEEBD0, 0x143D0E },
            { "Biru",  0x1E66F5, 0x1E56C4, 0xFFFFFF, 0xCFE0FF, 0x0D2C6E },
            { "Ungu",  0x8839EF, 0x7232C8, 0xFFFFFF, 0xE4D4FF, 0x3A1173 },
            { "Amber", 0xDF8E1D, 0xA84B08, 0xFFFFFF, 0xFDE0C2, 0x4D2000 },
            { "Coral", 0xE64553, 0xB82848, 0xFFFFFF, 0xFFD4DE, 0x570B1E },
        },
    },
    [THEME_CTP_FRAPPE] = {
        .label = "Catppuccin Frappe",
        .sub   = "Pastel redup seimbang",
        .surface = 0x303446, .surface_low = 0x232634, .surface_card = 0x292C3C,
        .surface_high = 0x414559, .surface_highest = 0x51576D,
        .outline = 0x737994, .outline_var = 0x414559,
        .text_primary = 0xC6D0F5, .text_secondary = 0xB5BFE2,
        .ok_fg = 0xA6D189, .ok_bg = 0x2A3D29,
        .danger_fg = 0x23131A, .danger_bg = 0xE78284, .err_fg = 0xF2B8B5, .focus = 0x8CAAEE,
        .seeds = {
            { "Hijau", 0xA6D189, 0xA6D189, 0x1B2B18, 0x31452E, 0xD7F2C7 },
            { "Biru",  0x8CAAEE, 0x8CAAEE, 0x13203B, 0x2B3B5E, 0xD4E3FF },
            { "Ungu",  0xCA9EE6, 0xCA9EE6, 0x2B193B, 0x443259, 0xEEDBFF },
            { "Amber", 0xE5C890, 0xE5C890, 0x33270D, 0x4F4123, 0xFAEBCA },
            { "Coral", 0xEA999C, 0xEA999C, 0x3B1518, 0x542D31, 0xFFD9DB },
        },
    },
    [THEME_CTP_MACCHIATO] = {
        .label = "Catppuccin Macchiato",
        .sub   = "Pastel malam nyaman",
        .surface = 0x24273A, .surface_low = 0x181926, .surface_card = 0x1E2030,
        .surface_high = 0x363A4F, .surface_highest = 0x494D64,
        .outline = 0x6E738D, .outline_var = 0x363A4F,
        .text_primary = 0xCAD3F5, .text_secondary = 0xB8C0E0,
        .ok_fg = 0xA6DA95, .ok_bg = 0x223824,
        .danger_fg = 0x260E14, .danger_bg = 0xED8796, .err_fg = 0xF5B8BC, .focus = 0x8AADF4,
        .seeds = {
            { "Hijau", 0xA6DA95, 0xA6DA95, 0x152B14, 0x294228, 0xD8F5CE },
            { "Biru",  0x8AADF4, 0x8AADF4, 0x101E3D, 0x24365C, 0xD4E3FF },
            { "Ungu",  0xC6A0F6, 0xC6A0F6, 0x261542, 0x3D2B5C, 0xECDCFF },
            { "Amber", 0xEED49F, 0xEED49F, 0x33250B, 0x4D3E1F, 0xFFF0CF },
            { "Coral", 0xF0C6C6, 0xF0C6C6, 0x381919, 0x523131, 0xFFE5E5 },
        },
    },
    [THEME_CTP_MOCHA] = {
        .label = "Catppuccin Mocha",
        .sub   = "Pastel gelap kontras",
        .surface = 0x1E1E2E, .surface_low = 0x11111B, .surface_card = 0x181825,
        .surface_high = 0x313244, .surface_highest = 0x45475A,
        .outline = 0x6C7086, .outline_var = 0x313244,
        .text_primary = 0xCDD6F4, .text_secondary = 0xBAC2DE,
        .ok_fg = 0xA6E3A1, .ok_bg = 0x1E3622,
        .danger_fg = 0x290C16, .danger_bg = 0xF38BA8, .err_fg = 0xF3B8C6, .focus = 0x89B4FA,
        .seeds = {
            { "Hijau", 0xA6E3A1, 0xA6E3A1, 0x122B14, 0x234227, 0xD9FAD6 },
            { "Biru",  0x89B4FA, 0x89B4FA, 0x0E1E3D, 0x20355C, 0xD4E5FF },
            { "Ungu",  0xCBA6F7, 0xCBA6F7, 0x261442, 0x3A285C, 0xEFE0FF },
            { "Amber", 0xF9E2AF, 0xF9E2AF, 0x332609, 0x4F401C, 0xFFF4D6 },
            { "Coral", 0xF5C2E7, 0xF5C2E7, 0x38142F, 0x522B48, 0xFFE3F7 },
        },
    },
};

typedef struct {
    char time_str[8];
    char text[64];
} log_entry_t;

typedef struct {
    lv_obj_t *card;
    lv_obj_t *shape_img;
    lv_obj_t *icon_lbl;
    lv_obj_t *pill;
    lv_obj_t *pill_lbl;
    lv_obj_t *name_lbl;
    lv_obj_t *meta_lbl;
} dev_card_ui_t;

typedef struct {
    lv_obj_t *card;
    lv_obj_t *badge;
    lv_obj_t *badge_lbl;
    lv_obj_t *cpu_arc;
    lv_obj_t *cpu_lbl;
    lv_obj_t *cpu_cap_lbl;
    lv_obj_t *cpu_sub_lbl;
    lv_obj_t *ram_arc;
    lv_obj_t *ram_lbl;
    lv_obj_t *ram_cap_lbl;
    lv_obj_t *ram_free_lbl;
    lv_obj_t *disk_arc;
    lv_obj_t *disk_lbl;
    lv_obj_t *disk_cap_lbl;
    lv_obj_t *disk_free_lbl;
    lv_obj_t *temp_lbl;
    lv_obj_t *uptime_lbl;
} srv_card_ui_t;

static volatile sig_atomic_t g_running = 1;

static struct {
    bochix_prefs_t prefs;
    int active_tab;
    int room_filter;
    int room_count;
    char room_names[MAX_ROOMS][32];
    int active_scene_idx;
    int32_t hub_angle10;
    m3_shape_t selected_cat_shape;

    ha_snapshot_t ha_snap;
    uint32_t last_ha_gen;
    uint32_t last_cfg_ver;
    bool light_dragging;
    bool vol_dragging;

    log_entry_t logs[MAX_LOGS];
    int log_count;

    /* Real hardware info */
    int32_t fb_w;
    int32_t fb_h;
    char fb_path[64];
    char touch_path[64];
    char touch_name[128];
    char kbd_path[64];
    int32_t tap_count;

    /* Splash state */
    uint8_t *splash_buf;
    lv_image_dsc_t splash_dsc;
    lv_obj_t *splash_overlay;
    lv_obj_t *splash_bar;
    lv_timer_t *splash_timer;
    int splash_step;

    /* Shared styles */
    lv_style_t st_screen;
    lv_style_t st_rail;
    lv_style_t st_card;
    lv_style_t st_card_high;
    lv_style_t st_chip;
    lv_style_t st_title;
    lv_style_t st_heading;
    lv_style_t st_body;
    lv_style_t st_muted;
    lv_style_t st_btn;
    lv_style_t st_btn_primary;
    lv_style_t st_focus;

    lv_group_t *group;

    /* Chrome */
    lv_obj_t *rail_logo_shape;
    lv_obj_t *rail_logo_icon;
    lv_obj_t *nav_indicator;
    lv_obj_t *nav_btns[NUM_TABS];
    lv_obj_t *nav_icons[NUM_TABS];
    lv_obj_t *nav_lbls[NUM_TABS];
    lv_obj_t *page_title_lbl;
    lv_obj_t *clock_lbl;
    lv_obj_t *wifi_chip_btn;
    lv_obj_t *wifi_chip_lbl;
    lv_obj_t *tab_views[NUM_TABS];

    /* Tab 0: Beranda */
    lv_obj_t *scene_row;
    lv_obj_t *scene_btns[BX_MAX_SCENES];
    int scene_btn_count;
    lv_obj_t *home_dev_grid;
    dev_card_ui_t home_devs[BX_MAX_DEVICES];
    int home_dev_count;
    lv_obj_t *hub_shape;
    lv_obj_t *hub_icon_lbl;
    lv_obj_t *hub_clock_lbl;
    lv_obj_t *hub_date_lbl;
    lv_obj_t *hub_ntp_badge;
    lv_obj_t *hub_ntp_lbl;
    lv_obj_t *hub_weather_loc_lbl;
    lv_obj_t *hub_weather_temp_lbl;
    lv_obj_t *hub_weather_desc_lbl;
    lv_obj_t *hub_stat_active_lbl;
    lv_obj_t *hub_stat_watt_lbl;
    lv_obj_t *hub_stat_ha_lbl;
    lv_obj_t *bright_slider;
    lv_obj_t *bright_name_lbl;
    lv_obj_t *bright_val_lbl;
    lv_obj_t *vol_slider;
    lv_obj_t *vol_name_lbl;
    lv_obj_t *vol_val_lbl;
    lv_obj_t *slider_hint_lbl;
    lv_obj_t *sensor_shapes[4];
    lv_obj_t *sensor_val_lbls[4];
    lv_obj_t *sensor_name_lbls[4];
    lv_obj_t *sensor_sub_lbls[4];
    lv_obj_t *watt_chart;
    lv_chart_series_t *watt_ser;
    lv_obj_t *watt_now_lbl;
    lv_obj_t *watt_sub_lbl;
    lv_obj_t *log_rows[MAX_LOGS];
    lv_obj_t *log_text_lbls[MAX_LOGS];
    lv_obj_t *log_time_lbls[MAX_LOGS];

    /* Tab 1: Ruangan */
    lv_obj_t *room_filter_row;
    lv_obj_t *room_filter_btns[MAX_ROOMS];
    lv_obj_t *room_dev_grid;
    dev_card_ui_t room_devs[BX_MAX_DEVICES];
    int room_dev_count;

    /* Tab 2: Otomasi */
    lv_obj_t *auto_grid;
    lv_obj_t *auto_shapes[BX_MAX_AUTOS];
    lv_obj_t *auto_switches[BX_MAX_AUTOS];
    int auto_ui_count;

    /* Tab 3: Energi */
    lv_obj_t *en_watt_lbl;
    lv_obj_t *en_volt_lbl;
    lv_obj_t *en_amp_lbl;
    lv_obj_t *en_kwh_lbl;
    lv_obj_t *en_chart;
    lv_chart_series_t *en_ser;
    lv_obj_t *en_hint_lbl;

    /* Tab 4: Server, Kontrol PC & Media Player */
    lv_obj_t *pc_shape;
    lv_obj_t *pc_icon_lbl;
    lv_obj_t *pc_name_lbl;
    lv_obj_t *pc_sub_lbl;
    lv_obj_t *pc_badge;
    lv_obj_t *pc_badge_lbl;
    lv_obj_t *pc_actions_row;
    lv_obj_t *pc_shut_btn;
    lv_obj_t *pc_confirm_row;
    lv_obj_t *pc_confirm_yes_btn;
    lv_obj_t *pc_vol_slider;
    lv_obj_t *pc_vol_val_lbl;
    bool      pc_vol_dragging;
    lv_obj_t *media_shape;
    lv_obj_t *media_icon_lbl;
    lv_obj_t *media_title_lbl;
    lv_obj_t *media_artist_lbl;
    lv_obj_t *media_badge;
    lv_obj_t *media_badge_lbl;
    lv_obj_t *media_prog_bar;
    lv_obj_t *media_pos_lbl;
    lv_obj_t *media_dur_lbl;
    lv_obj_t *media_play_lbl;
    lv_obj_t *media_mute_lbl;
    lv_obj_t *srv_row;
    srv_card_ui_t srv_cards[BX_MAX_SERVERS];
    int srv_ui_count;

    /* Tab 4: Wi-Fi Manager */
    wifi_snapshot_t wifi_snap;
    uint32_t last_wifi_gen;
    bool wifi_was_connected;
    ntp_snapshot_t ntp_snap;
    uint32_t last_ntp_gen;
    char wifi_modal_ssid[65];
    bool wifi_modal_secured;
    bool wifi_pw_visible;
    lv_obj_t *wifi_status_shape;
    lv_obj_t *wifi_iface_lbl;
    lv_obj_t *wifi_state_lbl;
    lv_obj_t *wifi_ssid_lbl;
    lv_obj_t *wifi_ip_lbl;
    lv_obj_t *wifi_sig_lbl;
    lv_obj_t *wifi_err_lbl;
    lv_obj_t *wifi_diag_lbl;
    lv_obj_t *wifi_scan_btn;
    lv_obj_t *wifi_disc_btn;
    lv_obj_t *wifi_count_lbl;
    lv_obj_t *wifi_list_state_lbl;
    lv_obj_t *wifi_net_rows[WIFI_MAX_NETS];
    lv_obj_t *wifi_net_ssid_lbls[WIFI_MAX_NETS];
    lv_obj_t *wifi_net_meta_lbls[WIFI_MAX_NETS];
    lv_obj_t *wifi_net_badge[WIFI_MAX_NETS];
    lv_obj_t *wifi_net_badge_lbl[WIFI_MAX_NETS];

    /* Modal: Wi-Fi Password + On-Screen Keyboard */
    lv_obj_t *wifi_pw_modal;
    lv_obj_t *wifi_pw_title_lbl;
    lv_obj_t *wifi_pw_ta;
    lv_obj_t *wifi_pw_show_lbl;
    lv_obj_t *wifi_pw_err_lbl;
    lv_obj_t *wifi_kbd;

    /* Tab 5: Tema */
    lv_obj_t *theme_cards[THEME_COUNT];
    lv_obj_t *theme_dots[THEME_COUNT][3];
    lv_obj_t *seed_btns[NUM_SEEDS];
    lv_obj_t *seed_lbls[NUM_SEEDS];
    lv_obj_t *motion_btns[3];
    lv_obj_t *tema_prev_shape;
    lv_obj_t *tema_prev_title;
    lv_obj_t *tema_prev_pill;
    lv_obj_t *tema_prev_pill_lbl;

    /* Tab 6: Sistem */
    char bl_dir[96];
    char bl_name[48];
    int32_t bl_max;
    lv_obj_t *dimmer_overlay;
    lv_obj_t *sys_fb_lbl;
    lv_obj_t *sys_touch_lbl;
    lv_obj_t *sys_i2c_lbl;
    lv_obj_t *sys_up_lbl;
    lv_obj_t *sys_ntp_lbl;
    lv_obj_t *sys_mem_lbl;
    lv_obj_t *sys_storage_lbl;
    lv_obj_t *sys_tap_lbl;
    lv_obj_t *sys_bright_slider;
    lv_obj_t *sys_bright_lbl;
    lv_obj_t *sys_bright_mode_lbl;
    lv_obj_t *sys_dimmer_sw;
    lv_obj_t *sys_web_url_lbl;
    lv_obj_t *sys_ha_status_lbl;
    lv_obj_t *sys_weather_cfg_lbl;
    lv_obj_t *sys_oled_cfg_lbl;

    /* Tab 7: Install ke eMMC (hanya muncul saat boot dari USB, hilang saat sudah di eMMC) */
    bool            show_install_tab;
    emmc_snapshot_t emmc_snap;
    uint32_t        last_emmc_gen;
    int             emmc_creep_ticks;
    lv_obj_t *inst_shape;
    lv_obj_t *inst_icon_lbl;
    lv_obj_t *inst_badge;
    lv_obj_t *inst_badge_lbl;
    lv_obj_t *inst_src_lbl;
    lv_obj_t *inst_tgt_lbl;
    lv_obj_t *inst_warn_lbl;
    lv_obj_t *inst_start_btn;
    lv_obj_t *inst_confirm_box;
    lv_obj_t *inst_confirm_yes_btn;
    lv_obj_t *inst_done_box;
    lv_obj_t *inst_retry_btn;
    lv_obj_t *inst_bar;
    lv_obj_t *inst_pct_lbl;
    lv_obj_t *inst_step_lbl;
    lv_obj_t *inst_log_lbl;

    /* Modal: Power Menu */
    lv_obj_t *power_modal;
    lv_obj_t *power_actions_box;
    lv_obj_t *power_confirm_box;
    lv_obj_t *power_confirm_lbl;
    lv_obj_t *power_confirm_yes_btn;
    lv_obj_t *power_confirm_yes_lbl;
    lv_obj_t *power_shutdown_btn;
    int power_pending_action;

    /* Modal: 12-Shape Catalog */
    lv_obj_t *cat_modal;
    lv_obj_t *cat_cards[M3_SHAPE_COUNT];
    lv_obj_t *cat_shapes[M3_SHAPE_COUNT];
    lv_obj_t *cat_preview_shape;
    lv_obj_t *cat_preview_name;
    lv_obj_t *cat_preview_mem;

    /* Auto-OLED Standby */
    lv_obj_t *standby_overlay;
    lv_obj_t *standby_box;
    lv_obj_t *standby_clock_lbl;
    lv_obj_t *standby_date_lbl;
    lv_obj_t *standby_weather_lbl;
    int standby_drift_tick;

    /* Toast */
    lv_obj_t *toast_box;
    lv_obj_t *toast_lbl;
    lv_timer_t *toast_timer;
} g;

static const char *const TAB_NAMES[NUM_TABS] = {
    "Beranda", "Ruangan", "Otomasi", "Energi", "Server", "Wi-Fi", "Tema", "Sistem", "Install"
};
static const char *const TAB_TITLES[NUM_TABS] = {
    "BochiX",
    "Manajemen Ruangan",
    "Aturan Otomasi",
    "Pemantauan Energi",
    "Server & Kontrol PC",
    "Manajer Wi-Fi",
    "Tema & Tampilan",
    "Sistem & Konfigurasi",
    "Install BochiX ke eMMC"
};
static const char *const TAB_ICONS[NUM_TABS] = {
    LV_SYMBOL_HOME,
    LV_SYMBOL_LIST,
    LV_SYMBOL_CHARGE,
    LV_SYMBOL_BATTERY_FULL,
    LV_SYMBOL_DRIVE,
    LV_SYMBOL_WIFI,
    LV_SYMBOL_TINT,
    LV_SYMBOL_SETTINGS,
    LV_SYMBOL_DOWNLOAD
};
static const char *const DAY_NAMES_ID[7] = { "Minggu", "Senin", "Selasa", "Rabu", "Kamis", "Jumat", "Sabtu" };
static const char *const MON_NAMES_ID[12] = {
    "Jan", "Feb", "Mar", "Apr", "Mei", "Jun", "Jul", "Agu", "Sep", "Okt", "Nov", "Des"
};

static const theme_preset_t *thm(void)
{
    int t = (int)g.prefs.theme;
    if (t < 0 || t >= THEME_COUNT) t = 0;
    return &THEMES[t];
}

static const seed_colors_t *seed(void)
{
    int s = g.prefs.seed_idx;
    if (s < 0 || s >= NUM_SEEDS) s = 0;
    return &thm()->seeds[s];
}

static void on_signal(int sig) { (void)sig; g_running = 0; }

static uint32_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

static bool contains_ci(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !*needle) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nlen) return true;
    }
    return false;
}

static void get_local_ipv4(char *out, size_t sz)
{
    if (g.wifi_snap.state == WIFI_STATE_CONNECTED && g.wifi_snap.ip_addr[0]) {
        snprintf(out, sz, "%s", g.wifi_snap.ip_addr);
        return;
    }
    struct ifaddrs *ifaddr = NULL;
    char fallback[64] = "";
    if (getifaddrs(&ifaddr) == 0) {
        for (struct ifaddrs *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (ifa->ifa_flags & IFF_LOOPBACK) continue;
            char ip[INET_ADDRSTRLEN] = "";
            struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
            if (!inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof(ip))) continue;
            if (strncmp(ifa->ifa_name, "wlan", 4) == 0) {
                snprintf(out, sz, "%s", ip);
                freeifaddrs(ifaddr);
                return;
            }
            if (!fallback[0]) snprintf(fallback, sizeof(fallback), "%s", ip);
        }
        freeifaddrs(ifaddr);
    }
    if (fallback[0]) snprintf(out, sz, "%s", fallback);
    else snprintf(out, sz, "<ip-tablet>");
}

static const char *device_icon_sym(const char *type)
{
    if (!type) return LV_SYMBOL_POWER;
    if (strcmp(type, "light") == 0) return LV_SYMBOL_EYE_OPEN;
    if (strcmp(type, "fan") == 0)   return LV_SYMBOL_REFRESH;
    if (strcmp(type, "lock") == 0)  return LV_SYMBOL_OK;
    if (strcmp(type, "switch") == 0) return LV_SYMBOL_POWER;
    return LV_SYMBOL_CHARGE;
}

static int active_device_count(void)
{
    int cnt = 0;
    for (int i = 0; i < g.ha_snap.cfg.dev_count && i < BX_MAX_DEVICES; i++) {
        if (g.ha_snap.devs[i].valid && g.ha_snap.devs[i].on) cnt++;
    }
    return cnt;
}

static void format_now_hhmm(char *out, size_t sz)
{
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    snprintf(out, sz, "%02d:%02d", lt.tm_hour, lt.tm_min);
}

static void format_now_date_id(char *out, size_t sz)
{
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    int yr = lt.tm_year + 1900;
    if (yr < 2025) {
        snprintf(out, sz, "Jam belum sinkron (ketuk Sync Jam)");
        return;
    }
    int wd = (lt.tm_wday >= 0 && lt.tm_wday < 7) ? lt.tm_wday : 0;
    int mo = (lt.tm_mon >= 0 && lt.tm_mon < 12) ? lt.tm_mon : 0;
    snprintf(out, sz, "%s, %02d %s %d WIB", DAY_NAMES_ID[wd], lt.tm_mday, MON_NAMES_ID[mo], yr);
}

/* ==================== Forward Declarations ==================== */
static void apply_theme(void);
static void rebuild_dynamic_ui(void);
static void refresh_ha_ui(void);
static void refresh_home_hub(void);
static void refresh_standby_content(void);
static void refresh_install_ui(void);
static void refresh_server_tab(void);

/* ==================== Animations & Toast ==================== */

static void exec_set_y(void *var, int32_t val) { lv_obj_set_y((lv_obj_t *)var, val); }

static void anim_obj_y(lv_obj_t *obj, int32_t from, int32_t to, uint32_t bouncy_ms)
{
    uint32_t d = m3_motion_dur(g.prefs.motion, bouncy_ms);
    if (d == 0) {
        lv_obj_set_y(obj, to);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, exec_set_y);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, d);
    lv_anim_set_path_cb(&a, m3_motion_path(g.prefs.motion));
    lv_anim_start(&a);
}

static void toast_hide_cb(lv_timer_t *t)
{
    (void)t;
    if (g.toast_box) lv_obj_add_flag(g.toast_box, LV_OBJ_FLAG_HIDDEN);
    if (g.toast_timer) {
        lv_timer_delete(g.toast_timer);
        g.toast_timer = NULL;
    }
}

static void show_toast(const char *msg)
{
    if (!g.toast_box || !g.toast_lbl) return;
    lv_label_set_text(g.toast_lbl, msg);
    lv_obj_remove_flag(g.toast_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(g.toast_box);
    int32_t w = lv_obj_get_width(g.toast_box);
    int32_t x = g.fb_w - w - 22;
    if (x < 16) x = 16;
    lv_obj_set_x(g.toast_box, x);
    anim_obj_y(g.toast_box, g.fb_h + 10, g.fb_h - 66, 360);
    if (g.toast_timer) {
        lv_timer_reset(g.toast_timer);
    } else {
        g.toast_timer = lv_timer_create(toast_hide_cb, 2400, NULL);
    }
}

static void render_logs(void)
{
    for (int i = 0; i < MAX_LOGS; i++) {
        if (!g.log_rows[i]) continue;
        if (i < g.log_count) {
            lv_obj_remove_flag(g.log_rows[i], LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(g.log_text_lbls[i], g.logs[i].text);
            lv_label_set_text(g.log_time_lbls[i], g.logs[i].time_str);
            if (i == 0) {
                lv_obj_set_style_border_color(g.log_rows[i], lv_color_hex(seed()->primary), 0);
                lv_obj_set_style_border_width(g.log_rows[i], 1, 0);
            } else {
                lv_obj_set_style_border_width(g.log_rows[i], 0, 0);
            }
        } else {
            lv_obj_add_flag(g.log_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void add_log(const char *msg, bool with_toast)
{
    for (int i = MAX_LOGS - 1; i > 0; i--) g.logs[i] = g.logs[i - 1];
    format_now_hhmm(g.logs[0].time_str, sizeof(g.logs[0].time_str));
    snprintf(g.logs[0].text, sizeof(g.logs[0].text), "%s", msg);
    if (g.log_count < MAX_LOGS) g.log_count++;
    render_logs();
    if (with_toast) show_toast(msg);
}

/* ==================== Boot Splash (Ryo Yamada Retro 1366x768) ==================== */

static void dismiss_splash(void)
{
    if (g.splash_timer) {
        lv_timer_delete(g.splash_timer);
        g.splash_timer = NULL;
    }
    if (g.splash_overlay) {
        lv_obj_delete(g.splash_overlay);
        g.splash_overlay = NULL;
        g.splash_bar = NULL;
    }
    if (g.splash_buf) {
        free(g.splash_buf);
        g.splash_buf = NULL;
    }
}

static void on_splash_click(lv_event_t *e)
{
    (void)e;
    dismiss_splash();
}

static void on_splash_timer(lv_timer_t *t)
{
    (void)t;
    g.splash_step += 5;
    if (g.splash_bar) lv_bar_set_value(g.splash_bar, g.splash_step > 100 ? 100 : g.splash_step, LV_ANIM_OFF);
    if (g.splash_step >= 105) {
        dismiss_splash();
    }
}

static void show_bochix_splash(lv_obj_t *layer)
{
    size_t expected = (size_t)SPLASH_W * (size_t)SPLASH_H * 4U;
    FILE *f = fopen(SPLASH_PATH, "rb");
    if (!f) return;

    uint8_t *buf = (uint8_t *)malloc(expected);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t got = fread(buf, 1, expected, f);
    fclose(f);
    if (got != expected) {
        free(buf);
        return;
    }

    g.splash_buf = buf;
    memset(&g.splash_dsc, 0, sizeof(g.splash_dsc));
    g.splash_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g.splash_dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
    g.splash_dsc.header.w = SPLASH_W;
    g.splash_dsc.header.h = SPLASH_H;
    g.splash_dsc.header.stride = SPLASH_W * 4;
    g.splash_dsc.data_size = (uint32_t)expected;
    g.splash_dsc.data = g.splash_buf;

    g.splash_overlay = lv_obj_create(layer);
    lv_obj_remove_style_all(g.splash_overlay);
    lv_obj_set_size(g.splash_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(g.splash_overlay, lv_color_hex(0x0D1117), 0);
    lv_obj_set_style_bg_opa(g.splash_overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(g.splash_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g.splash_overlay, on_splash_click, LV_EVENT_CLICKED, NULL);

    lv_obj_t *img = lv_image_create(g.splash_overlay);
    lv_image_set_src(img, &g.splash_dsc);
    lv_obj_center(img);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar_box = lv_obj_create(g.splash_overlay);
    lv_obj_remove_style_all(bar_box);
    lv_obj_set_size(bar_box, 360, 44);
    lv_obj_align(bar_box, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_set_style_bg_color(bar_box, lv_color_hex(0x0D1117), 0);
    lv_obj_set_style_bg_opa(bar_box, LV_OPA_70, 0);
    lv_obj_set_style_radius(bar_box, 16, 0);
    lv_obj_set_style_pad_hor(bar_box, 16, 0);
    lv_obj_set_style_pad_ver(bar_box, 8, 0);
    lv_obj_set_flex_flow(bar_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(bar_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(bar_box, 6, 0);
    lv_obj_remove_flag(bar_box, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lbl = lv_label_create(bar_box);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xE6EDF3), 0);
    lv_label_set_text(lbl, "Memuat BochiX Smart Home OS...");

    g.splash_bar = lv_bar_create(bar_box);
    lv_obj_set_size(g.splash_bar, 320, 8);
    lv_bar_set_range(g.splash_bar, 0, 100);
    lv_bar_set_value(g.splash_bar, 10, LV_ANIM_OFF);
    lv_obj_set_style_radius(g.splash_bar, 4, LV_PART_MAIN);
    lv_obj_set_style_radius(g.splash_bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g.splash_bar, lv_color_hex(0x2D333B), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g.splash_bar, lv_color_hex(0x9AD9AC), LV_PART_INDICATOR);

    g.splash_step = 10;
    g.splash_timer = lv_timer_create(on_splash_timer, 110, NULL);
}

/* ==================== Dynamic Refresh Helpers ==================== */

static void refresh_device_ui(dev_card_ui_t *ui, int idx, bool bounce)
{
    if (!ui || !ui->card || idx < 0 || idx >= g.ha_snap.cfg.dev_count) return;
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    const bx_dev_cfg_t *dc = &g.ha_snap.cfg.devices[idx];
    const bx_dev_state_t *ds = &g.ha_snap.devs[idx];
    bool on = ds->valid && ds->on;

    lv_obj_set_style_bg_color(ui->card, lv_color_hex(on ? sf->surface_high : sf->surface_card), 0);
    lv_obj_set_style_border_color(ui->card, lv_color_hex(on ? sd->primary : sf->outline_var), 0);
    lv_obj_set_style_border_width(ui->card, on ? 2 : 1, 0);

    m3_shape_set(ui->shape_img, on ? dc->shape_on : dc->shape_off, false,
                 on ? sd->primary : sf->surface_highest);
    lv_obj_set_style_text_color(ui->icon_lbl, lv_color_hex(on ? sd->on_primary : sf->text_secondary), 0);

    lv_obj_set_style_bg_color(ui->pill, lv_color_hex(on ? sd->primary : sf->surface_highest), 0);
    lv_obj_set_style_text_color(ui->pill_lbl, lv_color_hex(on ? sd->on_primary : sf->text_secondary), 0);
    if (!ds->valid) lv_label_set_text(ui->pill_lbl, "...");
    else if (strcmp(dc->type, "lock") == 0) lv_label_set_text(ui->pill_lbl, on ? "KUNCI" : "BUKA");
    else lv_label_set_text(ui->pill_lbl, on ? "ON" : "OFF");

    char meta[80];
    if (!ds->valid) {
        snprintf(meta, sizeof(meta), "%s  |  Menunggu HA", dc->room[0] ? dc->room : "Rumah");
    } else if (strcmp(dc->type, "light") == 0 && on && ds->brightness_pct > 0) {
        snprintf(meta, sizeof(meta), "%s  |  %d%%", dc->room[0] ? dc->room : "Rumah", ds->brightness_pct);
    } else {
        snprintf(meta, sizeof(meta), "%s  |  %s", dc->room[0] ? dc->room : "Rumah", on ? "Aktif" : "Siaga");
    }
    lv_label_set_text(ui->meta_lbl, meta);

    if (bounce) {
        m3_anim_bounce_scale(ui->shape_img, 200, g.prefs.motion, 380);
    } else {
        lv_image_set_scale(ui->shape_img, 200);
    }
}

static void refresh_connected_group(lv_obj_t **btns, int count, int active_idx)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    for (int i = 0; i < count; i++) {
        if (!btns[i]) continue;
        bool act = (i == active_idx);
        lv_obj_set_flex_grow(btns[i], act ? 14 : 10);
        lv_obj_set_style_radius(btns[i], act ? 22 : 12, 0);
        lv_obj_set_style_bg_color(btns[i], lv_color_hex(act ? sd->primary : sf->surface_high), 0);
        lv_obj_set_style_text_color(btns[i], lv_color_hex(act ? sd->on_primary : sf->text_primary), 0);
        lv_obj_set_style_border_color(btns[i], lv_color_hex(act ? sd->primary : sf->outline_var), 0);
    }
}

static void refresh_home_hub(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    if (!g.hub_clock_lbl) return;

    char hhmm[16], dstr[64], buf[128];
    format_now_hhmm(hhmm, sizeof(hhmm));
    format_now_date_id(dstr, sizeof(dstr));
    lv_label_set_text(g.hub_clock_lbl, hhmm);
    lv_label_set_text(g.hub_date_lbl, dstr);

    bool synced = g.ntp_snap.synced_once;
    lv_obj_set_style_bg_color(g.hub_ntp_badge, lv_color_hex(synced ? sf->ok_bg : sf->surface_high), 0);
    lv_obj_set_style_text_color(g.hub_ntp_lbl, lv_color_hex(synced ? sf->ok_fg : sf->text_secondary), 0);
    lv_label_set_text(g.hub_ntp_lbl,
                      g.ntp_snap.state == NTP_STATE_SYNCING ? "Sync..." : (synced ? "NTP WIB" : "Lokal"));

    m3_shape_recolor(g.hub_shape, sd->primary_container);
    if (g.hub_icon_lbl) lv_obj_set_style_text_color(g.hub_icon_lbl, lv_color_hex(sd->on_primary_container), 0);
    lv_obj_set_style_text_color(g.hub_clock_lbl, lv_color_hex(sf->text_primary), 0);

    /* Weather Haurpanggung, Garut */
    const bx_weather_t *wt = &g.ha_snap.weather;
    lv_label_set_text(g.hub_weather_loc_lbl, wt->location[0] ? wt->location : g.ha_snap.cfg.weather_name);
    if (wt->valid) {
        snprintf(buf, sizeof(buf), "%.1f C", wt->temp_c);
        lv_label_set_text(g.hub_weather_temp_lbl, buf);
        snprintf(buf, sizeof(buf), "%s  |  Lembap %d%%  |  %.0f km/j",
                 wt->cond_text, wt->humidity, wt->wind_kmh);
        lv_label_set_text(g.hub_weather_desc_lbl, buf);
    } else if (wt->loading) {
        lv_label_set_text(g.hub_weather_temp_lbl, "--.- C");
        lv_label_set_text(g.hub_weather_desc_lbl, "Memuat cuaca...");
    } else {
        lv_label_set_text(g.hub_weather_temp_lbl, "--.- C");
        lv_label_set_text(g.hub_weather_desc_lbl, wt->err_msg[0] ? wt->err_msg : "Menunggu jaringan");
    }
    lv_obj_set_style_text_color(g.hub_weather_temp_lbl, lv_color_hex(sd->primary), 0);

    /* 3 real home status pills */
    if (g.ha_snap.cfg.dev_count > 0) {
        snprintf(buf, sizeof(buf), "%d / %d aktif", active_device_count(), g.ha_snap.cfg.dev_count);
    } else {
        snprintf(buf, sizeof(buf), "0 perangkat");
    }
    lv_label_set_text(g.hub_stat_active_lbl, buf);

    if (g.ha_snap.pzem.has_power) {
        snprintf(buf, sizeof(buf), "%.0f W", g.ha_snap.pzem.power_w);
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    lv_label_set_text(g.hub_stat_watt_lbl, buf);

    if (g.ha_snap.ha_state == HA_STATE_CONNECTED) snprintf(buf, sizeof(buf), "Terhubung");
    else if (g.ha_snap.ha_state == HA_STATE_CONNECTING) snprintf(buf, sizeof(buf), "Menyambung");
    else if (g.ha_snap.ha_state == HA_STATE_ERROR) snprintf(buf, sizeof(buf), "Error HA");
    else snprintf(buf, sizeof(buf), "Siap Diatur");
    lv_label_set_text(g.hub_stat_ha_lbl, buf);

    if (g.sys_ntp_lbl) {
        snprintf(buf, sizeof(buf), "Sinkronisasi Jam: %s", g.ntp_snap.status_msg);
        lv_label_set_text(g.sys_ntp_lbl, buf);
    }
}

static void refresh_standby_content(void)
{
    if (!g.standby_clock_lbl) return;
    char hhmm[16], dstr[64], wbuf[96];
    format_now_hhmm(hhmm, sizeof(hhmm));
    format_now_date_id(dstr, sizeof(dstr));
    lv_label_set_text(g.standby_clock_lbl, hhmm);
    if (g.standby_date_lbl) lv_label_set_text(g.standby_date_lbl, dstr);
    if (g.standby_weather_lbl) {
        if (g.ha_snap.weather.valid) {
            snprintf(wbuf, sizeof(wbuf), "%s  |  %.1f C  |  %s",
                     g.ha_snap.weather.location, g.ha_snap.weather.temp_c, g.ha_snap.weather.cond_text);
        } else {
            snprintf(wbuf, sizeof(wbuf), "BochiX Mode OLED  |  Ketuk layar untuk bangun");
        }
        lv_label_set_text(g.standby_weather_lbl, wbuf);
    }
}

static void refresh_ha_ui(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    const bochix_config_t *c = &g.ha_snap.cfg;
    char buf[256];

    /* Devices */
    for (int i = 0; i < g.home_dev_count && i < c->dev_count; i++) {
        refresh_device_ui(&g.home_devs[i], i, false);
    }
    for (int i = 0; i < g.room_dev_count && i < c->dev_count; i++) {
        refresh_device_ui(&g.room_devs[i], i, false);
    }

    /* Automations */
    for (int i = 0; i < g.auto_ui_count && i < c->auto_count; i++) {
        bool on = g.ha_snap.autos[i].valid && g.ha_snap.autos[i].on;
        if (g.auto_switches[i]) {
            if (on) lv_obj_add_state(g.auto_switches[i], LV_STATE_CHECKED);
            else lv_obj_remove_state(g.auto_switches[i], LV_STATE_CHECKED);
        }
        if (g.auto_shapes[i]) {
            m3_shape_set(g.auto_shapes[i], on ? c->autos[i].shape : M3_SHAPE_CIRCLE, false,
                         on ? sd->primary_container : sf->surface_highest);
        }
    }

    /* Sliders: Bardi Light & PC Volume */
    if (g.bright_name_lbl) {
        lv_label_set_text(g.bright_name_lbl, c->light_slider_name[0] ? c->light_slider_name : "Lampu Bardi");
    }
    if (g.vol_name_lbl) {
        lv_label_set_text(g.vol_name_lbl, c->vol_slider_name[0] ? c->vol_slider_name : "Volume PC");
    }
    if (!g.light_dragging && g.bright_slider && g.bright_val_lbl) {
        if (g.ha_snap.light_slider_valid) {
            lv_slider_set_value(g.bright_slider, g.ha_snap.light_slider_pct, LV_ANIM_OFF);
            snprintf(buf, sizeof(buf), "%d%%", g.ha_snap.light_slider_pct);
            lv_label_set_text(g.bright_val_lbl, buf);
        } else if (!c->light_slider_entity[0]) {
            lv_label_set_text(g.bright_val_lbl, "-");
        }
    }
    if (!g.vol_dragging && g.vol_slider && g.vol_val_lbl) {
        if (g.ha_snap.vol_slider_valid) {
            lv_slider_set_value(g.vol_slider, g.ha_snap.vol_slider_pct, LV_ANIM_OFF);
            snprintf(buf, sizeof(buf), "%d%%", g.ha_snap.vol_slider_pct);
            lv_label_set_text(g.vol_val_lbl, buf);
        } else if (!c->vol_slider_entity[0]) {
            lv_label_set_text(g.vol_val_lbl, "-");
        }
    }
    if (g.slider_hint_lbl) {
        if (!c->light_slider_entity[0] && !c->vol_slider_entity[0]) {
            char ip[64];
            get_local_ipv4(ip, sizeof(ip));
            snprintf(buf, sizeof(buf), "Atur entity Lampu Bardi & Volume PC di http://%s:8080", ip);
            lv_label_set_text(g.slider_hint_lbl, buf);
            lv_obj_remove_flag(g.slider_hint_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g.slider_hint_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* 4 Sensor tiles on Beranda */
    static const m3_shape_t def_sh[4] = {
        M3_SHAPE_COOKIE9, M3_SHAPE_ARCH, M3_SHAPE_CLOVER4, M3_SHAPE_SOFT_BURST
    };
    for (int i = 0; i < 4; i++) {
        if (!g.sensor_shapes[i]) continue;
        if (i < c->sensor_count) {
            m3_shape_set(g.sensor_shapes[i], c->sensors[i].shape, false, sd->primary_container);
            lv_label_set_text(g.sensor_name_lbls[i], c->sensors[i].name);
            if (g.ha_snap.sensors[i].valid) {
                snprintf(buf, sizeof(buf), "%s", g.ha_snap.sensors[i].value_str);
                lv_label_set_text(g.sensor_val_lbls[i], buf);
                lv_label_set_text(g.sensor_sub_lbls[i], c->sensors[i].unit[0] ? c->sensors[i].unit : "Live");
            } else {
                lv_label_set_text(g.sensor_val_lbls[i], "-");
                lv_label_set_text(g.sensor_sub_lbls[i], c->sensors[i].unit[0] ? c->sensors[i].unit : "Menunggu");
            }
        } else {
            /* Default fallback to real PZEM telemetry if custom sensors not filled */
            m3_shape_set(g.sensor_shapes[i], def_sh[i], false, sd->primary_container);
            if (i == 0) {
                lv_label_set_text(g.sensor_name_lbls[i], "Daya");
                lv_label_set_text(g.sensor_sub_lbls[i], "Watt");
                if (g.ha_snap.pzem.has_power) snprintf(buf, sizeof(buf), "%.0f", g.ha_snap.pzem.power_w);
                else snprintf(buf, sizeof(buf), "-");
                lv_label_set_text(g.sensor_val_lbls[i], buf);
            } else if (i == 1) {
                lv_label_set_text(g.sensor_name_lbls[i], "Tegangan");
                lv_label_set_text(g.sensor_sub_lbls[i], "Volt");
                if (g.ha_snap.pzem.has_voltage) snprintf(buf, sizeof(buf), "%.0f", g.ha_snap.pzem.voltage_v);
                else snprintf(buf, sizeof(buf), "-");
                lv_label_set_text(g.sensor_val_lbls[i], buf);
            } else if (i == 2) {
                lv_label_set_text(g.sensor_name_lbls[i], "Arus");
                lv_label_set_text(g.sensor_sub_lbls[i], "Ampere");
                if (g.ha_snap.pzem.has_current) snprintf(buf, sizeof(buf), "%.1f", g.ha_snap.pzem.current_a);
                else snprintf(buf, sizeof(buf), "-");
                lv_label_set_text(g.sensor_val_lbls[i], buf);
            } else {
                lv_label_set_text(g.sensor_name_lbls[i], "Energi");
                lv_label_set_text(g.sensor_sub_lbls[i], "kWh");
                if (g.ha_snap.pzem.has_energy) snprintf(buf, sizeof(buf), "%.1f", g.ha_snap.pzem.energy_kwh);
                else snprintf(buf, sizeof(buf), "-");
                lv_label_set_text(g.sensor_val_lbls[i], buf);
            }
        }
    }

    /* Power Usage Curve (Watt) on Beranda + Energi Tab */
    int32_t ymax = 100;
    for (int i = 0; i < BX_WATT_HIST_LEN; i++) {
        if (g.ha_snap.pzem.watt_hist[i] > ymax) ymax = g.ha_snap.pzem.watt_hist[i];
    }
    ymax = ((ymax + 49) / 50) * 50;
    if (ymax < 100) ymax = 100;

    if (g.watt_chart && g.watt_ser) {
        lv_chart_set_range(g.watt_chart, LV_CHART_AXIS_PRIMARY_Y, 0, ymax);
        for (int i = 0; i < BX_WATT_HIST_LEN; i++) {
            lv_chart_set_value_by_id(g.watt_chart, g.watt_ser, (uint32_t)i, g.ha_snap.pzem.watt_hist[i]);
        }
        lv_chart_refresh(g.watt_chart);
    }
    if (g.watt_now_lbl && g.watt_sub_lbl) {
        if (g.ha_snap.pzem.has_power) {
            snprintf(buf, sizeof(buf), "%.0f W", g.ha_snap.pzem.power_w);
            lv_label_set_text(g.watt_now_lbl, buf);
            snprintf(buf, sizeof(buf), "Puncak: %d W", (int)g.ha_snap.pzem.watt_peak);
            lv_label_set_text(g.watt_sub_lbl, buf);
        } else if (c->pzem_power_entity[0]) {
            lv_label_set_text(g.watt_now_lbl, "-- W");
            lv_label_set_text(g.watt_sub_lbl, "Menunggu data PZEM...");
        } else {
            lv_label_set_text(g.watt_now_lbl, "-");
            lv_label_set_text(g.watt_sub_lbl, "Atur sensor PZEM di :8080");
        }
        lv_obj_set_style_text_color(g.watt_now_lbl, lv_color_hex(sd->primary), 0);
    }

    /* Tab Energi */
    if (g.en_watt_lbl) {
        if (g.ha_snap.pzem.has_power) snprintf(buf, sizeof(buf), "%.1f W", g.ha_snap.pzem.power_w);
        else snprintf(buf, sizeof(buf), "-");
        lv_label_set_text(g.en_watt_lbl, buf);
        lv_obj_set_style_text_color(g.en_watt_lbl, lv_color_hex(sd->primary), 0);

        if (g.ha_snap.pzem.has_voltage) snprintf(buf, sizeof(buf), "%.1f V", g.ha_snap.pzem.voltage_v);
        else snprintf(buf, sizeof(buf), "-");
        lv_label_set_text(g.en_volt_lbl, buf);

        if (g.ha_snap.pzem.has_current) snprintf(buf, sizeof(buf), "%.2f A", g.ha_snap.pzem.current_a);
        else snprintf(buf, sizeof(buf), "-");
        lv_label_set_text(g.en_amp_lbl, buf);

        if (g.ha_snap.pzem.has_energy) snprintf(buf, sizeof(buf), "%.2f kWh", g.ha_snap.pzem.energy_kwh);
        else snprintf(buf, sizeof(buf), "-");
        lv_label_set_text(g.en_kwh_lbl, buf);

        lv_chart_set_range(g.en_chart, LV_CHART_AXIS_PRIMARY_Y, 0, ymax);
        for (int i = 0; i < BX_WATT_HIST_LEN; i++) {
            lv_chart_set_value_by_id(g.en_chart, g.en_ser, (uint32_t)i, g.ha_snap.pzem.watt_hist[i]);
        }
        lv_chart_refresh(g.en_chart);

        if (!c->pzem_power_entity[0]) {
            char ip[64];
            get_local_ipv4(ip, sizeof(ip));
            snprintf(buf, sizeof(buf), "Sensor PZEM-004T belum diisi. Buka http://%s:8080 untuk mengatur entity Watt/Volt/Ampere/kWh.", ip);
            lv_label_set_text(g.en_hint_lbl, buf);
        } else {
            snprintf(buf, sizeof(buf), "Entity PZEM: %.48s  |  %d sampel (puncak %d W)",
                     c->pzem_power_entity, g.ha_snap.pzem.hist_count, (int)g.ha_snap.pzem.watt_peak);
            lv_label_set_text(g.en_hint_lbl, buf);
        }
    }

    /* Tab Sistem HA & Web info */
    if (g.sys_web_url_lbl) {
        char ip[64];
        get_local_ipv4(ip, sizeof(ip));
        snprintf(buf, sizeof(buf), "http://%s:8080", ip);
        lv_label_set_text(g.sys_web_url_lbl, buf);
        lv_obj_set_style_text_color(g.sys_web_url_lbl, lv_color_hex(sd->primary), 0);
    }
    if (g.sys_ha_status_lbl) {
        snprintf(buf, sizeof(buf), "Home Assistant: %s", g.ha_snap.ha_msg[0] ? g.ha_snap.ha_msg : "Belum dikonfigurasi");
        lv_label_set_text(g.sys_ha_status_lbl, buf);
    }
    if (g.sys_weather_cfg_lbl) {
        snprintf(buf, sizeof(buf), "Cuaca: %s (%.4f, %.4f)",
                 c->weather_name, c->weather_lat, c->weather_lon);
        lv_label_set_text(g.sys_weather_cfg_lbl, buf);
    }
    if (g.sys_oled_cfg_lbl) {
        if (c->idle_oled_min > 0) snprintf(buf, sizeof(buf), "Auto-OLED Standby: %d menit tidak aktif", c->idle_oled_min);
        else snprintf(buf, sizeof(buf), "Auto-OLED Standby: Nonaktif");
        lv_label_set_text(g.sys_oled_cfg_lbl, buf);
    }

    refresh_home_hub();
    refresh_standby_content();
    refresh_server_tab();
}

static void read_sys_line(const char *path, char *out, size_t sz)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(out, sz, "n/a"); return; }
    if (!fgets(out, (int)sz, f)) snprintf(out, sz, "empty");
    else {
        size_t n = strlen(out);
        while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) out[--n] = '\0';
    }
    fclose(f);
}

static void refresh_system_telemetry(void)
{
    if (!g.sys_i2c_lbl) return;
    char buf[128], tmp[32];
    read_sys_line("/sys/bus/platform/devices/INT33B1:00/power/control", tmp, sizeof(tmp));
    snprintf(buf, sizeof(buf), "I2C0 (INT33B1:00): polling | PM=%s", tmp);
    lv_label_set_text(g.sys_i2c_lbl, buf);

    FILE *fu = fopen("/proc/uptime", "r");
    if (fu) {
        double up = 0.0;
        if (fscanf(fu, "%lf", &up) == 1) {
            unsigned long s = (unsigned long)up;
            snprintf(buf, sizeof(buf), "Uptime Linux: %02lu:%02lu:%02lu", s / 3600UL, (s % 3600UL) / 60UL, s % 60UL);
            lv_label_set_text(g.sys_up_lbl, buf);
        }
        fclose(fu);
    }

    FILE *fm = fopen("/proc/meminfo", "r");
    if (fm) {
        long tot = 0, avail = 0;
        char ln[128];
        while (fgets(ln, sizeof(ln), fm)) {
            if (strncmp(ln, "MemTotal:", 9) == 0) sscanf(ln + 9, "%ld", &tot);
            else if (strncmp(ln, "MemAvailable:", 13) == 0) sscanf(ln + 13, "%ld", &avail);
        }
        fclose(fm);
        if (tot > 0) {
            snprintf(buf, sizeof(buf), "RAM Terpakai: %ld MB / %ld MB", (tot - avail) / 1024, tot / 1024);
            lv_label_set_text(g.sys_mem_lbl, buf);
        }
    }

    if (g.sys_storage_lbl) {
        if (g.emmc_snap.booted_from_emmc) {
            snprintf(buf, sizeof(buf), "Storage: eMMC Internal (%s)", g.emmc_snap.root_dev);
        } else if (g.emmc_snap.emmc_present) {
            snprintf(buf, sizeof(buf), "Storage: USB Live (buka tab Install untuk pasang ke eMMC)");
        } else {
            snprintf(buf, sizeof(buf), "Storage: USB (%s)", g.emmc_snap.root_dev);
        }
        lv_label_set_text(g.sys_storage_lbl, buf);
    }

    snprintf(buf, sizeof(buf), "Sentuhan Sesi Ini: %d tap", (int)g.tap_count);
    lv_label_set_text(g.sys_tap_lbl, buf);

    if (g.sys_web_url_lbl) {
        char ip[64];
        get_local_ipv4(ip, sizeof(ip));
        snprintf(buf, sizeof(buf), "http://%s:8080", ip);
        lv_label_set_text(g.sys_web_url_lbl, buf);
    }
}

static void refresh_rooms_filter(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    for (int i = 0; i < g.room_count; i++) {
        if (!g.room_filter_btns[i]) continue;
        bool act = (i == g.room_filter);
        lv_obj_set_style_bg_color(g.room_filter_btns[i], lv_color_hex(act ? sd->primary_container : sf->surface_card), 0);
        lv_obj_set_style_text_color(g.room_filter_btns[i], lv_color_hex(act ? sd->on_primary_container : sf->text_secondary), 0);
        lv_obj_set_style_border_color(g.room_filter_btns[i], lv_color_hex(act ? sd->primary : sf->outline_var), 0);
    }
    for (int i = 0; i < g.room_dev_count && i < g.ha_snap.cfg.dev_count; i++) {
        if (!g.room_devs[i].card) continue;
        bool show = (g.room_filter == 0) ||
                    (strcmp(g.ha_snap.cfg.devices[i].room, g.room_names[g.room_filter]) == 0);
        if (show) lv_obj_remove_flag(g.room_devs[i].card, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g.room_devs[i].card, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_catalog_selection(bool bounce)
{
    if (!g.cat_preview_shape) return;
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    for (int i = 0; i < M3_SHAPE_COUNT; i++) {
        bool sel = ((m3_shape_t)i == g.selected_cat_shape);
        lv_obj_set_style_bg_color(g.cat_cards[i], lv_color_hex(sel ? sd->primary_container : sf->surface_high), 0);
        lv_obj_set_style_border_color(g.cat_cards[i], lv_color_hex(sel ? sd->primary : sf->outline_var), 0);
        m3_shape_recolor(g.cat_shapes[i], sel ? sd->on_primary_container : sd->primary);
    }
    m3_shape_set(g.cat_preview_shape, g.selected_cat_shape, true, sd->primary);
    lv_label_set_text(g.cat_preview_name, m3_shape_name(g.selected_cat_shape));
    lv_label_set_text(g.cat_preview_mem, m3_shape_mem_note(g.selected_cat_shape));
    if (bounce) {
        int32_t base = (m3_shape_get_dsc(g.selected_cat_shape, true)->header.w == 168) ? 240 : 512;
        m3_anim_bounce_scale(g.cat_preview_shape, base, g.prefs.motion, 420);
        m3_anim_spin_delta(g.cat_preview_shape, -240, 0, g.prefs.motion, 420);
    }
}

static void refresh_tema_tab(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();

    for (int i = 0; i < THEME_COUNT; i++) {
        if (!g.theme_cards[i]) continue;
        bool sel = ((bochix_theme_t)i == g.prefs.theme);
        lv_obj_set_style_border_color(g.theme_cards[i], lv_color_hex(sel ? sd->primary : sf->outline_var), 0);
        lv_obj_set_style_border_width(g.theme_cards[i], sel ? 3 : 1, 0);
        lv_obj_set_style_bg_color(g.theme_cards[i], lv_color_hex(sel ? sd->primary_container : sf->surface_high), 0);
    }

    for (int i = 0; i < NUM_SEEDS; i++) {
        if (!g.seed_btns[i]) continue;
        bool sel = (i == g.prefs.seed_idx);
        lv_obj_set_style_bg_color(g.seed_btns[i], lv_color_hex(sf->seeds[i].swatch), 0);
        lv_obj_set_style_border_color(g.seed_btns[i], lv_color_hex(sel ? sf->text_primary : sf->outline_var), 0);
        lv_obj_set_style_border_width(g.seed_btns[i], sel ? 3 : 1, 0);
    }

    refresh_connected_group(g.motion_btns, 3, (int)g.prefs.motion);

    if (g.tema_prev_shape) {
        m3_shape_recolor(g.tema_prev_shape, sd->primary);
        lv_label_set_text(g.tema_prev_title, sf->label);
        lv_obj_set_style_bg_color(g.tema_prev_pill, lv_color_hex(sd->primary_container), 0);
        lv_obj_set_style_text_color(g.tema_prev_pill_lbl, lv_color_hex(sd->on_primary_container), 0);
        char pbuf[48];
        const char *mnames[3] = { "Bouncy", "Standar", "Minimal" };
        snprintf(pbuf, sizeof(pbuf), "%s  |  %s", sd->name, mnames[g.prefs.motion]);
        lv_label_set_text(g.tema_prev_pill_lbl, pbuf);
    }
}

static void apply_theme(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();

    lv_style_set_bg_color(&g.st_screen, lv_color_hex(sf->surface));
    lv_style_set_text_color(&g.st_screen, lv_color_hex(sf->text_primary));

    lv_style_set_bg_color(&g.st_rail, lv_color_hex(sf->surface_low));
    lv_style_set_border_color(&g.st_rail, lv_color_hex(sf->outline_var));

    lv_style_set_bg_color(&g.st_card, lv_color_hex(sf->surface_card));
    lv_style_set_border_color(&g.st_card, lv_color_hex(sf->outline_var));

    lv_style_set_bg_color(&g.st_card_high, lv_color_hex(sf->surface_high));
    lv_style_set_border_color(&g.st_card_high, lv_color_hex(sf->outline_var));

    lv_style_set_bg_color(&g.st_chip, lv_color_hex(sf->surface_card));
    lv_style_set_border_color(&g.st_chip, lv_color_hex(sf->outline_var));
    lv_style_set_text_color(&g.st_chip, lv_color_hex(sf->text_primary));

    lv_style_set_text_color(&g.st_title, lv_color_hex(sf->text_primary));
    lv_style_set_text_color(&g.st_heading, lv_color_hex(sf->text_primary));
    lv_style_set_text_color(&g.st_body, lv_color_hex(sf->text_primary));
    lv_style_set_text_color(&g.st_muted, lv_color_hex(sf->text_secondary));

    lv_style_set_bg_color(&g.st_btn, lv_color_hex(sf->surface_high));
    lv_style_set_border_color(&g.st_btn, lv_color_hex(sf->outline_var));
    lv_style_set_text_color(&g.st_btn, lv_color_hex(sf->text_primary));

    lv_style_set_bg_color(&g.st_btn_primary, lv_color_hex(sd->primary));
    lv_style_set_border_color(&g.st_btn_primary, lv_color_hex(sd->primary));
    lv_style_set_text_color(&g.st_btn_primary, lv_color_hex(sd->on_primary));

    lv_style_set_outline_color(&g.st_focus, lv_color_hex(sf->focus));

    m3_shape_recolor(g.rail_logo_shape, sd->primary_container);
    lv_obj_set_style_text_color(g.rail_logo_icon, lv_color_hex(sd->on_primary_container), 0);

    lv_obj_set_style_bg_color(g.nav_indicator, lv_color_hex(sd->primary_container), 0);
    lv_obj_set_style_border_color(g.nav_indicator, lv_color_hex(sd->primary), 0);

    for (int i = 0; i < NUM_TABS; i++) {
        if (!g.nav_icons[i] || !g.nav_lbls[i]) continue;
        bool act = (i == g.active_tab);
        lv_obj_set_style_text_color(g.nav_icons[i], lv_color_hex(act ? sd->on_primary_container : sf->text_secondary), 0);
        lv_obj_set_style_text_color(g.nav_lbls[i], lv_color_hex(act ? sf->text_primary : sf->text_secondary), 0);
    }

    refresh_connected_group(g.scene_btns, g.scene_btn_count, g.active_scene_idx);
    refresh_rooms_filter();

    for (int i = 0; i < 4; i++) {
        if (g.sensor_shapes[i]) m3_shape_recolor(g.sensor_shapes[i], sd->primary_container);
        if (g.sensor_val_lbls[i]) lv_obj_set_style_text_color(g.sensor_val_lbls[i], lv_color_hex(sd->on_primary_container), 0);
    }

    lv_obj_t *sls[4] = { g.bright_slider, g.vol_slider, g.sys_bright_slider, g.pc_vol_slider };
    for (int i = 0; i < 4; i++) {
        if (!sls[i]) continue;
        lv_obj_set_style_bg_color(sls[i], lv_color_hex(sf->surface_highest), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sls[i], lv_color_hex(sd->primary), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sls[i], lv_color_hex(sd->primary), LV_PART_KNOB);
    }
    if (g.media_prog_bar) {
        lv_obj_set_style_bg_color(g.media_prog_bar, lv_color_hex(sf->surface_highest), LV_PART_MAIN);
        lv_obj_set_style_bg_color(g.media_prog_bar, lv_color_hex(sd->primary), LV_PART_INDICATOR);
    }
    if (g.sys_dimmer_sw) {
        lv_obj_set_style_bg_color(g.sys_dimmer_sw, lv_color_hex(sf->surface_highest), LV_PART_MAIN);
        lv_obj_set_style_bg_color(g.sys_dimmer_sw, lv_color_hex(sd->primary), LV_PART_INDICATOR | LV_STATE_CHECKED);
    }
    for (int i = 0; i < g.auto_ui_count; i++) {
        if (!g.auto_switches[i]) continue;
        lv_obj_set_style_bg_color(g.auto_switches[i], lv_color_hex(sf->surface_highest), LV_PART_MAIN);
        lv_obj_set_style_bg_color(g.auto_switches[i], lv_color_hex(sd->primary), LV_PART_INDICATOR | LV_STATE_CHECKED);
    }

    if (g.wifi_err_lbl) lv_obj_set_style_text_color(g.wifi_err_lbl, lv_color_hex(sf->err_fg), 0);
    if (g.wifi_pw_err_lbl) lv_obj_set_style_text_color(g.wifi_pw_err_lbl, lv_color_hex(sf->err_fg), 0);
    if (g.wifi_pw_ta) {
        lv_obj_set_style_bg_color(g.wifi_pw_ta, lv_color_hex(sf->surface_high), 0);
        lv_obj_set_style_border_color(g.wifi_pw_ta, lv_color_hex(sd->primary), 0);
        lv_obj_set_style_text_color(g.wifi_pw_ta, lv_color_hex(sf->text_primary), 0);
        lv_obj_set_style_text_color(g.wifi_pw_ta, lv_color_hex(sf->text_secondary), LV_PART_TEXTAREA_PLACEHOLDER);
    }
    if (g.wifi_kbd) {
        lv_obj_set_style_bg_color(g.wifi_kbd, lv_color_hex(sf->surface_low), LV_PART_MAIN);
        lv_obj_set_style_bg_color(g.wifi_kbd, lv_color_hex(sf->surface_card), LV_PART_ITEMS);
        lv_obj_set_style_border_color(g.wifi_kbd, lv_color_hex(sf->outline_var), LV_PART_ITEMS);
        lv_obj_set_style_text_color(g.wifi_kbd, lv_color_hex(sf->text_primary), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g.wifi_kbd, lv_color_hex(sd->primary_container), LV_PART_ITEMS | LV_STATE_CHECKED);
        lv_obj_set_style_text_color(g.wifi_kbd, lv_color_hex(sd->on_primary_container), LV_PART_ITEMS | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(g.wifi_kbd, lv_color_hex(sd->primary), LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_set_style_text_color(g.wifi_kbd, lv_color_hex(sd->on_primary), LV_PART_ITEMS | LV_STATE_PRESSED);
    }
    if (g.power_shutdown_btn) {
        lv_obj_set_style_bg_color(g.power_shutdown_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_border_color(g.power_shutdown_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_text_color(g.power_shutdown_btn, lv_color_hex(sf->danger_fg), 0);
    }
    if (g.power_confirm_yes_btn) {
        lv_obj_set_style_bg_color(g.power_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_border_color(g.power_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_text_color(g.power_confirm_yes_btn, lv_color_hex(sf->danger_fg), 0);
    }

    if (g.watt_chart) {
        lv_obj_set_style_bg_color(g.watt_chart, lv_color_hex(sf->surface_high), 0);
        lv_obj_set_style_border_color(g.watt_chart, lv_color_hex(sf->outline_var), 0);
        lv_obj_set_style_line_color(g.watt_chart, lv_color_hex(sf->outline_var), LV_PART_MAIN);
        lv_chart_set_series_color(g.watt_chart, g.watt_ser, lv_color_hex(sd->primary));
    }
    if (g.en_chart) {
        lv_obj_set_style_bg_color(g.en_chart, lv_color_hex(sf->surface_high), 0);
        lv_obj_set_style_border_color(g.en_chart, lv_color_hex(sf->outline_var), 0);
        lv_obj_set_style_line_color(g.en_chart, lv_color_hex(sf->outline_var), LV_PART_MAIN);
        lv_chart_set_series_color(g.en_chart, g.en_ser, lv_color_hex(sd->primary));
    }

    if (g.toast_box) {
        lv_obj_set_style_bg_color(g.toast_box, lv_color_hex(sd->primary_container), 0);
        lv_obj_set_style_border_color(g.toast_box, lv_color_hex(sd->primary), 0);
        lv_obj_set_style_text_color(g.toast_lbl, lv_color_hex(sd->on_primary_container), 0);
    }

    if (g.inst_bar) {
        lv_obj_set_style_bg_color(g.inst_bar, lv_color_hex(sf->surface_highest), LV_PART_MAIN);
        lv_obj_set_style_bg_color(g.inst_bar, lv_color_hex(sd->primary), LV_PART_INDICATOR);
    }
    if (g.inst_warn_lbl) lv_obj_set_style_text_color(g.inst_warn_lbl, lv_color_hex(sf->err_fg), 0);
    if (g.inst_confirm_yes_btn) {
        lv_obj_set_style_bg_color(g.inst_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_border_color(g.inst_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_text_color(g.inst_confirm_yes_btn, lv_color_hex(sf->danger_fg), 0);
    }
    if (g.pc_shut_btn) {
        lv_obj_set_style_bg_color(g.pc_shut_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_border_color(g.pc_shut_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_text_color(g.pc_shut_btn, lv_color_hex(sf->danger_fg), 0);
    }
    if (g.pc_confirm_yes_btn) {
        lv_obj_set_style_bg_color(g.pc_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_border_color(g.pc_confirm_yes_btn, lv_color_hex(sf->danger_bg), 0);
        lv_obj_set_style_text_color(g.pc_confirm_yes_btn, lv_color_hex(sf->danger_fg), 0);
    }
    for (int i = 0; i < g.srv_ui_count; i++) {
        lv_obj_t *arcs[3] = { g.srv_cards[i].cpu_arc, g.srv_cards[i].ram_arc, g.srv_cards[i].disk_arc };
        for (int b = 0; b < 3; b++) {
            if (!arcs[b]) continue;
            lv_obj_set_style_arc_color(arcs[b], lv_color_hex(sf->surface_highest), LV_PART_MAIN);
            lv_obj_set_style_arc_color(arcs[b], lv_color_hex(sd->primary), LV_PART_INDICATOR);
        }
    }

    refresh_tema_tab();
    refresh_catalog_selection(false);
    refresh_ha_ui();
    refresh_install_ui();
    render_logs();
    g.last_wifi_gen = UINT32_MAX;
    lv_obj_report_style_change(NULL);
}

/* ==================== Backlight, Wi-Fi & Power Helpers ==================== */

static void init_backlight(void)
{
    g.bl_dir[0] = '\0';
    snprintf(g.bl_name, sizeof(g.bl_name), "efifb overlay");
    g.bl_max = 100;

    DIR *d = opendir("/sys/class/backlight");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char maxp[140], tmp[32];
        snprintf(g.bl_dir, sizeof(g.bl_dir), "/sys/class/backlight/%.70s", de->d_name);
        snprintf(g.bl_name, sizeof(g.bl_name), "%.47s", de->d_name);
        snprintf(maxp, sizeof(maxp), "%s/max_brightness", g.bl_dir);
        read_sys_line(maxp, tmp, sizeof(tmp));
        int mv = atoi(tmp);
        if (mv > 0) g.bl_max = mv;
        break;
    }
    closedir(d);
}

static void apply_screen_brightness(int32_t pct)
{
    if (pct < 10) pct = 10;
    if (pct > 100) pct = 100;
    g.prefs.screen_bright = pct;

    if (g.bl_dir[0]) {
        char bp[140];
        snprintf(bp, sizeof(bp), "%s/brightness", g.bl_dir);
        FILE *f = fopen(bp, "w");
        if (f) {
            int32_t raw = (pct * g.bl_max) / 100;
            if (raw < 1 && g.bl_max >= 10) raw = 1;
            fprintf(f, "%d\n", (int)raw);
            fclose(f);
        }
    }

    if (g.dimmer_overlay) {
        lv_opa_t opa = 0;
        if (g.prefs.use_dimmer && pct < 100) {
            opa = (lv_opa_t)(((100 - pct) * 200) / 90);
        }
        lv_obj_set_style_bg_opa(g.dimmer_overlay, opa, 0);
    }

    if (g.sys_bright_lbl) {
        char b[16];
        snprintf(b, sizeof(b), "%d%%", (int)pct);
        lv_label_set_text(g.sys_bright_lbl, b);
    }
    if (g.sys_bright_mode_lbl) {
        char m[120];
        if (g.bl_dir[0] && g.prefs.use_dimmer) {
            snprintf(m, sizeof(m), "Backend: Hardware (%s) + Overlay Dimmer", g.bl_name);
        } else if (g.bl_dir[0]) {
            snprintf(m, sizeof(m), "Backend: Hardware (%s) saja", g.bl_name);
        } else {
            snprintf(m, sizeof(m), "Backend: Software Dimmer Overlay (efifb)");
        }
        lv_label_set_text(g.sys_bright_mode_lbl, m);
    }
}

static void refresh_wifi_ui(void)
{
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    const wifi_snapshot_t *ws = &g.wifi_snap;

    if (g.wifi_chip_btn && g.wifi_chip_lbl) {
        char chip[40];
        if (ws->state == WIFI_STATE_CONNECTED && ws->active_ssid[0]) {
            snprintf(chip, sizeof(chip), LV_SYMBOL_WIFI " %.14s", ws->active_ssid);
            lv_obj_set_style_bg_color(g.wifi_chip_btn, lv_color_hex(sf->ok_bg), 0);
            lv_obj_set_style_border_color(g.wifi_chip_btn, lv_color_hex(sf->ok_fg), 0);
            lv_obj_set_style_text_color(g.wifi_chip_lbl, lv_color_hex(sf->ok_fg), 0);
        } else if (ws->state == WIFI_STATE_CONNECTING || ws->state == WIFI_STATE_SCANNING) {
            snprintf(chip, sizeof(chip), LV_SYMBOL_WIFI " ...");
            lv_obj_set_style_bg_color(g.wifi_chip_btn, lv_color_hex(sd->primary_container), 0);
            lv_obj_set_style_border_color(g.wifi_chip_btn, lv_color_hex(sd->primary), 0);
            lv_obj_set_style_text_color(g.wifi_chip_lbl, lv_color_hex(sd->on_primary_container), 0);
        } else {
            snprintf(chip, sizeof(chip), LV_SYMBOL_WIFI " Wi-Fi");
            lv_obj_set_style_bg_color(g.wifi_chip_btn, lv_color_hex(sf->surface_high), 0);
            lv_obj_set_style_border_color(g.wifi_chip_btn, lv_color_hex(sf->outline_var), 0);
            lv_obj_set_style_text_color(g.wifi_chip_lbl, lv_color_hex(sf->text_primary), 0);
        }
        lv_label_set_text(g.wifi_chip_lbl, chip);
    }

    if (!g.wifi_status_shape) return;

    m3_shape_t sh = M3_SHAPE_CIRCLE;
    uint32_t col = sf->surface_highest;
    if (ws->state == WIFI_STATE_CONNECTED) {
        sh = M3_SHAPE_SOFT_BURST;
        col = sd->primary;
    } else if (ws->state == WIFI_STATE_SCANNING || ws->state == WIFI_STATE_CONNECTING) {
        sh = M3_SHAPE_CLOVER4;
        col = sd->primary_container;
    } else if (ws->state == WIFI_STATE_ERROR) {
        sh = M3_SHAPE_DIAMOND;
        col = sf->danger_bg;
    }
    m3_shape_set(g.wifi_status_shape, sh, false, col);

    char buf[256];
    snprintf(buf, sizeof(buf), "Adapter: %s", ws->iface[0] ? ws->iface : "Tidak terdeteksi");
    lv_label_set_text(g.wifi_iface_lbl, buf);
    lv_label_set_text(g.wifi_state_lbl, ws->status_msg[0] ? ws->status_msg : "Siap");

    snprintf(buf, sizeof(buf), "SSID Aktif: %s", ws->active_ssid[0] ? ws->active_ssid : "-");
    lv_label_set_text(g.wifi_ssid_lbl, buf);

    snprintf(buf, sizeof(buf), "Alamat IP: %s", ws->ip_addr[0] ? ws->ip_addr : "-");
    lv_label_set_text(g.wifi_ip_lbl, buf);

    if (ws->state == WIFI_STATE_CONNECTED && ws->active_rssi != 0) {
        snprintf(buf, sizeof(buf), "Kekuatan Sinyal: %d dBm", ws->active_rssi);
    } else {
        snprintf(buf, sizeof(buf), "Kekuatan Sinyal: -");
    }
    lv_label_set_text(g.wifi_sig_lbl, buf);

    if (ws->error_msg[0]) {
        lv_obj_remove_flag(g.wifi_err_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g.wifi_err_lbl, ws->error_msg);
    } else {
        lv_obj_add_flag(g.wifi_err_lbl, LV_OBJ_FLAG_HIDDEN);
    }

    if (ws->diag_msg[0]) {
        lv_obj_remove_flag(g.wifi_diag_lbl, LV_OBJ_FLAG_HIDDEN);
        snprintf(buf, sizeof(buf), "Diagnostik Kernel: %s", ws->diag_msg);
        lv_label_set_text(g.wifi_diag_lbl, buf);
    } else {
        lv_obj_add_flag(g.wifi_diag_lbl, LV_OBJ_FLAG_HIDDEN);
    }

    snprintf(buf, sizeof(buf), "%d jaringan ditemukan", ws->net_count);
    lv_label_set_text(g.wifi_count_lbl, buf);

    if (ws->state == WIFI_STATE_NO_ADAPTER) {
        lv_obj_remove_flag(g.wifi_list_state_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g.wifi_list_state_lbl,
                          "Adapter Wi-Fi belum aktif. Pastikan driver brcmfmac / NVRAM Broadcom tersedia atau pasang dongle USB Wi-Fi.");
    } else if (ws->scanning) {
        lv_obj_remove_flag(g.wifi_list_state_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g.wifi_list_state_lbl, "Memindai jaringan Wi-Fi di sekitar...");
    } else if (ws->net_count == 0) {
        lv_obj_remove_flag(g.wifi_list_state_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g.wifi_list_state_lbl, "Belum ada hasil pindai. Ketuk Pindai Jaringan untuk mencari Wi-Fi.");
    } else {
        lv_obj_add_flag(g.wifi_list_state_lbl, LV_OBJ_FLAG_HIDDEN);
    }

    for (int i = 0; i < WIFI_MAX_NETS; i++) {
        if (i < ws->net_count) {
            const wifi_net_t *n = &ws->nets[i];
            bool is_cur = (ws->state == WIFI_STATE_CONNECTED && strcmp(n->ssid, ws->active_ssid) == 0);
            lv_obj_remove_flag(g.wifi_net_rows[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(g.wifi_net_rows[i],
                                      lv_color_hex(is_cur ? sd->primary_container : sf->surface_high), 0);
            lv_obj_set_style_border_color(g.wifi_net_rows[i],
                                          lv_color_hex(is_cur ? sd->primary : sf->outline_var), 0);
            lv_obj_set_style_border_width(g.wifi_net_rows[i], is_cur ? 2 : 1, 0);

            lv_label_set_text(g.wifi_net_ssid_lbls[i], n->ssid);
            lv_obj_set_style_text_color(g.wifi_net_ssid_lbls[i],
                                        lv_color_hex(is_cur ? sd->on_primary_container : sf->text_primary), 0);

            int qual = (n->rssi <= -100) ? 0 : (n->rssi >= -50 ? 100 : 2 * (n->rssi + 100));
            snprintf(buf, sizeof(buf), "%s  |  %d dBm (%d%%)  |  %d MHz",
                     n->sec_label, n->rssi, qual, n->freq);
            lv_label_set_text(g.wifi_net_meta_lbls[i], buf);
            lv_obj_set_style_text_color(g.wifi_net_meta_lbls[i],
                                        lv_color_hex(is_cur ? sd->on_primary_container : sf->text_secondary), 0);

            lv_obj_set_style_bg_color(g.wifi_net_badge[i],
                                      lv_color_hex(is_cur ? sd->primary : (n->saved ? sf->ok_bg : sf->surface_card)), 0);
            lv_obj_set_style_text_color(g.wifi_net_badge_lbl[i],
                                        lv_color_hex(is_cur ? sd->on_primary : (n->saved ? sf->ok_fg : sf->text_primary)), 0);
            lv_label_set_text(g.wifi_net_badge_lbl[i],
                              is_cur ? "Terhubung" : (n->saved ? "Tersimpan" : (n->secured ? "Sandi" : "Terbuka")));
        } else {
            lv_obj_add_flag(g.wifi_net_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void switch_to_tab(int idx)
{
    if (idx < 0 || idx >= NUM_TABS) return;
    if (idx == 8 && !g.show_install_tab) return;
    if (g.emmc_snap.state == EMMC_ST_RUNNING && idx != 8) {
        show_toast("Tunggu instalasi eMMC selesai terlebih dahulu");
        return;
    }
    g.active_tab = idx;
    lv_label_set_text(g.page_title_lbl, TAB_TITLES[idx]);

    for (int i = 0; i < NUM_TABS; i++) {
        if (!g.tab_views[i]) continue;
        if (i == idx) lv_obj_remove_flag(g.tab_views[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g.tab_views[i], LV_OBJ_FLAG_HIDDEN);
    }

    int32_t rail_y0 = g.show_install_tab ? 74 : 78;
    int32_t rail_step = g.show_install_tab ? 68 : 74;
    int32_t cur_y = lv_obj_get_y(g.nav_indicator);
    int32_t tgt_y = rail_y0 + idx * rail_step + 4;
    anim_obj_y(g.nav_indicator, cur_y, tgt_y, 380);

    apply_theme();
    if (idx == 4) refresh_server_tab();
    if (idx == 5) wifi_mgr_request_refresh();
    if (idx == 7) refresh_system_telemetry();
    if (idx == 8) refresh_install_ui();
}

/* ==================== Timers (Poll Wi-Fi, NTP, HA, Weather & Auto-OLED) ==================== */

static void on_poll_timer(lv_timer_t *t)
{
    (void)t;

    wifi_snapshot_t cur;
    wifi_mgr_get_snapshot(&cur);
    if (cur.generation != g.last_wifi_gen) {
        g.wifi_snap = cur;
        g.last_wifi_gen = cur.generation;
        bool now_conn = (cur.state == WIFI_STATE_CONNECTED && cur.ip_addr[0] != '\0');
        if (now_conn && !g.wifi_was_connected) {
            ntp_sync_request_now();
            ha_client_refresh_weather();
        }
        g.wifi_was_connected = now_conn;
        refresh_wifi_ui();
        refresh_home_hub();
        if (g.active_tab == 7) refresh_system_telemetry();
    }

    ntp_snapshot_t ns;
    ntp_sync_get_snapshot(&ns);
    if (ns.generation != g.last_ntp_gen) {
        g.ntp_snap = ns;
        g.last_ntp_gen = ns.generation;
        refresh_home_hub();
        refresh_standby_content();
        char hhmm[8];
        format_now_hhmm(hhmm, sizeof(hhmm));
        lv_label_set_text(g.clock_lbl, hhmm);
        if (ns.state == NTP_STATE_SYNCED) {
            add_log("Jam WIB tersinkron (NTP)", true);
        }
    }

    ha_snapshot_t hs;
    ha_client_get_snapshot(&hs);
    if (hs.generation != g.last_ha_gen) {
        bool cfg_changed = (hs.cfg_version != g.last_cfg_ver);
        g.ha_snap = hs;
        g.last_ha_gen = hs.generation;
        if (cfg_changed) {
            g.last_cfg_ver = hs.cfg_version;
            rebuild_dynamic_ui();
            apply_theme();
            add_log("Konfigurasi BochiX dimuat ulang", true);
        } else {
            refresh_ha_ui();
        }
    }

    if (g.show_install_tab) {
        emmc_snapshot_t es;
        emmc_inst_get_snapshot(&es);
        if (es.generation != g.last_emmc_gen) {
            emmc_state_t prev_st = g.emmc_snap.state;
            g.emmc_snap = es;
            g.last_emmc_gen = es.generation;
            g.emmc_creep_ticks = 0;
            refresh_install_ui();
            if (prev_st != EMMC_ST_DONE && es.state == EMMC_ST_DONE) {
                if (g.inst_shape) m3_anim_bounce_scale(g.inst_shape, 256, g.prefs.motion, 480);
                add_log("Instalasi BochiX ke eMMC selesai!", true);
            } else if (prev_st != EMMC_ST_ERROR && es.state == EMMC_ST_ERROR) {
                add_log("Instalasi eMMC gagal, cek log", true);
            }
        } else if (g.emmc_snap.state == EMMC_ST_RUNNING && g.emmc_snap.step_num == 5 && g.inst_bar) {
            /* Gentle visual creep during 15-25s rootfs copy so bar stays alive */
            g.emmc_creep_ticks++;
            if (g.emmc_creep_ticks % 3 == 0) {
                int32_t v = lv_bar_get_value(g.inst_bar);
                if (v < 89) {
                    lv_bar_set_value(g.inst_bar, v + 1, LV_ANIM_OFF);
                    if (g.inst_pct_lbl) {
                        char pb[16];
                        snprintf(pb, sizeof(pb), "%d%%", (int)(v + 1));
                        lv_label_set_text(g.inst_pct_lbl, pb);
                    }
                }
            }
        }
    }
}

static void on_clock_timer(lv_timer_t *t)
{
    (void)t;
    char hhmm[8];
    format_now_hhmm(hhmm, sizeof(hhmm));
    lv_label_set_text(g.clock_lbl, hhmm);
    refresh_home_hub();
    refresh_standby_content();
    if (g.active_tab == 7) {
        refresh_system_telemetry();
    }

    /* Auto-OLED Standby after configured idle minutes (default 10 min) */
    int idle_min = g.ha_snap.cfg.idle_oled_min;
    bool splash_open = (g.splash_overlay != NULL);
    bool installing = (g.emmc_snap.state == EMMC_ST_RUNNING);
    bool standby_hidden = (g.standby_overlay && lv_obj_has_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN));

    if (!splash_open && !installing && idle_min > 0 && standby_hidden) {
        uint32_t idle_ms = lv_display_get_inactive_time(NULL);
        uint32_t limit_ms = (uint32_t)idle_min * 60000U;
        if (idle_ms >= limit_ms) {
            if (g.wifi_pw_modal) lv_obj_add_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN);
            if (g.power_modal)   lv_obj_add_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
            if (g.cat_modal)     lv_obj_add_flag(g.cat_modal, LV_OBJ_FLAG_HIDDEN);
            refresh_standby_content();
            lv_obj_remove_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
            if (g.group) lv_group_focus_obj(g.standby_overlay);
        }
    } else if (g.standby_overlay && !standby_hidden && g.standby_box) {
        /* Gentle OLED burn-in drift every ~2 minutes */
        g.standby_drift_tick++;
        if (g.standby_drift_tick >= 60) {
            g.standby_drift_tick = 0;
            static const int32_t dx[6] = { 0, 80, -80, 110, -110, 40 };
            static const int32_t dy[6] = { 0, -45, 45, 35, -35, 55 };
            static int idx = 0;
            idx = (idx + 1) % 6;
            lv_obj_align(g.standby_box, LV_ALIGN_CENTER, dx[idx], dy[idx]);
        }
    }
}

/* ==================== Event Callbacks ==================== */

static void on_tab_click(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    g.tap_count++;
    switch_to_tab(idx);
}

static void on_wifi_jump(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    switch_to_tab(5);
}

static void on_theme_pick(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= THEME_COUNT) return;
    g.tap_count++;
    g.prefs.theme = (bochix_theme_t)idx;
    bochix_prefs_save(&g.prefs);
    apply_theme();
    if (g.tema_prev_shape) m3_anim_bounce_scale(g.tema_prev_shape, 224, g.prefs.motion, 380);
    char msg[64];
    snprintf(msg, sizeof(msg), "Tema: %s", THEMES[idx].label);
    add_log(msg, true);
}

static void on_seed_pick(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= NUM_SEEDS) return;
    g.tap_count++;
    g.prefs.seed_idx = idx;
    bochix_prefs_save(&g.prefs);
    apply_theme();
    m3_anim_bounce_scale(g.rail_logo_shape, 192, g.prefs.motion, 360);
    if (g.tema_prev_shape) m3_anim_bounce_scale(g.tema_prev_shape, 224, g.prefs.motion, 380);
    char msg[48];
    snprintf(msg, sizeof(msg), "Warna aksen: %s", seed()->name);
    add_log(msg, true);
}

static void on_motion_pick(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    g.tap_count++;
    g.prefs.motion = (m3_motion_t)idx;
    bochix_prefs_save(&g.prefs);
    apply_theme();
    if (g.tema_prev_shape) {
        m3_anim_bounce_scale(g.tema_prev_shape, 224, g.prefs.motion, 420);
        m3_anim_spin_delta(g.tema_prev_shape, -180, 0, g.prefs.motion, 420);
    }
    const char *mnames[3] = { "Animasi: Bouncy", "Animasi: Standar", "Animasi: Minimal" };
    add_log(mnames[idx], true);
}

static void on_scene_click(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g.ha_snap.cfg.scene_count) return;
    g.tap_count++;
    g.active_scene_idx = idx;
    refresh_connected_group(g.scene_btns, g.scene_btn_count, g.active_scene_idx);
    m3_anim_bounce_scale(g.hub_shape, 256, g.prefs.motion, 360);
    ha_client_trigger_scene(idx);
    char msg[64];
    snprintf(msg, sizeof(msg), "Adegan: %s", g.ha_snap.cfg.scenes[idx].name);
    add_log(msg, true);
}

static void on_device_click(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g.ha_snap.cfg.dev_count) return;
    g.tap_count++;

    /* Optimistic local bounce; worker syncs real HA state */
    g.ha_snap.devs[idx].valid = true;
    g.ha_snap.devs[idx].on = !g.ha_snap.devs[idx].on;
    if (idx < g.home_dev_count) refresh_device_ui(&g.home_devs[idx], idx, true);
    if (idx < g.room_dev_count) refresh_device_ui(&g.room_devs[idx], idx, true);
    refresh_home_hub();

    ha_client_toggle_device(idx);
    char msg[72];
    snprintf(msg, sizeof(msg), "%s -> %s", g.ha_snap.cfg.devices[idx].name,
             g.ha_snap.devs[idx].on ? "ON" : "OFF");
    add_log(msg, true);
}

static void on_master_all_off(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    int32_t from = g.hub_angle10;
    g.hub_angle10 -= 300;
    m3_anim_spin_delta(g.hub_shape, from, g.hub_angle10, g.prefs.motion, 380);
    m3_anim_bounce_scale(g.hub_shape, 256, g.prefs.motion, 360);
    if (g.ha_snap.cfg.dev_count == 0) {
        show_toast("Belum ada perangkat di config.json");
        return;
    }
    ha_client_master_all_off();
    add_log("Master OFF dikirim ke Home Assistant", true);
}

static void on_reload_all_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.hub_shape) {
        int32_t from = g.hub_angle10;
        g.hub_angle10 += 360;
        m3_anim_spin_delta(g.hub_shape, from, g.hub_angle10, g.prefs.motion, 400);
    }
    ha_client_reload_config();
    ha_client_refresh_weather();
    show_toast("Memuat ulang HA & cuaca...");
}

static void on_ntp_sync_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.hub_shape) {
        int32_t from = g.hub_angle10;
        g.hub_angle10 += 450;
        m3_anim_spin_delta(g.hub_shape, from, g.hub_angle10, g.prefs.motion, 420);
        m3_anim_bounce_scale(g.hub_shape, 256, g.prefs.motion, 380);
    }
    ntp_sync_request_now();
    show_toast("Menyinkronkan jam (NTP WIB)...");
}

static void on_slider_ev(lv_event_t *e)
{
    int which = (int)(uintptr_t)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *sl = lv_event_get_target(e);
    int32_t v = lv_slider_get_value(sl);
    char buf[64];

    if (which == 1) {
        if (code == LV_EVENT_PRESSED) g.light_dragging = true;
        if (code == LV_EVENT_VALUE_CHANGED) {
            g.light_dragging = true;
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(g.bright_val_lbl, buf);
        } else if (code == LV_EVENT_RELEASED) {
            g.light_dragging = false;
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(g.bright_val_lbl, buf);
            if (g.ha_snap.cfg.light_slider_entity[0]) {
                ha_client_set_light_brightness((int)v);
                snprintf(buf, sizeof(buf), "%s: %d%%",
                         g.ha_snap.cfg.light_slider_name[0] ? g.ha_snap.cfg.light_slider_name : "Lampu Bardi",
                         (int)v);
                add_log(buf, true);
            } else {
                show_toast("Atur entity Lampu Bardi di Web Config :8080");
            }
        }
    } else if (which == 2) {
        if (code == LV_EVENT_PRESSED) g.vol_dragging = true;
        if (code == LV_EVENT_VALUE_CHANGED) {
            g.vol_dragging = true;
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(g.vol_val_lbl, buf);
        } else if (code == LV_EVENT_RELEASED) {
            g.vol_dragging = false;
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(g.vol_val_lbl, buf);
            if (g.ha_snap.cfg.vol_slider_entity[0]) {
                ha_client_set_volume((int)v);
                snprintf(buf, sizeof(buf), "%s: %d%%",
                         g.ha_snap.cfg.vol_slider_name[0] ? g.ha_snap.cfg.vol_slider_name : "Volume PC",
                         (int)v);
                add_log(buf, true);
            } else {
                show_toast("Atur entity Volume PC di Web Config :8080");
            }
        }
    } else if (which == 4) {
        if (code == LV_EVENT_VALUE_CHANGED) {
            apply_screen_brightness(v);
        } else if (code == LV_EVENT_RELEASED) {
            apply_screen_brightness(v);
            bochix_prefs_save(&g.prefs);
        }
    }
}

static void on_dimmer_sw_changed(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    g.tap_count++;
    g.prefs.use_dimmer = lv_obj_has_state(sw, LV_STATE_CHECKED);
    apply_screen_brightness(g.prefs.screen_bright);
    bochix_prefs_save(&g.prefs);
    show_toast(g.prefs.use_dimmer ? "Overlay Dimmer aktif" : "Hanya Hardware Backlight");
}

static void on_wifi_scan_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    m3_anim_bounce_scale(g.wifi_status_shape, 200, g.prefs.motion, 360);
    wifi_mgr_request_scan();
    show_toast("Memindai jaringan Wi-Fi...");
}

static void on_wifi_disc_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    wifi_mgr_request_disconnect();
    show_toast("Memutus koneksi Wi-Fi");
}

static void on_wifi_forget_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (!g.wifi_snap.active_ssid[0]) {
        show_toast("Tidak ada Wi-Fi aktif untuk dilupakan");
        return;
    }
    char msg[88];
    snprintf(msg, sizeof(msg), "Melupakan Wi-Fi: %s", g.wifi_snap.active_ssid);
    wifi_mgr_request_forget(g.wifi_snap.active_ssid);
    add_log(msg, true);
}

static void on_wifi_reprobe_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    wifi_mgr_request_reprobe();
    show_toast("Memeriksa ulang driver Wi-Fi...");
}

static void on_wifi_net_click(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g.wifi_snap.net_count) return;
    g.tap_count++;
    const wifi_net_t *n = &g.wifi_snap.nets[idx];
    snprintf(g.wifi_modal_ssid, sizeof(g.wifi_modal_ssid), "%s", n->ssid);
    g.wifi_modal_secured = n->secured;

    if (n->saved && n->saved_id >= 0) {
        wifi_mgr_request_connect_saved(n->saved_id, n->ssid);
        char msg[96];
        snprintf(msg, sizeof(msg), "Menghubungkan ke %s (tersimpan)...", n->ssid);
        show_toast(msg);
        return;
    }

    if (!n->secured) {
        wifi_mgr_request_connect(n->ssid, "", false);
        char msg[88];
        snprintf(msg, sizeof(msg), "Menghubungkan ke %s...", n->ssid);
        show_toast(msg);
        return;
    }

    char ttl[96];
    snprintf(ttl, sizeof(ttl), "Hubungkan ke: %s (%s)", n->ssid, n->sec_label);
    lv_label_set_text(g.wifi_pw_title_lbl, ttl);
    lv_textarea_set_text(g.wifi_pw_ta, "");
    g.wifi_pw_visible = false;
    lv_textarea_set_password_mode(g.wifi_pw_ta, true);
    lv_label_set_text(g.wifi_pw_show_lbl, "Tampilkan");
    lv_obj_add_flag(g.wifi_pw_err_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(g.wifi_kbd, g.wifi_pw_ta);
    if (g.group) lv_group_focus_obj(g.wifi_pw_ta);
}

static void submit_wifi_password(void)
{
    const char *pw = lv_textarea_get_text(g.wifi_pw_ta);
    size_t len = pw ? strlen(pw) : 0;
    if (g.wifi_modal_secured && (len < 8 || len > 63)) {
        lv_label_set_text(g.wifi_pw_err_lbl, "Kata sandi WPA/WPA2 harus 8 sampai 63 karakter.");
        lv_obj_remove_flag(g.wifi_pw_err_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN);
    wifi_mgr_request_connect(g.wifi_modal_ssid, pw ? pw : "", g.wifi_modal_secured);
    char msg[96];
    snprintf(msg, sizeof(msg), "Menghubungkan ke %s...", g.wifi_modal_ssid);
    add_log(msg, true);
}

static void on_wifi_pw_connect(lv_event_t *e) { (void)e; g.tap_count++; submit_wifi_password(); }
static void on_wifi_pw_cancel(lv_event_t *e)  { (void)e; g.tap_count++; lv_obj_add_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN); }

static void on_wifi_pw_toggle_show(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.wifi_pw_visible = !g.wifi_pw_visible;
    lv_textarea_set_password_mode(g.wifi_pw_ta, !g.wifi_pw_visible);
    lv_label_set_text(g.wifi_pw_show_lbl, g.wifi_pw_visible ? "Sembunyikan" : "Tampilkan");
}

static void on_wifi_kbd_ev(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        g.tap_count++;
        submit_wifi_password();
    } else if (code == LV_EVENT_CANCEL) {
        g.tap_count++;
        lv_obj_add_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_open_power(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.power_pending_action = 0;
    lv_obj_remove_flag(g.power_actions_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g.power_confirm_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
}

static void on_close_power(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.power_pending_action = 0;
    lv_obj_add_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
}

static void on_power_pick_reboot(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.power_pending_action = 1;
    lv_label_set_text(g.power_confirm_lbl, "Yakin ingin memulai ulang (Restart) ThinkPad Tablet 2?");
    lv_label_set_text(g.power_confirm_yes_lbl, "Ya, Mulai Ulang");
    lv_obj_add_flag(g.power_actions_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.power_confirm_box, LV_OBJ_FLAG_HIDDEN);
}

static void on_power_pick_shutdown(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.power_pending_action = 2;
    lv_label_set_text(g.power_confirm_lbl, "Yakin ingin mematikan daya (Shutdown) ThinkPad Tablet 2?");
    lv_label_set_text(g.power_confirm_yes_lbl, "Ya, Matikan");
    lv_obj_add_flag(g.power_actions_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.power_confirm_box, LV_OBJ_FLAG_HIDDEN);
}

static void on_power_confirm_no(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    g.power_pending_action = 0;
    lv_obj_add_flag(g.power_confirm_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.power_actions_box, LV_OBJ_FLAG_HIDDEN);
}

static void on_power_confirm_yes(lv_event_t *e)
{
    (void)e;
    int act = g.power_pending_action;
    lv_obj_add_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(g.standby_clock_lbl, (act == 1) ? "Restart..." : "Mematikan...");
    if (g.standby_date_lbl) lv_label_set_text(g.standby_date_lbl, "BochiX Smart Home OS");
    if (g.standby_weather_lbl) lv_label_set_text(g.standby_weather_lbl, "");
    lv_obj_remove_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_refr_now(NULL);
    sync();
    pid_t pid = fork();
    if (pid == 0) {
        if (act == 1) execl("/sbin/reboot", "reboot", (char *)NULL);
        else execl("/sbin/poweroff", "poweroff", (char *)NULL);
        _exit(127);
    }
}

static void on_power_standby(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
    refresh_standby_content();
    lv_obj_remove_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    if (g.group) lv_group_focus_obj(g.standby_overlay);
}

static void on_room_filter(lv_event_t *e)
{
    g.tap_count++;
    g.room_filter = (int)(uintptr_t)lv_event_get_user_data(e);
    refresh_rooms_filter();
}

static void on_auto_switch(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g.ha_snap.cfg.auto_count) return;
    g.tap_count++;
    if (idx < g.auto_ui_count && g.auto_shapes[idx]) {
        m3_anim_bounce_scale(g.auto_shapes[idx], 224, g.prefs.motion, 380);
    }
    ha_client_toggle_auto(idx);
    char msg[72];
    snprintf(msg, sizeof(msg), "Otomasi: %s", g.ha_snap.cfg.autos[idx].name);
    add_log(msg, true);
}

static void on_auto_trigger(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g.ha_snap.cfg.auto_count) return;
    g.tap_count++;
    if (idx < g.auto_ui_count && g.auto_shapes[idx]) {
        m3_anim_bounce_scale(g.auto_shapes[idx], 224, g.prefs.motion, 420);
    }
    ha_client_trigger_auto(idx);
    char msg[72];
    snprintf(msg, sizeof(msg), "Jalankan: %s", g.ha_snap.cfg.autos[idx].name);
    add_log(msg, true);
}

static void on_overlay_key(lv_event_t *e)
{
    uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_ESC) {
        if (g.wifi_pw_modal && !lv_obj_has_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(g.wifi_pw_modal, LV_OBJ_FLAG_HIDDEN);
        }
        if (g.power_modal && !lv_obj_has_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(g.power_modal, LV_OBJ_FLAG_HIDDEN);
        }
        if (g.cat_modal && !lv_obj_has_flag(g.cat_modal, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(g.cat_modal, LV_OBJ_FLAG_HIDDEN);
        }
        if (g.standby_overlay && !lv_obj_has_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
            add_log("Bangun dari Mode OLED", true);
        }
    }
}

static void on_open_catalog(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_remove_flag(g.cat_modal, LV_OBJ_FLAG_HIDDEN);
    refresh_catalog_selection(true);
    if (g.group) lv_group_focus_obj(g.cat_cards[0]);
}

static void on_close_catalog(lv_event_t *e) { (void)e; g.tap_count++; lv_obj_add_flag(g.cat_modal, LV_OBJ_FLAG_HIDDEN); }

static void on_cat_pick(lv_event_t *e)
{
    g.tap_count++;
    g.selected_cat_shape = (m3_shape_t)(uintptr_t)lv_event_get_user_data(e);
    refresh_catalog_selection(true);
}

static void on_cat_test_btn(lv_event_t *e) { (void)e; g.tap_count++; refresh_catalog_selection(true); }

static void on_wake_standby(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_display_trigger_activity(NULL);
    add_log("Bangun dari Mode OLED", true);
}

/* ==================== UI Builders ==================== */

static void init_styles(void)
{
    lv_style_init(&g.st_screen);
    lv_style_set_bg_opa(&g.st_screen, LV_OPA_COVER);

    lv_style_init(&g.st_rail);
    lv_style_set_bg_opa(&g.st_rail, LV_OPA_COVER);
    lv_style_set_border_side(&g.st_rail, LV_BORDER_SIDE_RIGHT);
    lv_style_set_border_width(&g.st_rail, 1);

    lv_style_init(&g.st_card);
    lv_style_set_bg_opa(&g.st_card, LV_OPA_COVER);
    lv_style_set_border_width(&g.st_card, 1);
    lv_style_set_radius(&g.st_card, 24);
    lv_style_set_pad_all(&g.st_card, 16);

    lv_style_init(&g.st_card_high);
    lv_style_set_bg_opa(&g.st_card_high, LV_OPA_COVER);
    lv_style_set_border_width(&g.st_card_high, 1);
    lv_style_set_radius(&g.st_card_high, 16);
    lv_style_set_pad_all(&g.st_card_high, 10);

    lv_style_init(&g.st_chip);
    lv_style_set_bg_opa(&g.st_chip, LV_OPA_COVER);
    lv_style_set_border_width(&g.st_chip, 1);
    lv_style_set_radius(&g.st_chip, 20);
    lv_style_set_pad_hor(&g.st_chip, 12);
    lv_style_set_pad_ver(&g.st_chip, 8);
    lv_style_set_text_font(&g.st_chip, &lv_font_montserrat_14);

    lv_style_init(&g.st_title);
    lv_style_set_text_font(&g.st_title, &lv_font_montserrat_24);

    lv_style_init(&g.st_heading);
    lv_style_set_text_font(&g.st_heading, &lv_font_montserrat_16);

    lv_style_init(&g.st_body);
    lv_style_set_text_font(&g.st_body, &lv_font_montserrat_14);

    lv_style_init(&g.st_muted);
    lv_style_set_text_font(&g.st_muted, &lv_font_montserrat_12);

    lv_style_init(&g.st_btn);
    lv_style_set_bg_opa(&g.st_btn, LV_OPA_COVER);
    lv_style_set_border_width(&g.st_btn, 1);
    lv_style_set_radius(&g.st_btn, 18);
    lv_style_set_pad_hor(&g.st_btn, 14);
    lv_style_set_pad_ver(&g.st_btn, 8);
    lv_style_set_text_font(&g.st_btn, &lv_font_montserrat_14);

    lv_style_init(&g.st_btn_primary);
    lv_style_set_bg_opa(&g.st_btn_primary, LV_OPA_COVER);
    lv_style_set_border_width(&g.st_btn_primary, 1);
    lv_style_set_radius(&g.st_btn_primary, 20);
    lv_style_set_pad_hor(&g.st_btn_primary, 16);
    lv_style_set_pad_ver(&g.st_btn_primary, 10);
    lv_style_set_text_font(&g.st_btn_primary, &lv_font_montserrat_14);

    lv_style_init(&g.st_focus);
    lv_style_set_outline_width(&g.st_focus, 3);
    lv_style_set_outline_pad(&g.st_focus, 2);
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *txt, lv_style_t *st,
                          int32_t h, lv_event_cb_t cb, void *ud, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_add_style(b, st, 0);
    lv_obj_add_style(b, &g.st_focus, LV_STATE_FOCUS_KEY);
    lv_obj_set_height(b, h);
    lv_obj_set_style_opa(b, LV_OPA_80, LV_STATE_PRESSED);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    if (g.group) lv_group_add_obj(g.group, b);
    return b;
}

static void build_device_card_into(lv_obj_t *parent, int idx, dev_card_ui_t *out, int32_t w, int32_t h)
{
    const bx_dev_cfg_t *dc = &g.ha_snap.cfg.devices[idx];

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_add_style(card, &g.st_card, 0);
    lv_obj_add_style(card, &g.st_focus, LV_STATE_FOCUS_KEY);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(card, LV_OPA_80, LV_STATE_PRESSED);
    lv_obj_add_event_cb(card, on_device_click, LV_EVENT_CLICKED, (void *)(uintptr_t)idx);
    if (g.group) lv_group_add_obj(g.group, card);

    lv_obj_t *top = lv_obj_create(card);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), 54);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *sbox = lv_obj_create(top);
    lv_obj_remove_style_all(sbox);
    lv_obj_set_size(sbox, 54, 54);
    lv_obj_remove_flag(sbox, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *img = m3_shape_create(sbox, dc->shape_off, false, 50, thm()->surface_highest);
    lv_obj_center(img);

    lv_obj_t *ic = lv_label_create(sbox);
    lv_label_set_text(ic, device_icon_sym(dc->type));
    lv_obj_set_style_text_font(ic, &lv_font_montserrat_20, 0);
    lv_obj_center(ic);

    lv_obj_t *pill = lv_obj_create(top);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, 56, 26);
    lv_obj_set_style_radius(pill, 13, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *pl = lv_label_create(pill);
    lv_obj_set_style_text_font(pl, &lv_font_montserrat_12, 0);
    lv_obj_center(pl);

    lv_obj_t *bot = lv_obj_create(card);
    lv_obj_remove_style_all(bot);
    lv_obj_set_size(bot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bot, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(bot, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *nm = lv_label_create(bot);
    lv_obj_add_style(nm, &g.st_heading, 0);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    lv_obj_set_width(nm, LV_PCT(100));
    lv_label_set_text(nm, dc->name);

    lv_obj_t *mt = lv_label_create(bot);
    lv_obj_add_style(mt, &g.st_muted, 0);
    lv_label_set_long_mode(mt, LV_LABEL_LONG_DOT);
    lv_obj_set_width(mt, LV_PCT(100));

    out->card = card;
    out->shape_img = img;
    out->icon_lbl = ic;
    out->pill = pill;
    out->pill_lbl = pl;
    out->name_lbl = nm;
    out->meta_lbl = mt;
}

static void build_empty_setup_card(lv_obj_t *parent, const char *title, const char *desc)
{
    char ip[64], url[96];
    get_local_ipv4(ip, sizeof(ip));
    snprintf(url, sizeof(url), "http://%s:8080", ip);

    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_add_style(c, &g.st_card, 0);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 20, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);

    lv_obj_t *t = lv_label_create(c);
    lv_obj_add_style(t, &g.st_heading, 0);
    lv_label_set_text(t, title);

    lv_obj_t *d = lv_label_create(c);
    lv_obj_add_style(d, &g.st_body, 0);
    lv_obj_set_width(d, LV_PCT(100));
    lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
    lv_label_set_text(d, desc);

    lv_obj_t *u = lv_label_create(c);
    lv_obj_set_style_text_font(u, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(u, lv_color_hex(seed()->primary), 0);
    lv_label_set_text(u, url);

    lv_obj_t *n = lv_label_create(c);
    lv_obj_add_style(n, &g.st_muted, 0);
    lv_obj_set_width(n, LV_PCT(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    lv_label_set_text(n, "Buka alamat di atas dari browser HP atau PC yang satu jaringan, lalu simpan. Dashboard akan otomatis diperbarui.");
}

/* Rebuilds dynamic widgets driven by /etc/bochix/config.json (zero recompile needed!) */
static void rebuild_dynamic_ui(void)
{
    const bochix_config_t *c = &g.ha_snap.cfg;

    /* 1. Scenes on Beranda */
    if (g.scene_row) {
        lv_obj_clean(g.scene_row);
        memset(g.scene_btns, 0, sizeof(g.scene_btns));
        g.scene_btn_count = c->scene_count;
        g.active_scene_idx = -1;
        if (c->scene_count == 0) {
            lv_obj_t *l = lv_label_create(g.scene_row);
            lv_obj_add_style(l, &g.st_muted, 0);
            lv_label_set_text(l, "Belum ada adegan. Tambah di Web Config :8080");
        } else {
            for (int i = 0; i < c->scene_count && i < BX_MAX_SCENES; i++) {
                g.scene_btns[i] = make_btn(g.scene_row, c->scenes[i].name, &g.st_btn, 46,
                                           on_scene_click, (void *)(uintptr_t)i, NULL);
                lv_obj_set_style_pad_hor(g.scene_btns[i], 6, 0);
            }
        }
    }

    /* 2. Device Grid on Beranda */
    if (g.home_dev_grid) {
        lv_obj_clean(g.home_dev_grid);
        memset(g.home_devs, 0, sizeof(g.home_devs));
        g.home_dev_count = c->dev_count;
        if (c->dev_count == 0) {
            build_empty_setup_card(
                g.home_dev_grid,
                "Hubungkan Home Assistant",
                "Belum ada perangkat terdaftar. Tambahkan URL Home Assistant, Long-Lived Token, lampu Bardi, relay DIY, dan sensor PZEM Anda lewat Web Config:"
            );
        } else {
            for (int i = 0; i < c->dev_count && i < BX_MAX_DEVICES; i++) {
                build_device_card_into(g.home_dev_grid, i, &g.home_devs[i], 208, 166);
            }
        }
    }

    /* 3. Ruangan dynamic filter + grid */
    if (g.room_filter_row && g.room_dev_grid) {
        lv_obj_clean(g.room_filter_row);
        lv_obj_clean(g.room_dev_grid);
        memset(g.room_filter_btns, 0, sizeof(g.room_filter_btns));
        memset(g.room_devs, 0, sizeof(g.room_devs));

        g.room_count = 1;
        snprintf(g.room_names[0], sizeof(g.room_names[0]), "Semua");
        for (int i = 0; i < c->dev_count && i < BX_MAX_DEVICES; i++) {
            const char *rn = c->devices[i].room[0] ? c->devices[i].room : "Rumah";
            bool exists = false;
            for (int j = 0; j < g.room_count; j++) {
                if (strcmp(g.room_names[j], rn) == 0) { exists = true; break; }
            }
            if (!exists && g.room_count < MAX_ROOMS) {
                snprintf(g.room_names[g.room_count++], sizeof(g.room_names[0]), "%s", rn);
            }
        }
        g.room_filter = 0;

        for (int i = 0; i < g.room_count; i++) {
            g.room_filter_btns[i] = make_btn(g.room_filter_row, g.room_names[i], &g.st_btn, 46,
                                             on_room_filter, (void *)(uintptr_t)i, NULL);
            lv_obj_set_style_radius(g.room_filter_btns[i], 23, 0);
        }

        g.room_dev_count = c->dev_count;
        if (c->dev_count == 0) {
            build_empty_setup_card(
                g.room_dev_grid,
                "Belum Ada Perangkat di Ruangan",
                "Setiap perangkat yang Anda tambahkan dengan nama ruangan di Web Config akan otomatis dikelompokkan di sini."
            );
        } else {
            for (int i = 0; i < c->dev_count && i < BX_MAX_DEVICES; i++) {
                build_device_card_into(g.room_dev_grid, i, &g.room_devs[i], 398, 220);
            }
        }
    }

    /* 4. Otomasi grid */
    if (g.auto_grid) {
        lv_obj_clean(g.auto_grid);
        memset(g.auto_shapes, 0, sizeof(g.auto_shapes));
        memset(g.auto_switches, 0, sizeof(g.auto_switches));
        g.auto_ui_count = c->auto_count;

        if (c->auto_count == 0) {
            build_empty_setup_card(
                g.auto_grid,
                "Belum Ada Otomasi",
                "Tambahkan entity automation.* dari Home Assistant melalui Web Config untuk mengaktifkan atau memicu otomasi dari layar ini."
            );
        } else {
            for (int i = 0; i < c->auto_count && i < BX_MAX_AUTOS; i++) {
                const bx_auto_cfg_t *ac = &c->autos[i];
                lv_obj_t *card = lv_obj_create(g.auto_grid);
                lv_obj_remove_style_all(card);
                lv_obj_add_style(card, &g.st_card, 0);
                lv_obj_set_size(card, 398, 260);
                lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

                lv_obj_t *top = lv_obj_create(card);
                lv_obj_remove_style_all(top);
                lv_obj_set_size(top, LV_PCT(100), 58);
                lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

                g.auto_shapes[i] = m3_shape_create(top, ac->shape, false, 52, seed()->primary_container);

                lv_obj_t *sw = lv_switch_create(top);
                lv_obj_set_size(sw, 68, 38);
                lv_obj_add_style(sw, &g.st_focus, LV_STATE_FOCUS_KEY);
                lv_obj_add_event_cb(sw, on_auto_switch, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)i);
                if (g.group) lv_group_add_obj(g.group, sw);
                g.auto_switches[i] = sw;

                lv_obj_t *mid = lv_obj_create(card);
                lv_obj_remove_style_all(mid);
                lv_obj_set_size(mid, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_style_pad_row(mid, 6, 0);

                lv_obj_t *tt = lv_label_create(mid);
                lv_obj_add_style(tt, &g.st_heading, 0);
                lv_label_set_text(tt, ac->name);

                lv_obj_t *dd = lv_label_create(mid);
                lv_obj_add_style(dd, &g.st_body, 0);
                lv_obj_set_width(dd, LV_PCT(100));
                lv_label_set_long_mode(dd, LV_LABEL_LONG_WRAP);
                lv_label_set_text(dd, ac->desc[0] ? ac->desc : ac->entity_id);

                lv_obj_t *bot = lv_obj_create(card);
                lv_obj_remove_style_all(bot);
                lv_obj_set_size(bot, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(bot, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(bot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

                lv_obj_t *tr = lv_label_create(bot);
                lv_obj_add_style(tr, &g.st_muted, 0);
                lv_label_set_long_mode(tr, LV_LABEL_LONG_DOT);
                lv_obj_set_width(tr, 210);
                lv_label_set_text(tr, ac->entity_id);

                make_btn(bot, "Jalankan", &g.st_btn, 44, on_auto_trigger, (void *)(uintptr_t)i, NULL);
            }
        }
    }

    /* 5. Server Monitoring Cards on Tab 4 (Server & PC) */
    if (g.srv_row) {
        lv_obj_clean(g.srv_row);
        memset(g.srv_cards, 0, sizeof(g.srv_cards));
        g.srv_ui_count = c->server_count;
        if (c->server_count == 0) {
            build_empty_setup_card(
                g.srv_row,
                "Belum Ada Server Terdaftar",
                "Tambahkan array servers[] (CPU, RAM, Disk, Suhu, Uptime dari Home Assistant) lewat Web Config :8080 untuk memantau homelab Anda."
            );
        } else {
            for (int i = 0; i < c->server_count && i < BX_MAX_SERVERS; i++) {
                const bx_server_cfg_t *sc = &c->servers[i];
                srv_card_ui_t *ui = &g.srv_cards[i];

                lv_obj_t *card = lv_obj_create(g.srv_row);
                lv_obj_remove_style_all(card);
                lv_obj_add_style(card, &g.st_card, 0);
                lv_obj_set_flex_grow(card, 1);
                lv_obj_set_height(card, LV_PCT(100));
                lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

                /* Header: Name + Host + Online/Offline badge */
                lv_obj_t *hdr = lv_obj_create(card);
                lv_obj_remove_style_all(hdr);
                lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

                lv_obj_t *hcol = lv_obj_create(hdr);
                lv_obj_remove_style_all(hcol);
                lv_obj_set_flex_grow(hcol, 1);
                lv_obj_set_height(hcol, LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(hcol, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_style_pad_row(hcol, 2, 0);

                lv_obj_t *nm = lv_label_create(hcol);
                lv_obj_add_style(nm, &g.st_title, 0);
                lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
                lv_obj_set_width(nm, LV_PCT(100));
                lv_label_set_text(nm, sc->name);

                lv_obj_t *hs = lv_label_create(hcol);
                lv_obj_add_style(hs, &g.st_muted, 0);
                lv_label_set_text(hs, sc->host[0] ? sc->host : "Belum diatur");

                lv_obj_t *bd = lv_obj_create(hdr);
                lv_obj_remove_style_all(bd);
                lv_obj_set_size(bd, 84, 28);
                lv_obj_set_style_radius(bd, 14, 0);
                lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
                lv_obj_t *bl = lv_label_create(bd);
                lv_obj_set_style_text_font(bl, &lv_font_montserrat_12, 0);
                lv_label_set_text(bl, "Siaga");
                lv_obj_center(bl);

                /* 3 Circular Gauges: CPU, RAM (used/total + sisa), Disk (used/total + sisa) */
                lv_obj_t *mrow = lv_obj_create(card);
                lv_obj_remove_style_all(mrow);
                lv_obj_set_size(mrow, LV_PCT(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
                lv_obj_set_style_pad_column(mrow, 8, 0);

                int32_t ring_sz = (c->server_count >= 4) ? 80 : 100;
                int32_t arc_w = (c->server_count >= 4) ? 8 : 9;
                const lv_font_t *pct_font = (c->server_count >= 4) ? &lv_font_montserrat_16 : &lv_font_montserrat_20;

                const char *mlbls[3] = { "CPU", "RAM", "Disk" };
                lv_obj_t **arc_ptrs[3] = { &ui->cpu_arc, &ui->ram_arc, &ui->disk_arc };
                lv_obj_t **val_ptrs[3] = { &ui->cpu_lbl, &ui->ram_lbl, &ui->disk_lbl };
                lv_obj_t **cap_ptrs[3] = { &ui->cpu_cap_lbl, &ui->ram_cap_lbl, &ui->disk_cap_lbl };
                lv_obj_t **sub_ptrs[3] = { &ui->cpu_sub_lbl, &ui->ram_free_lbl, &ui->disk_free_lbl };

                for (int m = 0; m < 3; m++) {
                    lv_obj_t *mc = lv_obj_create(mrow);
                    lv_obj_remove_style_all(mc);
                    lv_obj_set_flex_grow(mc, 1);
                    lv_obj_set_height(mc, LV_SIZE_CONTENT);
                    lv_obj_set_flex_flow(mc, LV_FLEX_FLOW_COLUMN);
                    lv_obj_set_flex_align(mc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                    lv_obj_set_style_pad_row(mc, 4, 0);

                    lv_obj_t *rbox = lv_obj_create(mc);
                    lv_obj_remove_style_all(rbox);
                    lv_obj_set_size(rbox, ring_sz, ring_sz);

                    lv_obj_t *arc = lv_arc_create(rbox);
                    lv_obj_set_size(arc, ring_sz, ring_sz);
                    lv_obj_center(arc);
                    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
                    lv_obj_set_style_border_width(arc, 0, 0);
                    lv_obj_set_style_pad_all(arc, 0, 0);
                    lv_arc_set_rotation(arc, 270);
                    lv_arc_set_bg_angles(arc, 0, 360);
                    lv_arc_set_range(arc, 0, 100);
                    lv_arc_set_value(arc, 0);
                    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
                    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_set_style_arc_width(arc, arc_w, LV_PART_MAIN);
                    lv_obj_set_style_arc_width(arc, arc_w, LV_PART_INDICATOR);
                    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
                    lv_obj_set_style_arc_color(arc, lv_color_hex(thm()->surface_highest), LV_PART_MAIN);
                    lv_obj_set_style_arc_color(arc, lv_color_hex(seed()->primary), LV_PART_INDICATOR);
                    *arc_ptrs[m] = arc;

                    lv_obj_t *center_col = lv_obj_create(rbox);
                    lv_obj_remove_style_all(center_col);
                    lv_obj_set_size(center_col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
                    lv_obj_set_flex_flow(center_col, LV_FLEX_FLOW_COLUMN);
                    lv_obj_set_flex_align(center_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                    lv_obj_set_style_pad_row(center_col, 1, 0);
                    lv_obj_center(center_col);

                    *val_ptrs[m] = lv_label_create(center_col);
                    lv_obj_add_style(*val_ptrs[m], &g.st_heading, 0);
                    lv_obj_set_style_text_font(*val_ptrs[m], pct_font, 0);
                    lv_label_set_text(*val_ptrs[m], "-");

                    lv_obj_t *tl = lv_label_create(center_col);
                    lv_obj_add_style(tl, &g.st_muted, 0);
                    lv_label_set_text(tl, mlbls[m]);

                    *cap_ptrs[m] = lv_label_create(mc);
                    lv_obj_add_style(*cap_ptrs[m], &g.st_body, 0);
                    lv_obj_set_style_pad_top(*cap_ptrs[m], 4, 0);
                    lv_label_set_text(*cap_ptrs[m], (m == 0) ? "-" : "-/- GB");

                    *sub_ptrs[m] = lv_label_create(mc);
                    lv_obj_add_style(*sub_ptrs[m], &g.st_muted, 0);
                    lv_label_set_text(*sub_ptrs[m], "Menunggu");
                }

                /* Bottom Strip: Suhu & Uptime */
                lv_obj_t *foot = lv_obj_create(card);
                lv_obj_remove_style_all(foot);
                lv_obj_set_size(foot, LV_PCT(100), 60);
                lv_obj_set_flex_flow(foot, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_column(foot, 10, 0);

                const char *ftitles[2] = { "Suhu", "Uptime" };
                lv_obj_t **fptrs[2] = { &ui->temp_lbl, &ui->uptime_lbl };
                for (int f = 0; f < 2; f++) {
                    lv_obj_t *ft = lv_obj_create(foot);
                    lv_obj_remove_style_all(ft);
                    lv_obj_add_style(ft, &g.st_card_high, 0);
                    lv_obj_set_flex_grow(ft, 1);
                    lv_obj_set_height(ft, LV_PCT(100));
                    lv_obj_set_flex_flow(ft, LV_FLEX_FLOW_COLUMN);
                    lv_obj_set_flex_align(ft, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
                    lv_obj_set_style_pad_row(ft, 4, 0);

                    lv_obj_t *fl = lv_label_create(ft);
                    lv_obj_add_style(fl, &g.st_muted, 0);
                    lv_label_set_text(fl, ftitles[f]);

                    *fptrs[f] = lv_label_create(ft);
                    lv_obj_add_style(*fptrs[f], &g.st_heading, 0);
                    lv_label_set_text(*fptrs[f], "-");
                }

                ui->card = card;
                ui->badge = bd;
                ui->badge_lbl = bl;
            }
        }
    }

    refresh_ha_ui();
}

static void build_nav_rail(lv_obj_t *scr)
{
    lv_obj_t *rail = lv_obj_create(scr);
    lv_obj_remove_style_all(rail);
    lv_obj_add_style(rail, &g.st_rail, 0);
    lv_obj_set_size(rail, 88, LV_PCT(100));

    lv_obj_t *logo_box = lv_obj_create(rail);
    lv_obj_remove_style_all(logo_box);
    lv_obj_set_size(logo_box, 48, 48);
    lv_obj_set_pos(logo_box, 20, 10);
    g.rail_logo_shape = m3_shape_create(logo_box, M3_SHAPE_COOKIE9, false, 44, seed()->primary_container);
    lv_obj_center(g.rail_logo_shape);
    g.rail_logo_icon = lv_label_create(logo_box);
    lv_label_set_text(g.rail_logo_icon, LV_SYMBOL_POWER);
    lv_obj_set_style_text_font(g.rail_logo_icon, &lv_font_montserrat_20, 0);
    lv_obj_center(g.rail_logo_icon);

    lv_obj_t *lt = lv_label_create(rail);
    lv_obj_add_style(lt, &g.st_muted, 0);
    lv_label_set_text(lt, "BochiX");
    lv_obj_set_pos(lt, 22, 60);

    int32_t rail_y0 = g.show_install_tab ? 74 : 78;
    int32_t rail_step = g.show_install_tab ? 68 : 74;
    int32_t rail_h = g.show_install_tab ? 60 : 64;

    g.nav_indicator = lv_obj_create(rail);
    lv_obj_remove_style_all(g.nav_indicator);
    lv_obj_set_size(g.nav_indicator, 64, 36);
    lv_obj_set_pos(g.nav_indicator, 12, rail_y0 + 4);
    lv_obj_set_style_radius(g.nav_indicator, 18, 0);
    lv_obj_set_style_bg_opa(g.nav_indicator, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g.nav_indicator, 2, 0);
    lv_obj_remove_flag(g.nav_indicator, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < NUM_TABS; i++) {
        if (i == 8 && !g.show_install_tab) continue;
        lv_obj_t *btn = lv_button_create(rail);
        lv_obj_remove_style_all(btn);
        lv_obj_add_style(btn, &g.st_focus, LV_STATE_FOCUS_KEY);
        lv_obj_set_size(btn, 80, rail_h);
        lv_obj_set_pos(btn, 4, rail_y0 + i * rail_step);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(btn, 4, 0);
        lv_obj_add_event_cb(btn, on_tab_click, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        if (g.group) lv_group_add_obj(g.group, btn);

        lv_obj_t *ic = lv_label_create(btn);
        lv_label_set_text(ic, TAB_ICONS[i]);
        lv_obj_set_style_text_font(ic, &lv_font_montserrat_20, 0);

        lv_obj_t *lb = lv_label_create(btn);
        lv_label_set_text(lb, TAB_NAMES[i]);
        lv_obj_set_style_text_font(lb, &lv_font_montserrat_12, 0);

        g.nav_btns[i] = btn;
        g.nav_icons[i] = ic;
        g.nav_lbls[i] = lb;
    }
}

static void build_topbar(lv_obj_t *main_col)
{
    lv_obj_t *bar = lv_obj_create(main_col);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 50);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.page_title_lbl = lv_label_create(bar);
    lv_obj_add_style(g.page_title_lbl, &g.st_title, 0);
    lv_label_set_text(g.page_title_lbl, TAB_TITLES[0]);

    lv_obj_t *right = lv_obj_create(bar);
    lv_obj_remove_style_all(right);
    lv_obj_set_size(right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, 10, 0);

    g.wifi_chip_btn = make_btn(right, LV_SYMBOL_WIFI " Wi-Fi", &g.st_btn, 44, on_wifi_jump, NULL, &g.wifi_chip_lbl);
    make_btn(right, LV_SYMBOL_POWER " Daya", &g.st_btn, 44, on_open_power, NULL, NULL);

    lv_obj_t *clk = lv_obj_create(right);
    lv_obj_remove_style_all(clk);
    lv_obj_add_style(clk, &g.st_chip, 0);
    lv_obj_set_size(clk, 76, 44);
    g.clock_lbl = lv_label_create(clk);
    lv_obj_set_style_text_font(g.clock_lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(g.clock_lbl);
}

static lv_obj_t *make_slider_row(lv_obj_t *parent, const char *label, int32_t min, int32_t max,
                                 int32_t init_v, const char *fmt_val, int which,
                                 lv_obj_t **sl_out, lv_obj_t **val_out, lv_obj_t **name_out)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 2, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    lv_obj_t *hdr = lv_obj_create(box);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *l = lv_label_create(hdr);
    lv_obj_add_style(l, &g.st_body, 0);
    lv_label_set_text(l, label);

    lv_obj_t *v = lv_label_create(hdr);
    lv_obj_add_style(v, &g.st_heading, 0);
    lv_label_set_text(v, fmt_val);

    lv_obj_t *wrap = lv_obj_create(box);
    lv_obj_remove_style_all(wrap);
    lv_obj_set_size(wrap, LV_PCT(100), 44);
    lv_obj_set_style_pad_hor(wrap, 16, 0);
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_flag(wrap, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    lv_obj_t *sl = lv_slider_create(wrap);
    lv_obj_set_size(sl, LV_PCT(100), 14);
    lv_obj_center(sl);
    lv_obj_set_style_radius(sl, 7, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 7, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(sl, 10, LV_PART_KNOB);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_ext_click_area(sl, 18);
    lv_obj_remove_flag(sl, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(sl, LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_style(sl, &g.st_focus, LV_STATE_FOCUS_KEY);
    lv_slider_set_range(sl, min, max);
    lv_slider_set_value(sl, init_v, LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, on_slider_ev, LV_EVENT_PRESSED, (void *)(uintptr_t)which);
    lv_obj_add_event_cb(sl, on_slider_ev, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)which);
    lv_obj_add_event_cb(sl, on_slider_ev, LV_EVENT_RELEASED, (void *)(uintptr_t)which);
    if (g.group) lv_group_add_obj(g.group, sl);

    if (sl_out)   *sl_out   = sl;
    if (val_out)  *val_out  = v;
    if (name_out) *name_out = l;
    return box;
}

static void build_tab_beranda(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tab, 14, 0);
    g.tab_views[0] = tab;

    /* COL 1 (432px): Adegan Cepat + Dynamic Perangkat Grid */
    lv_obj_t *col1 = lv_obj_create(tab);
    lv_obj_remove_style_all(col1);
    lv_obj_set_size(col1, 432, LV_PCT(100));
    lv_obj_set_flex_flow(col1, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col1, 14, 0);

    lv_obj_t *sc_card = lv_obj_create(col1);
    lv_obj_remove_style_all(sc_card);
    lv_obj_add_style(sc_card, &g.st_card, 0);
    lv_obj_set_size(sc_card, LV_PCT(100), 112);
    lv_obj_set_flex_flow(sc_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sc_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *sct = lv_label_create(sc_card);
    lv_obj_add_style(sct, &g.st_heading, 0);
    lv_label_set_text(sct, "Adegan Cepat");

    g.scene_row = lv_obj_create(sc_card);
    lv_obj_remove_style_all(g.scene_row);
    lv_obj_set_size(g.scene_row, LV_PCT(100), 48);
    lv_obj_set_flex_flow(g.scene_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g.scene_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(g.scene_row, 6, 0);

    g.home_dev_grid = lv_obj_create(col1);
    lv_obj_remove_style_all(g.home_dev_grid);
    lv_obj_set_width(g.home_dev_grid, LV_PCT(100));
    lv_obj_set_flex_grow(g.home_dev_grid, 1);
    lv_obj_set_flex_flow(g.home_dev_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g.home_dev_grid, 12, 0);
    lv_obj_set_style_pad_row(g.home_dev_grid, 12, 0);
    lv_obj_set_scroll_dir(g.home_dev_grid, LV_DIR_VER);

    /* COL 2 (464px): Waktu, Cuaca Haurpanggung & Status + Pencahayaan Bardi & Volume PC */
    lv_obj_t *col2 = lv_obj_create(tab);
    lv_obj_remove_style_all(col2);
    lv_obj_set_size(col2, 464, LV_PCT(100));
    lv_obj_set_flex_flow(col2, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col2, 14, 0);

    lv_obj_t *hub_card = lv_obj_create(col2);
    lv_obj_remove_style_all(hub_card);
    lv_obj_add_style(hub_card, &g.st_card, 0);
    lv_obj_set_size(hub_card, LV_PCT(100), 426);
    lv_obj_set_flex_flow(hub_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(hub_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *hub_hdr = lv_obj_create(hub_card);
    lv_obj_remove_style_all(hub_hdr);
    lv_obj_set_size(hub_hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hub_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hub_hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ht = lv_label_create(hub_hdr);
    lv_obj_add_style(ht, &g.st_heading, 0);
    lv_label_set_text(ht, "Waktu, Cuaca & Status Rumah");

    g.hub_ntp_badge = lv_obj_create(hub_hdr);
    lv_obj_remove_style_all(g.hub_ntp_badge);
    lv_obj_set_size(g.hub_ntp_badge, 84, 26);
    lv_obj_set_style_radius(g.hub_ntp_badge, 13, 0);
    lv_obj_set_style_bg_opa(g.hub_ntp_badge, LV_OPA_COVER, 0);
    g.hub_ntp_lbl = lv_label_create(g.hub_ntp_badge);
    lv_obj_set_style_text_font(g.hub_ntp_lbl, &lv_font_montserrat_12, 0);
    lv_label_set_text(g.hub_ntp_lbl, "Lokal");
    lv_obj_center(g.hub_ntp_lbl);

    /* Clock + Sunny12 motif */
    lv_obj_t *clk_row = lv_obj_create(hub_card);
    lv_obj_remove_style_all(clk_row);
    lv_obj_set_size(clk_row, LV_PCT(100), 96);
    lv_obj_set_flex_flow(clk_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clk_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(clk_row, 16, 0);

    lv_obj_t *sbox = lv_obj_create(clk_row);
    lv_obj_remove_style_all(sbox);
    lv_obj_set_size(sbox, 84, 84);
    g.hub_shape = m3_shape_create(sbox, M3_SHAPE_SUNNY12, true, 80, seed()->primary_container);
    lv_obj_center(g.hub_shape);
    g.hub_icon_lbl = lv_label_create(sbox);
    lv_label_set_text(g.hub_icon_lbl, LV_SYMBOL_HOME);
    lv_obj_set_style_text_font(g.hub_icon_lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(g.hub_icon_lbl);

    lv_obj_t *clk_txt = lv_obj_create(clk_row);
    lv_obj_remove_style_all(clk_txt);
    lv_obj_set_flex_grow(clk_txt, 1);
    lv_obj_set_height(clk_txt, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(clk_txt, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(clk_txt, 2, 0);

    g.hub_clock_lbl = lv_label_create(clk_txt);
    lv_obj_set_style_text_font(g.hub_clock_lbl, &lv_font_montserrat_48, 0);
    lv_label_set_text(g.hub_clock_lbl, "00:00");

    g.hub_date_lbl = lv_label_create(clk_txt);
    lv_obj_add_style(g.hub_date_lbl, &g.st_muted, 0);
    lv_label_set_text(g.hub_date_lbl, "Menunggu sinkronisasi...");

    /* Live Weather Strip (Haurpanggung, Garut) */
    lv_obj_t *wbox = lv_obj_create(hub_card);
    lv_obj_remove_style_all(wbox);
    lv_obj_add_style(wbox, &g.st_card_high, 0);
    lv_obj_set_size(wbox, LV_PCT(100), 68);
    lv_obj_set_style_pad_hor(wbox, 14, 0);
    lv_obj_set_style_pad_ver(wbox, 8, 0);
    lv_obj_set_flex_flow(wbox, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wbox, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *wl = lv_obj_create(wbox);
    lv_obj_remove_style_all(wl);
    lv_obj_set_flex_grow(wl, 1);
    lv_obj_set_height(wl, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(wl, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(wl, 2, 0);

    g.hub_weather_loc_lbl = lv_label_create(wl);
    lv_obj_add_style(g.hub_weather_loc_lbl, &g.st_heading, 0);
    lv_label_set_text(g.hub_weather_loc_lbl, "Haurpanggung, Garut");

    g.hub_weather_desc_lbl = lv_label_create(wl);
    lv_obj_add_style(g.hub_weather_desc_lbl, &g.st_muted, 0);
    lv_label_set_text(g.hub_weather_desc_lbl, "Memuat cuaca...");

    g.hub_weather_temp_lbl = lv_label_create(wbox);
    lv_obj_set_style_text_font(g.hub_weather_temp_lbl, &lv_font_montserrat_24, 0);
    lv_label_set_text(g.hub_weather_temp_lbl, "--.- C");

    /* 3 Real Home Status Pills */
    lv_obj_t *stat_row = lv_obj_create(hub_card);
    lv_obj_remove_style_all(stat_row);
    lv_obj_set_size(stat_row, LV_PCT(100), 68);
    lv_obj_set_flex_flow(stat_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(stat_row, 10, 0);

    const char *st_titles[3] = { "Perangkat", "Daya PZEM", "Home Assistant" };
    lv_obj_t **st_ptrs[3] = { &g.hub_stat_active_lbl, &g.hub_stat_watt_lbl, &g.hub_stat_ha_lbl };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *sc = lv_obj_create(stat_row);
        lv_obj_remove_style_all(sc);
        lv_obj_add_style(sc, &g.st_card_high, 0);
        lv_obj_set_flex_grow(sc, 1);
        lv_obj_set_height(sc, LV_PCT(100));
        lv_obj_set_style_pad_all(sc, 10, 0);
        lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(sc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(sc, 4, 0);

        lv_obj_t *stl = lv_label_create(sc);
        lv_obj_add_style(stl, &g.st_muted, 0);
        lv_label_set_text(stl, st_titles[i]);

        *st_ptrs[i] = lv_label_create(sc);
        lv_obj_add_style(*st_ptrs[i], &g.st_heading, 0);
        lv_label_set_text(*st_ptrs[i], "-");
    }

    /* Quick Actions */
    lv_obj_t *mrow = lv_obj_create(hub_card);
    lv_obj_remove_style_all(mrow);
    lv_obj_set_size(mrow, LV_PCT(100), 50);
    lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(mrow, 8, 0);

    lv_obj_t *bm_off = make_btn(mrow, "Matikan Semua", &g.st_btn, 48, on_master_all_off, NULL, NULL);
    lv_obj_set_flex_grow(bm_off, 12);
    lv_obj_t *bm_ntp = make_btn(mrow, "Sync Jam", &g.st_btn_primary, 48, on_ntp_sync_btn, NULL, NULL);
    lv_obj_set_flex_grow(bm_ntp, 9);
    lv_obj_t *bm_ref = make_btn(mrow, "Muat Ulang", &g.st_btn, 48, on_reload_all_btn, NULL, NULL);
    lv_obj_set_flex_grow(bm_ref, 10);

    /* Pencahayaan Bardi & Volume PC card */
    lv_obj_t *la_card = lv_obj_create(col2);
    lv_obj_remove_style_all(la_card);
    lv_obj_add_style(la_card, &g.st_card, 0);
    lv_obj_set_width(la_card, LV_PCT(100));
    lv_obj_set_flex_grow(la_card, 1);
    lv_obj_set_flex_flow(la_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(la_card, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_remove_flag(la_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lat = lv_label_create(la_card);
    lv_obj_add_style(lat, &g.st_heading, 0);
    lv_label_set_text(lat, "Pencahayaan & Volume PC");

    make_slider_row(la_card, "Lampu Bardi", 0, 100, 0, "-", 1,
                    &g.bright_slider, &g.bright_val_lbl, &g.bright_name_lbl);
    make_slider_row(la_card, "Volume PC", 0, 100, 0, "-", 2,
                    &g.vol_slider, &g.vol_val_lbl, &g.vol_name_lbl);

    g.slider_hint_lbl = lv_label_create(la_card);
    lv_obj_add_style(g.slider_hint_lbl, &g.st_muted, 0);
    lv_obj_set_width(g.slider_hint_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.slider_hint_lbl, LV_LABEL_LONG_DOT);

    /* COL 3 (flex grow): Sensor Utama + Kurva Penggunaan Daya (Watt) + Log Aktivitas */
    lv_obj_t *col3 = lv_obj_create(tab);
    lv_obj_remove_style_all(col3);
    lv_obj_set_flex_grow(col3, 1);
    lv_obj_set_height(col3, LV_PCT(100));
    lv_obj_set_flex_flow(col3, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col3, 14, 0);

    lv_obj_t *sen_card = lv_obj_create(col3);
    lv_obj_remove_style_all(sen_card);
    lv_obj_add_style(sen_card, &g.st_card, 0);
    lv_obj_set_size(sen_card, LV_PCT(100), 216);
    lv_obj_set_flex_flow(sen_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sen_card, 10, 0);

    lv_obj_t *sent = lv_label_create(sen_card);
    lv_obj_add_style(sent, &g.st_heading, 0);
    lv_label_set_text(sent, "Sensor Utama");

    lv_obj_t *sgrid = lv_obj_create(sen_card);
    lv_obj_remove_style_all(sgrid);
    lv_obj_set_size(sgrid, LV_PCT(100), 152);
    lv_obj_set_flex_flow(sgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(sgrid, 10, 0);
    lv_obj_set_style_pad_row(sgrid, 10, 0);

    const m3_shape_t s_shapes[4] = { M3_SHAPE_COOKIE9, M3_SHAPE_ARCH, M3_SHAPE_CLOVER4, M3_SHAPE_SOFT_BURST };
    const char *s_lbls[4] = { "Daya", "Tegangan", "Arus", "Energi" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *tile = lv_obj_create(sgrid);
        lv_obj_remove_style_all(tile);
        lv_obj_add_style(tile, &g.st_card_high, 0);
        lv_obj_set_size(tile, 136, 70);
        lv_obj_set_style_pad_all(tile, 8, 0);
        lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(tile, 8, 0);

        lv_obj_t *sb = lv_obj_create(tile);
        lv_obj_remove_style_all(sb);
        lv_obj_set_size(sb, 44, 44);
        g.sensor_shapes[i] = m3_shape_create(sb, s_shapes[i], false, 42, seed()->primary_container);
        lv_obj_center(g.sensor_shapes[i]);
        g.sensor_val_lbls[i] = lv_label_create(sb);
        lv_obj_set_style_text_font(g.sensor_val_lbls[i], &lv_font_montserrat_12, 0);
        lv_label_set_text(g.sensor_val_lbls[i], "-");
        lv_obj_center(g.sensor_val_lbls[i]);

        lv_obj_t *col = lv_obj_create(tile);
        lv_obj_remove_style_all(col);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        g.sensor_name_lbls[i] = lv_label_create(col);
        lv_obj_add_style(g.sensor_name_lbls[i], &g.st_body, 0);
        lv_label_set_text(g.sensor_name_lbls[i], s_lbls[i]);
        g.sensor_sub_lbls[i] = lv_label_create(col);
        lv_obj_add_style(g.sensor_sub_lbls[i], &g.st_muted, 0);
        lv_label_set_text(g.sensor_sub_lbls[i], "-");
    }

    /* Kurva Penggunaan Daya (Watt) */
    lv_obj_t *pw_card = lv_obj_create(col3);
    lv_obj_remove_style_all(pw_card);
    lv_obj_add_style(pw_card, &g.st_card, 0);
    lv_obj_set_size(pw_card, LV_PCT(100), 178);
    lv_obj_set_flex_flow(pw_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pw_card, 6, 0);

    lv_obj_t *pwh = lv_obj_create(pw_card);
    lv_obj_remove_style_all(pwh);
    lv_obj_set_size(pwh, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pwh, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pwh, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *pwt = lv_label_create(pwh);
    lv_obj_add_style(pwt, &g.st_heading, 0);
    lv_label_set_text(pwt, "Penggunaan Daya (Watt)");

    g.watt_now_lbl = lv_label_create(pwh);
    lv_obj_add_style(g.watt_now_lbl, &g.st_heading, 0);
    lv_label_set_text(g.watt_now_lbl, "-");

    g.watt_sub_lbl = lv_label_create(pw_card);
    lv_obj_add_style(g.watt_sub_lbl, &g.st_muted, 0);
    lv_label_set_text(g.watt_sub_lbl, "Atur sensor PZEM di :8080");

    g.watt_chart = lv_chart_create(pw_card);
    lv_obj_set_width(g.watt_chart, LV_PCT(100));
    lv_obj_set_flex_grow(g.watt_chart, 1);
    lv_chart_set_type(g.watt_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(g.watt_chart, BX_WATT_HIST_LEN);
    lv_chart_set_range(g.watt_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(g.watt_chart, 3, 0);
    lv_obj_set_style_line_width(g.watt_chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_size(g.watt_chart, 0, 0, LV_PART_INDICATOR);
    g.watt_ser = lv_chart_add_series(g.watt_chart, lv_color_hex(seed()->primary), LV_CHART_AXIS_PRIMARY_Y);

    /* Log Aktivitas */
    lv_obj_t *log_card = lv_obj_create(col3);
    lv_obj_remove_style_all(log_card);
    lv_obj_add_style(log_card, &g.st_card, 0);
    lv_obj_set_width(log_card, LV_PCT(100));
    lv_obj_set_flex_grow(log_card, 1);
    lv_obj_set_flex_flow(log_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(log_card, 6, 0);

    lv_obj_t *lgt = lv_label_create(log_card);
    lv_obj_add_style(lgt, &g.st_heading, 0);
    lv_label_set_text(lgt, "Log Aktivitas");

    for (int i = 0; i < MAX_LOGS; i++) {
        lv_obj_t *r = lv_obj_create(log_card);
        lv_obj_remove_style_all(r);
        lv_obj_add_style(r, &g.st_card_high, 0);
        lv_obj_set_size(r, LV_PCT(100), 34);
        lv_obj_set_style_radius(r, 12, 0);
        lv_obj_set_style_pad_hor(r, 10, 0);
        lv_obj_set_style_pad_ver(r, 4, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        g.log_text_lbls[i] = lv_label_create(r);
        lv_obj_add_style(g.log_text_lbls[i], &g.st_muted, 0);
        lv_label_set_long_mode(g.log_text_lbls[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(g.log_text_lbls[i], 215);

        g.log_time_lbls[i] = lv_label_create(r);
        lv_obj_add_style(g.log_time_lbls[i], &g.st_muted, 0);

        g.log_rows[i] = r;
    }
}

static void build_tab_ruangan(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tab, 14, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[1] = tab;

    g.room_filter_row = lv_obj_create(tab);
    lv_obj_remove_style_all(g.room_filter_row);
    lv_obj_set_size(g.room_filter_row, LV_PCT(100), 48);
    lv_obj_set_flex_flow(g.room_filter_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(g.room_filter_row, 10, 0);

    g.room_dev_grid = lv_obj_create(tab);
    lv_obj_remove_style_all(g.room_dev_grid);
    lv_obj_set_width(g.room_dev_grid, LV_PCT(100));
    lv_obj_set_flex_grow(g.room_dev_grid, 1);
    lv_obj_set_flex_flow(g.room_dev_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g.room_dev_grid, 16, 0);
    lv_obj_set_style_pad_row(g.room_dev_grid, 16, 0);
    lv_obj_set_scroll_dir(g.room_dev_grid, LV_DIR_VER);
}

static void build_tab_otomasi(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(tab, 16, 0);
    lv_obj_set_style_pad_row(tab, 16, 0);
    lv_obj_set_scroll_dir(tab, LV_DIR_VER);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[2] = tab;
    g.auto_grid = tab;
}

static void build_tab_energi(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tab, 16, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[3] = tab;

    lv_obj_t *top = lv_obj_create(tab);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), 148);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(top, 14, 0);

    const char *titles[4] = { "Daya Aktif", "Tegangan", "Arus Listrik", "Total Energi" };
    const char *subs[4]   = { "Sensor PZEM (Watt)", "Jala-jala PLN (Volt)", "Beban saat ini (Ampere)", "Akumulasi (kWh)" };
    lv_obj_t **ptrs[4]    = { &g.en_watt_lbl, &g.en_volt_lbl, &g.en_amp_lbl, &g.en_kwh_lbl };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *c = lv_obj_create(top);
        lv_obj_remove_style_all(c);
        lv_obj_add_style(c, &g.st_card, 0);
        lv_obj_set_flex_grow(c, 1);
        lv_obj_set_height(c, LV_PCT(100));
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

        lv_obj_t *l1 = lv_label_create(c);
        lv_obj_add_style(l1, &g.st_body, 0);
        lv_label_set_text(l1, titles[i]);

        *ptrs[i] = lv_label_create(c);
        lv_obj_set_style_text_font(*ptrs[i], &lv_font_montserrat_32, 0);
        lv_label_set_text(*ptrs[i], "-");

        lv_obj_t *l3 = lv_label_create(c);
        lv_obj_add_style(l3, &g.st_muted, 0);
        lv_label_set_text(l3, subs[i]);
    }

    lv_obj_t *chart_card = lv_obj_create(tab);
    lv_obj_remove_style_all(chart_card);
    lv_obj_add_style(chart_card, &g.st_card, 0);
    lv_obj_set_width(chart_card, LV_PCT(100));
    lv_obj_set_flex_grow(chart_card, 1);
    lv_obj_set_flex_flow(chart_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(chart_card, 12, 0);

    lv_obj_t *chdr = lv_obj_create(chart_card);
    lv_obj_remove_style_all(chdr);
    lv_obj_set_size(chdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(chdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ct = lv_label_create(chdr);
    lv_obj_add_style(ct, &g.st_heading, 0);
    lv_label_set_text(ct, "Riwayat Penggunaan Daya Real-Time (24 Sampel Watt)");

    make_btn(chdr, "Muat Ulang", &g.st_btn, 44, on_reload_all_btn, NULL, NULL);

    g.en_chart = lv_chart_create(chart_card);
    lv_obj_set_width(g.en_chart, LV_PCT(100));
    lv_obj_set_flex_grow(g.en_chart, 1);
    lv_chart_set_type(g.en_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(g.en_chart, BX_WATT_HIST_LEN);
    lv_chart_set_range(g.en_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(g.en_chart, 4, 6);
    lv_obj_set_style_line_width(g.en_chart, 4, LV_PART_ITEMS);
    lv_obj_set_style_size(g.en_chart, 8, 8, LV_PART_INDICATOR);
    g.en_ser = lv_chart_add_series(g.en_chart, lv_color_hex(seed()->primary), LV_CHART_AXIS_PRIMARY_Y);

    g.en_hint_lbl = lv_label_create(chart_card);
    lv_obj_add_style(g.en_hint_lbl, &g.st_muted, 0);
    lv_obj_set_width(g.en_hint_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.en_hint_lbl, LV_LABEL_LONG_WRAP);
}

/* ==================== Tab 4: Server & Kontrol PC ==================== */

static void refresh_server_tab(void)
{
    if (!g.pc_name_lbl) return;
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    const bochix_config_t *c = &g.ha_snap.cfg;
    char buf[96];

    lv_label_set_text(g.pc_name_lbl, c->pc.name[0] ? c->pc.name : "PC Utama");
    bool on = g.ha_snap.pc_status_valid && g.ha_snap.pc_online;
    m3_shape_set(g.pc_shape, on ? M3_SHAPE_CLOVER4 : M3_SHAPE_SQUARE, false,
                 on ? sd->primary : sf->surface_highest);
    lv_obj_set_style_text_color(g.pc_icon_lbl, lv_color_hex(on ? sd->on_primary : sf->text_secondary), 0);

    if (g.ha_snap.pc_status_valid) {
        lv_obj_set_style_bg_color(g.pc_badge, lv_color_hex(on ? sf->ok_bg : sf->surface_highest), 0);
        lv_obj_set_style_text_color(g.pc_badge_lbl, lv_color_hex(on ? sf->ok_fg : sf->text_secondary), 0);
        lv_label_set_text(g.pc_badge_lbl, on ? "ONLINE" : "OFFLINE");
    } else {
        lv_obj_set_style_bg_color(g.pc_badge, lv_color_hex(sf->surface_highest), 0);
        lv_obj_set_style_text_color(g.pc_badge_lbl, lv_color_hex(sf->text_secondary), 0);
        lv_label_set_text(g.pc_badge_lbl, c->pc.wol_entity[0] ? "Menunggu" : "Siaga");
    }

    if (on) {
        snprintf(buf, sizeof(buf), "PC aktif  |  Terpisah dari Matikan Semua Beranda");
    } else {
        snprintf(buf, sizeof(buf), "PC mati/tidur  |  Ketuk Nyalakan (WoL) untuk menghidupkan");
    }
    lv_label_set_text(g.pc_sub_lbl, buf);

    /* Sync PC Volume Slider in Kontrol PC card */
    if (!g.pc_vol_dragging && g.pc_vol_slider && g.pc_vol_val_lbl) {
        if (g.ha_snap.vol_slider_valid) {
            lv_slider_set_value(g.pc_vol_slider, g.ha_snap.vol_slider_pct, LV_ANIM_OFF);
            snprintf(buf, sizeof(buf), g.ha_snap.media.muted ? "Bisu" : "%d%%", g.ha_snap.vol_slider_pct);
            lv_label_set_text(g.pc_vol_val_lbl, buf);
        } else {
            lv_slider_set_value(g.pc_vol_slider, 0, LV_ANIM_OFF);
            lv_label_set_text(g.pc_vol_val_lbl, "-");
        }
    }

    /* Refresh Media Player PC Card */
    if (g.media_title_lbl) {
        const bx_media_state_t *md = &g.ha_snap.media;
        bool has_track = md->valid && md->title[0];
        if (g.media_shape) {
            m3_shape_recolor(g.media_shape, md->playing ? sd->primary_container : sf->surface_highest);
        }
        if (g.media_icon_lbl) {
            lv_obj_set_style_text_color(g.media_icon_lbl,
                lv_color_hex(md->playing ? sd->on_primary_container : sf->text_secondary), 0);
        }
        if (md->playing) {
            lv_obj_set_style_bg_color(g.media_badge, lv_color_hex(sf->ok_bg), 0);
            lv_obj_set_style_text_color(g.media_badge_lbl, lv_color_hex(sf->ok_fg), 0);
            lv_label_set_text(g.media_badge_lbl, "Memutar");
        } else if (md->paused) {
            lv_obj_set_style_bg_color(g.media_badge, lv_color_hex(sd->primary_container), 0);
            lv_obj_set_style_text_color(g.media_badge_lbl, lv_color_hex(sd->on_primary_container), 0);
            lv_label_set_text(g.media_badge_lbl, "Dijeda");
        } else {
            lv_obj_set_style_bg_color(g.media_badge, lv_color_hex(sf->surface_highest), 0);
            lv_obj_set_style_text_color(g.media_badge_lbl, lv_color_hex(sf->text_secondary), 0);
            lv_label_set_text(g.media_badge_lbl, md->valid ? "Siaga" : "Offline");
        }

        if (has_track) {
            lv_label_set_text(g.media_title_lbl, md->title);
            if (md->artist[0] && md->album[0] && strcmp(md->artist, md->album) != 0 && strcmp(md->title, md->album) != 0) {
                snprintf(buf, sizeof(buf), "%.42s  |  %.42s", md->artist, md->album);
                lv_label_set_text(g.media_artist_lbl, buf);
            } else if (md->artist[0]) {
                lv_label_set_text(g.media_artist_lbl, md->artist);
            } else if (md->album[0]) {
                lv_label_set_text(g.media_artist_lbl, md->album);
            } else {
                lv_label_set_text(g.media_artist_lbl, "Media PC Utama");
            }
        } else {
            lv_label_set_text(g.media_title_lbl, "Tidak ada media diputar");
            lv_label_set_text(g.media_artist_lbl,
                md->valid ? "Putar musik atau video di PC untuk kontrol di sini" : "Menunggu PC & HASS.Agent online");
        }

        if (has_track && md->duration_sec > 0.5) {
            int pos = (int)lround(md->position_sec);
            int dur = (int)lround(md->duration_sec);
            if (pos < 0) pos = 0;
            if (pos > dur) pos = dur;
            int pct = (dur > 0) ? (pos * 100 / dur) : 0;
            lv_bar_set_value(g.media_prog_bar, pct, LV_ANIM_OFF);
            snprintf(buf, sizeof(buf), "%d:%02d", pos / 60, pos % 60);
            lv_label_set_text(g.media_pos_lbl, buf);
            snprintf(buf, sizeof(buf), "%d:%02d", dur / 60, dur % 60);
            lv_label_set_text(g.media_dur_lbl, buf);
        } else {
            lv_bar_set_value(g.media_prog_bar, 0, LV_ANIM_OFF);
            lv_label_set_text(g.media_pos_lbl, "0:00");
            lv_label_set_text(g.media_dur_lbl, "0:00");
        }

        if (g.media_play_lbl) {
            lv_label_set_text(g.media_play_lbl, md->playing ? (LV_SYMBOL_PAUSE " Jeda") : (LV_SYMBOL_PLAY " Putar"));
        }
        if (g.media_mute_lbl) {
            lv_label_set_text(g.media_mute_lbl, md->muted ? (LV_SYMBOL_MUTE " Bisu") : (LV_SYMBOL_VOLUME_MAX " Suara"));
        }
    }

    for (int i = 0; i < g.srv_ui_count && i < c->server_count; i++) {
        const bx_server_state_t *ss = &g.ha_snap.servers[i];
        srv_card_ui_t *ui = &g.srv_cards[i];
        if (!ui->card) continue;

        bool srv_on = ss->status_valid ? ss->online : (ss->has_cpu || ss->has_ram);
        bool has_any = ss->status_valid || ss->has_cpu || ss->has_ram || ss->has_disk;

        if (!has_any) {
            lv_obj_set_style_bg_color(ui->badge, lv_color_hex(sf->surface_highest), 0);
            lv_obj_set_style_text_color(ui->badge_lbl, lv_color_hex(sf->text_secondary), 0);
            lv_label_set_text(ui->badge_lbl, "Siaga");
        } else if (srv_on) {
            lv_obj_set_style_bg_color(ui->badge, lv_color_hex(sf->ok_bg), 0);
            lv_obj_set_style_text_color(ui->badge_lbl, lv_color_hex(sf->ok_fg), 0);
            lv_label_set_text(ui->badge_lbl, "Online");
        } else {
            lv_obj_set_style_bg_color(ui->badge, lv_color_hex(sf->danger_bg), 0);
            lv_obj_set_style_text_color(ui->badge_lbl, lv_color_hex(sf->danger_fg), 0);
            lv_label_set_text(ui->badge_lbl, "Offline");
        }

        if (ss->has_cpu) {
            int32_t v = (int32_t)lround(ss->cpu_pct);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            lv_arc_set_value(ui->cpu_arc, v);
            lv_obj_set_style_arc_color(ui->cpu_arc,
                lv_color_hex(v >= 85 ? sf->danger_bg : sd->primary), LV_PART_INDICATOR);
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(ui->cpu_lbl, buf);
            lv_label_set_text(ui->cpu_cap_lbl, (v >= 85) ? "Tinggi" : (v >= 60 ? "Sibuk" : "Normal"));
            snprintf(buf, sizeof(buf), "%.1f%% beban", ss->cpu_pct);
            lv_label_set_text(ui->cpu_sub_lbl, buf);
        } else {
            lv_arc_set_value(ui->cpu_arc, 0);
            lv_obj_set_style_arc_color(ui->cpu_arc, lv_color_hex(sd->primary), LV_PART_INDICATOR);
            lv_label_set_text(ui->cpu_lbl, "-");
            lv_label_set_text(ui->cpu_cap_lbl, has_any && !srv_on ? "Offline" : "-");
            lv_label_set_text(ui->cpu_sub_lbl, has_any && !srv_on ? "Tidak aktif" : "Menunggu");
        }

        if (ss->has_ram) {
            int32_t v = (int32_t)lround(ss->ram_pct);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            lv_arc_set_value(ui->ram_arc, v);
            lv_obj_set_style_arc_color(ui->ram_arc,
                lv_color_hex(v >= 85 ? sf->danger_bg : sd->primary), LV_PART_INDICATOR);
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(ui->ram_lbl, buf);
        } else {
            lv_arc_set_value(ui->ram_arc, 0);
            lv_obj_set_style_arc_color(ui->ram_arc, lv_color_hex(sd->primary), LV_PART_INDICATOR);
            lv_label_set_text(ui->ram_lbl, "-");
        }
        if (ss->has_ram_used && ss->has_ram_total && ss->ram_total_gb > 0.0) {
            double rem = ss->ram_total_gb - ss->ram_used_gb;
            if (rem < 0.0) rem = 0.0;
            snprintf(buf, sizeof(buf), "%.1f/%.1f GB", ss->ram_used_gb, ss->ram_total_gb);
            lv_label_set_text(ui->ram_cap_lbl, buf);
            snprintf(buf, sizeof(buf), "Sisa %.1f GB", rem);
            lv_label_set_text(ui->ram_free_lbl, buf);
        } else {
            lv_label_set_text(ui->ram_cap_lbl, "-/- GB");
            lv_label_set_text(ui->ram_free_lbl, has_any && !srv_on ? "Offline" : "Menunggu");
        }

        if (ss->has_disk) {
            int32_t v = (int32_t)lround(ss->disk_pct);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            lv_arc_set_value(ui->disk_arc, v);
            lv_obj_set_style_arc_color(ui->disk_arc,
                lv_color_hex(v >= 85 ? sf->danger_bg : sd->primary), LV_PART_INDICATOR);
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
            lv_label_set_text(ui->disk_lbl, buf);
        } else {
            lv_arc_set_value(ui->disk_arc, 0);
            lv_obj_set_style_arc_color(ui->disk_arc, lv_color_hex(sd->primary), LV_PART_INDICATOR);
            lv_label_set_text(ui->disk_lbl, "-");
        }
        if (ss->has_disk_used && ss->has_disk_total && ss->disk_total_gb > 0.0) {
            double rem = ss->disk_total_gb - ss->disk_used_gb;
            if (rem < 0.0) rem = 0.0;
            if (ss->disk_total_gb >= 10.0)
                snprintf(buf, sizeof(buf), "%.0f/%.0f GB", ss->disk_used_gb, ss->disk_total_gb);
            else
                snprintf(buf, sizeof(buf), "%.1f/%.1f GB", ss->disk_used_gb, ss->disk_total_gb);
            lv_label_set_text(ui->disk_cap_lbl, buf);
            if (rem >= 10.0)
                snprintf(buf, sizeof(buf), "Sisa %.0f GB", rem);
            else
                snprintf(buf, sizeof(buf), "Sisa %.1f GB", rem);
            lv_label_set_text(ui->disk_free_lbl, buf);
        } else {
            lv_label_set_text(ui->disk_cap_lbl, "-/- GB");
            lv_label_set_text(ui->disk_free_lbl, has_any && !srv_on ? "Offline" : "Menunggu");
        }

        if (ss->has_temp) {
            snprintf(buf, sizeof(buf), "%.0f C", ss->temp_c);
            lv_label_set_text(ui->temp_lbl, buf);
        } else {
            lv_label_set_text(ui->temp_lbl, "-");
        }

        lv_label_set_text(ui->uptime_lbl, ss->has_uptime ? ss->uptime_str : "-");
    }
}

static void on_pc_wake_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.pc_shape) m3_anim_bounce_scale(g.pc_shape, 200, g.prefs.motion, 380);
    if (!g.ha_snap.cfg.pc.wol_entity[0]) {
        show_toast("Entity WoL PC belum diatur di :8080");
        return;
    }
    ha_client_pc_wake();
    add_log("Wake-on-LAN dikirim ke PC Utama", true);
}

static void on_pc_sleep_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.pc_shape) m3_anim_bounce_scale(g.pc_shape, 200, g.prefs.motion, 380);
    if (!g.ha_snap.cfg.pc.sleep_entity[0]) {
        show_toast("Entity Sleep PC belum diatur di :8080");
        return;
    }
    ha_client_pc_sleep();
    add_log("Perintah Sleep dikirim ke PC Utama", true);
}

static void on_pc_shut_ask(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (!g.ha_snap.cfg.pc.shutdown_entity[0]) {
        show_toast("Entity Shutdown PC belum diatur di :8080");
        return;
    }
    lv_obj_add_flag(g.pc_actions_row, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.pc_confirm_row, LV_OBJ_FLAG_HIDDEN);
}

static void on_pc_shut_cancel(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.pc_confirm_row, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.pc_actions_row, LV_OBJ_FLAG_HIDDEN);
}

static void on_pc_shut_yes(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.pc_confirm_row, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.pc_actions_row, LV_OBJ_FLAG_HIDDEN);
    ha_client_pc_shutdown();
    add_log("Perintah Shutdown dikirim ke PC Utama", true);
}

static void on_pc_vol_slider(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int v = (int)lv_slider_get_value(g.pc_vol_slider);
    if (code == LV_EVENT_PRESSING || code == LV_EVENT_VALUE_CHANGED) {
        g.pc_vol_dragging = true;
        if (g.pc_vol_val_lbl) {
            char b[16];
            snprintf(b, sizeof(b), "%d%%", v);
            lv_label_set_text(g.pc_vol_val_lbl, b);
        }
    } else if (code == LV_EVENT_RELEASED) {
        g.pc_vol_dragging = false;
        g.tap_count++;
        if (g.ha_snap.cfg.vol_slider_entity[0]) {
            ha_client_set_volume(v);
        } else {
            show_toast("Entity Volume PC belum diatur");
        }
    }
}

static void on_media_prev_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.media_shape) m3_anim_bounce_scale(g.media_shape, 200, g.prefs.motion, 320);
    if (!g.ha_snap.cfg.vol_slider_entity[0]) { show_toast("Media Player PC belum diatur"); return; }
    ha_client_media_prev();
}

static void on_media_play_pause_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.media_shape) m3_anim_bounce_scale(g.media_shape, 200, g.prefs.motion, 380);
    if (!g.ha_snap.cfg.vol_slider_entity[0]) { show_toast("Media Player PC belum diatur"); return; }
    ha_client_media_play_pause();
}

static void on_media_next_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (g.media_shape) m3_anim_bounce_scale(g.media_shape, 200, g.prefs.motion, 320);
    if (!g.ha_snap.cfg.vol_slider_entity[0]) { show_toast("Media Player PC belum diatur"); return; }
    ha_client_media_next();
}

static void on_media_mute_btn(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (!g.ha_snap.cfg.vol_slider_entity[0]) { show_toast("Media Player PC belum diatur"); return; }
    ha_client_media_toggle_mute();
}

static void build_tab_server(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tab, 14, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[4] = tab;

    /* Top Section (~268px): Split Row -> Kontrol PC Utama (Left) + Media Player PC (Right) */
    lv_obj_t *top_row = lv_obj_create(tab);
    lv_obj_remove_style_all(top_row);
    lv_obj_set_size(top_row, LV_PCT(100), 268);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(top_row, 14, 0);

    /* Left Card: Kontrol PC Utama (WoL / Sleep / Safe 2-Step Shutdown + Volume Slider) */
    lv_obj_t *pc_card = lv_obj_create(top_row);
    lv_obj_remove_style_all(pc_card);
    lv_obj_add_style(pc_card, &g.st_card, 0);
    lv_obj_set_size(pc_card, LV_PCT(46), LV_PCT(100));
    lv_obj_set_flex_flow(pc_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pc_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *pleft = lv_obj_create(pc_card);
    lv_obj_remove_style_all(pleft);
    lv_obj_set_size(pleft, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pleft, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pleft, 14, 0);

    lv_obj_t *sbox = lv_obj_create(pleft);
    lv_obj_remove_style_all(sbox);
    lv_obj_set_size(sbox, 54, 54);
    g.pc_shape = m3_shape_create(sbox, M3_SHAPE_SQUARE, false, 50, thm()->surface_highest);
    lv_obj_center(g.pc_shape);
    g.pc_icon_lbl = lv_label_create(sbox);
    lv_label_set_text(g.pc_icon_lbl, LV_SYMBOL_POWER);
    lv_obj_set_style_text_font(g.pc_icon_lbl, &lv_font_montserrat_20, 0);
    lv_obj_center(g.pc_icon_lbl);

    lv_obj_t *pcol = lv_obj_create(pleft);
    lv_obj_remove_style_all(pcol);
    lv_obj_set_flex_grow(pcol, 1);
    lv_obj_set_height(pcol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pcol, 4, 0);

    lv_obj_t *ptop = lv_obj_create(pcol);
    lv_obj_remove_style_all(ptop);
    lv_obj_set_size(ptop, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ptop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ptop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.pc_name_lbl = lv_label_create(ptop);
    lv_obj_add_style(g.pc_name_lbl, &g.st_title, 0);
    lv_label_set_text(g.pc_name_lbl, "PC Utama");

    g.pc_badge = lv_obj_create(ptop);
    lv_obj_remove_style_all(g.pc_badge);
    lv_obj_set_size(g.pc_badge, 84, 26);
    lv_obj_set_style_radius(g.pc_badge, 13, 0);
    lv_obj_set_style_bg_opa(g.pc_badge, LV_OPA_COVER, 0);
    g.pc_badge_lbl = lv_label_create(g.pc_badge);
    lv_obj_set_style_text_font(g.pc_badge_lbl, &lv_font_montserrat_12, 0);
    lv_label_set_text(g.pc_badge_lbl, "Siaga");
    lv_obj_center(g.pc_badge_lbl);

    g.pc_sub_lbl = lv_label_create(pcol);
    lv_obj_add_style(g.pc_sub_lbl, &g.st_muted, 0);
    lv_label_set_long_mode(g.pc_sub_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g.pc_sub_lbl, LV_PCT(100));
    lv_label_set_text(g.pc_sub_lbl, "Kontrol daya terpisah dari Matikan Semua Beranda");

    /* Middle: Power Action Buttons */
    g.pc_actions_row = lv_obj_create(pc_card);
    lv_obj_remove_style_all(g.pc_actions_row);
    lv_obj_set_size(g.pc_actions_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g.pc_actions_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(g.pc_actions_row, 10, 0);

    lv_obj_t *b_wol = make_btn(g.pc_actions_row, LV_SYMBOL_POWER " Nyalakan (WoL)", &g.st_btn_primary, 48, on_pc_wake_btn, NULL, NULL);
    lv_obj_set_flex_grow(b_wol, 2);
    lv_obj_t *b_slp = make_btn(g.pc_actions_row, "Sleep", &g.st_btn, 48, on_pc_sleep_btn, NULL, NULL);
    lv_obj_set_flex_grow(b_slp, 1);
    g.pc_shut_btn = make_btn(g.pc_actions_row, "Shutdown", &g.st_btn, 48, on_pc_shut_ask, NULL, NULL);
    lv_obj_set_flex_grow(g.pc_shut_btn, 1);

    /* Inline 2-Step Shutdown Confirmation */
    g.pc_confirm_row = lv_obj_create(pc_card);
    lv_obj_remove_style_all(g.pc_confirm_row);
    lv_obj_set_size(g.pc_confirm_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g.pc_confirm_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g.pc_confirm_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(g.pc_confirm_row, 10, 0);
    lv_obj_add_flag(g.pc_confirm_row, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *cl = lv_label_create(g.pc_confirm_row);
    lv_obj_add_style(cl, &g.st_heading, 0);
    lv_label_set_text(cl, "Yakin matikan PC?");

    make_btn(g.pc_confirm_row, "Batal", &g.st_btn, 48, on_pc_shut_cancel, NULL, NULL);
    g.pc_confirm_yes_btn = make_btn(g.pc_confirm_row, "Ya, Matikan", &g.st_btn, 48, on_pc_shut_yes, NULL, NULL);

    /* Bottom of PC Card: Volume PC Slider Strip */
    lv_obj_t *vol_box = lv_obj_create(pc_card);
    lv_obj_remove_style_all(vol_box);
    lv_obj_add_style(vol_box, &g.st_card_high, 0);
    lv_obj_set_size(vol_box, LV_PCT(100), 62);
    lv_obj_set_flex_flow(vol_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vol_box, 14, 0);
    lv_obj_set_style_pad_hor(vol_box, 14, 0);

    lv_obj_t *vlbl = lv_label_create(vol_box);
    lv_obj_add_style(vlbl, &g.st_body, 0);
    lv_label_set_text(vlbl, LV_SYMBOL_VOLUME_MAX " Volume");

    g.pc_vol_slider = lv_slider_create(vol_box);
    lv_obj_set_flex_grow(g.pc_vol_slider, 1);
    lv_obj_set_height(g.pc_vol_slider, 14);
    lv_slider_set_range(g.pc_vol_slider, 0, 100);
    lv_slider_set_value(g.pc_vol_slider, 0, LV_ANIM_OFF);
    lv_obj_set_style_pad_all(g.pc_vol_slider, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(g.pc_vol_slider, on_pc_vol_slider, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g.pc_vol_slider, on_pc_vol_slider, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(g.pc_vol_slider, on_pc_vol_slider, LV_EVENT_RELEASED, NULL);

    g.pc_vol_val_lbl = lv_label_create(vol_box);
    lv_obj_add_style(g.pc_vol_val_lbl, &g.st_heading, 0);
    lv_obj_set_width(g.pc_vol_val_lbl, 48);
    lv_obj_set_style_text_align(g.pc_vol_val_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(g.pc_vol_val_lbl, "-");

    /* Right Card: Media Player PC (Now Playing + Progress + Prev/Play/Next/Mute) */
    lv_obj_t *med_card = lv_obj_create(top_row);
    lv_obj_remove_style_all(med_card);
    lv_obj_add_style(med_card, &g.st_card, 0);
    lv_obj_set_flex_grow(med_card, 1);
    lv_obj_set_height(med_card, LV_PCT(100));
    lv_obj_set_flex_flow(med_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(med_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *mhdr = lv_obj_create(med_card);
    lv_obj_remove_style_all(mhdr);
    lv_obj_set_size(mhdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mhdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mhdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mhdr, 14, 0);

    lv_obj_t *mbox = lv_obj_create(mhdr);
    lv_obj_remove_style_all(mbox);
    lv_obj_set_size(mbox, 60, 60);
    g.media_shape = m3_shape_create(mbox, M3_SHAPE_COOKIE9, false, 56, thm()->surface_highest);
    lv_obj_center(g.media_shape);
    g.media_icon_lbl = lv_label_create(mbox);
    lv_label_set_text(g.media_icon_lbl, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(g.media_icon_lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(g.media_icon_lbl);

    lv_obj_t *mcol = lv_obj_create(mhdr);
    lv_obj_remove_style_all(mcol);
    lv_obj_set_flex_grow(mcol, 1);
    lv_obj_set_height(mcol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mcol, 4, 0);

    lv_obj_t *mtop = lv_obj_create(mcol);
    lv_obj_remove_style_all(mtop);
    lv_obj_set_size(mtop, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mtop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mtop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(mtop, 10, 0);

    g.media_title_lbl = lv_label_create(mtop);
    lv_obj_add_style(g.media_title_lbl, &g.st_heading, 0);
    lv_obj_set_style_text_font(g.media_title_lbl, &lv_font_montserrat_20, 0);
    lv_label_set_long_mode(g.media_title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(g.media_title_lbl, 1);
    lv_label_set_text(g.media_title_lbl, "Tidak ada media diputar");

    g.media_badge = lv_obj_create(mtop);
    lv_obj_remove_style_all(g.media_badge);
    lv_obj_set_size(g.media_badge, 84, 26);
    lv_obj_set_style_radius(g.media_badge, 13, 0);
    lv_obj_set_style_bg_opa(g.media_badge, LV_OPA_COVER, 0);
    g.media_badge_lbl = lv_label_create(g.media_badge);
    lv_obj_set_style_text_font(g.media_badge_lbl, &lv_font_montserrat_12, 0);
    lv_label_set_text(g.media_badge_lbl, "Siaga");
    lv_obj_center(g.media_badge_lbl);

    g.media_artist_lbl = lv_label_create(mcol);
    lv_obj_add_style(g.media_artist_lbl, &g.st_body, 0);
    lv_label_set_long_mode(g.media_artist_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g.media_artist_lbl, LV_PCT(100));
    lv_label_set_text(g.media_artist_lbl, "Putar musik atau video di PC untuk kontrol di sini");

    /* Progress Bar + Elapsed/Duration */
    lv_obj_t *mprog = lv_obj_create(med_card);
    lv_obj_remove_style_all(mprog);
    lv_obj_set_size(mprog, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mprog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mprog, 6, 0);

    g.media_prog_bar = lv_bar_create(mprog);
    lv_obj_set_size(g.media_prog_bar, LV_PCT(100), 10);
    lv_bar_set_range(g.media_prog_bar, 0, 100);
    lv_bar_set_value(g.media_prog_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(g.media_prog_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(g.media_prog_bar, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g.media_prog_bar, lv_color_hex(thm()->surface_highest), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g.media_prog_bar, lv_color_hex(seed()->primary), LV_PART_INDICATOR);

    lv_obj_t *mtime = lv_obj_create(mprog);
    lv_obj_remove_style_all(mtime);
    lv_obj_set_size(mtime, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mtime, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mtime, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.media_pos_lbl = lv_label_create(mtime);
    lv_obj_add_style(g.media_pos_lbl, &g.st_muted, 0);
    lv_label_set_text(g.media_pos_lbl, "0:00");

    g.media_dur_lbl = lv_label_create(mtime);
    lv_obj_add_style(g.media_dur_lbl, &g.st_muted, 0);
    lv_label_set_text(g.media_dur_lbl, "0:00");

    /* Transport Buttons: Prev / Play-Pause / Next / Mute */
    lv_obj_t *mctrl = lv_obj_create(med_card);
    lv_obj_remove_style_all(mctrl);
    lv_obj_set_size(mctrl, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mctrl, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(mctrl, 10, 0);

    lv_obj_t *b_prev = make_btn(mctrl, LV_SYMBOL_PREV " Prev", &g.st_btn, 50, on_media_prev_btn, NULL, NULL);
    lv_obj_set_flex_grow(b_prev, 1);
    lv_obj_t *b_play = make_btn(mctrl, LV_SYMBOL_PLAY " Putar", &g.st_btn_primary, 50, on_media_play_pause_btn, NULL, &g.media_play_lbl);
    lv_obj_set_flex_grow(b_play, 2);
    lv_obj_t *b_next = make_btn(mctrl, "Next " LV_SYMBOL_NEXT, &g.st_btn, 50, on_media_next_btn, NULL, NULL);
    lv_obj_set_flex_grow(b_next, 1);
    lv_obj_t *b_mute = make_btn(mctrl, LV_SYMBOL_VOLUME_MAX " Suara", &g.st_btn, 50, on_media_mute_btn, NULL, &g.media_mute_lbl);
    lv_obj_set_flex_grow(b_mute, 1);

    /* Bottom Row: Compact Homelab Server Monitoring Cards */
    g.srv_row = lv_obj_create(tab);
    lv_obj_remove_style_all(g.srv_row);
    lv_obj_set_width(g.srv_row, LV_PCT(100));
    lv_obj_set_flex_grow(g.srv_row, 1);
    lv_obj_set_flex_flow(g.srv_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(g.srv_row, 14, 0);
}

static void build_tab_wifi(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tab, 16, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[5] = tab;

    lv_obj_t *left = lv_obj_create(tab);
    lv_obj_remove_style_all(left);
    lv_obj_add_style(left, &g.st_card, 0);
    lv_obj_set_size(left, LV_PCT(42), LV_PCT(100));
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 12, 0);

    lv_obj_t *lhdr = lv_obj_create(left);
    lv_obj_remove_style_all(lhdr);
    lv_obj_set_size(lhdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lhdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lhdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *lcol = lv_obj_create(lhdr);
    lv_obj_remove_style_all(lcol);
    lv_obj_set_size(lcol, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lcol, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *lt = lv_label_create(lcol);
    lv_obj_add_style(lt, &g.st_title, 0);
    lv_label_set_text(lt, "Status Wi-Fi");

    g.wifi_iface_lbl = lv_label_create(lcol);
    lv_obj_add_style(g.wifi_iface_lbl, &g.st_muted, 0);
    lv_label_set_text(g.wifi_iface_lbl, "Adapter: memeriksa...");

    g.wifi_status_shape = m3_shape_create(lhdr, M3_SHAPE_CIRCLE, false, 52, thm()->surface_highest);

    g.wifi_state_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_state_lbl, &g.st_heading, 0);
    lv_obj_set_width(g.wifi_state_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.wifi_state_lbl, LV_LABEL_LONG_WRAP);
    lv_label_set_text(g.wifi_state_lbl, "Memeriksa adapter Wi-Fi...");

    g.wifi_ssid_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_ssid_lbl, &g.st_body, 0);
    lv_label_set_text(g.wifi_ssid_lbl, "SSID Aktif: -");

    g.wifi_ip_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_ip_lbl, &g.st_body, 0);
    lv_label_set_text(g.wifi_ip_lbl, "Alamat IP: -");

    g.wifi_sig_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_sig_lbl, &g.st_body, 0);
    lv_label_set_text(g.wifi_sig_lbl, "Kekuatan Sinyal: -");

    g.wifi_err_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_err_lbl, &g.st_body, 0);
    lv_obj_set_width(g.wifi_err_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.wifi_err_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(g.wifi_err_lbl, LV_OBJ_FLAG_HIDDEN);

    g.wifi_diag_lbl = lv_label_create(left);
    lv_obj_add_style(g.wifi_diag_lbl, &g.st_muted, 0);
    lv_obj_set_width(g.wifi_diag_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.wifi_diag_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(g.wifi_diag_lbl, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *act_row = lv_obj_create(left);
    lv_obj_remove_style_all(act_row);
    lv_obj_set_size(act_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(act_row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(act_row, 10, 0);
    lv_obj_set_style_pad_row(act_row, 10, 0);

    g.wifi_scan_btn = make_btn(act_row, LV_SYMBOL_REFRESH " Pindai Jaringan", &g.st_btn_primary, 52,
                               on_wifi_scan_btn, NULL, NULL);
    g.wifi_disc_btn = make_btn(act_row, "Putuskan", &g.st_btn, 52, on_wifi_disc_btn, NULL, NULL);
    make_btn(act_row, "Lupakan Wi-Fi", &g.st_btn, 48, on_wifi_forget_btn, NULL, NULL);
    make_btn(act_row, "Cek Ulang Driver", &g.st_btn, 48, on_wifi_reprobe_btn, NULL, NULL);

    lv_obj_t *wnote = lv_label_create(left);
    lv_obj_add_style(wnote, &g.st_muted, 0);
    lv_obj_set_width(wnote, LV_PCT(100));
    lv_label_set_long_mode(wnote, LV_LABEL_LONG_WRAP);
    lv_label_set_text(wnote, "Ketuk jaringan di sebelah kanan untuk menghubungkan. Profil tersimpan otomatis di /etc/wpa_supplicant.conf.");

    lv_obj_t *right = lv_obj_create(tab);
    lv_obj_remove_style_all(right);
    lv_obj_add_style(right, &g.st_card, 0);
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 12, 0);

    lv_obj_t *rhdr = lv_obj_create(right);
    lv_obj_remove_style_all(rhdr);
    lv_obj_set_size(rhdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rhdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rhdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *rt = lv_label_create(rhdr);
    lv_obj_add_style(rt, &g.st_title, 0);
    lv_label_set_text(rt, "Jaringan Wi-Fi Tersedia");

    g.wifi_count_lbl = lv_label_create(rhdr);
    lv_obj_add_style(g.wifi_count_lbl, &g.st_muted, 0);
    lv_label_set_text(g.wifi_count_lbl, "0 jaringan ditemukan");

    g.wifi_list_state_lbl = lv_label_create(right);
    lv_obj_add_style(g.wifi_list_state_lbl, &g.st_body, 0);
    lv_obj_set_width(g.wifi_list_state_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.wifi_list_state_lbl, LV_LABEL_LONG_WRAP);
    lv_label_set_text(g.wifi_list_state_lbl, "Belum ada hasil pindai. Ketuk Pindai Jaringan untuk mencari Wi-Fi.");

    lv_obj_t *list = lv_obj_create(right);
    lv_obj_remove_style_all(list);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 10, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    for (int i = 0; i < WIFI_MAX_NETS; i++) {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_add_style(row, &g.st_card_high, 0);
        lv_obj_add_style(row, &g.st_focus, LV_STATE_FOCUS_KEY);
        lv_obj_set_size(row, LV_PCT(100), 62);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_set_style_pad_ver(row, 8, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(row, LV_OPA_80, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_wifi_net_click, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        if (g.group) lv_group_add_obj(g.group, row);

        lv_obj_t *col = lv_obj_create(row);
        lv_obj_remove_style_all(col);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE);

        g.wifi_net_ssid_lbls[i] = lv_label_create(col);
        lv_obj_add_style(g.wifi_net_ssid_lbls[i], &g.st_heading, 0);

        g.wifi_net_meta_lbls[i] = lv_label_create(col);
        lv_obj_add_style(g.wifi_net_meta_lbls[i], &g.st_muted, 0);

        lv_obj_t *bd = lv_obj_create(row);
        lv_obj_remove_style_all(bd);
        lv_obj_set_size(bd, 96, 30);
        lv_obj_set_style_radius(bd, 15, 0);
        lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
        lv_obj_remove_flag(bd, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *bl = lv_label_create(bd);
        lv_obj_set_style_text_font(bl, &lv_font_montserrat_12, 0);
        lv_obj_center(bl);

        g.wifi_net_rows[i] = row;
        g.wifi_net_badge[i] = bd;
        g.wifi_net_badge_lbl[i] = bl;
    }
}

static void build_tab_tema(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tab, 16, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[6] = tab;

    /* Left: 6 Theme Presets (Material You Light/Dark + Catppuccin 4 flavors) */
    lv_obj_t *left = lv_obj_create(tab);
    lv_obj_remove_style_all(left);
    lv_obj_add_style(left, &g.st_card, 0);
    lv_obj_set_size(left, LV_PCT(56), LV_PCT(100));
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 14, 0);

    lv_obj_t *lt = lv_label_create(left);
    lv_obj_add_style(lt, &g.st_title, 0);
    lv_label_set_text(lt, "Palet Tema");

    lv_obj_t *lsub = lv_label_create(left);
    lv_obj_add_style(lsub, &g.st_muted, 0);
    lv_label_set_text(lsub, "Pilih Material You atau Catppuccin. Pengaturan tersimpan otomatis.");

    lv_obj_t *pgrid = lv_obj_create(left);
    lv_obj_remove_style_all(pgrid);
    lv_obj_set_width(pgrid, LV_PCT(100));
    lv_obj_set_flex_grow(pgrid, 1);
    lv_obj_set_flex_flow(pgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(pgrid, 12, 0);
    lv_obj_set_style_pad_row(pgrid, 12, 0);

    for (int i = 0; i < THEME_COUNT; i++) {
        const theme_preset_t *tp = &THEMES[i];
        lv_obj_t *card = lv_obj_create(pgrid);
        lv_obj_remove_style_all(card);
        lv_obj_add_style(card, &g.st_card_high, 0);
        lv_obj_add_style(card, &g.st_focus, LV_STATE_FOCUS_KEY);
        lv_obj_set_size(card, 316, 152);
        lv_obj_set_style_radius(card, 20, 0);
        lv_obj_set_style_pad_all(card, 16, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(card, LV_OPA_80, LV_STATE_PRESSED);
        lv_obj_add_event_cb(card, on_theme_pick, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        if (g.group) lv_group_add_obj(g.group, card);

        /* Swatch preview strip showing actual theme surface/card/accent colors */
        lv_obj_t *dots = lv_obj_create(card);
        lv_obj_remove_style_all(dots);
        lv_obj_set_size(dots, LV_PCT(100), 36);
        lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(dots, 8, 0);
        lv_obj_remove_flag(dots, LV_OBJ_FLAG_CLICKABLE);

        uint32_t preview_cols[3] = { tp->surface, tp->surface_card, tp->seeds[0].primary };
        for (int k = 0; k < 3; k++) {
            lv_obj_t *d = lv_obj_create(dots);
            lv_obj_remove_style_all(d);
            lv_obj_set_size(d, 30, 30);
            lv_obj_set_style_radius(d, 15, 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(preview_cols[k]), 0);
            lv_obj_set_style_border_width(d, 1, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(tp->outline), 0);
            lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
            g.theme_dots[i][k] = d;
        }

        lv_obj_t *txt = lv_obj_create(card);
        lv_obj_remove_style_all(txt);
        lv_obj_set_size(txt, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(txt, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(txt, 2, 0);
        lv_obj_remove_flag(txt, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *nm = lv_label_create(txt);
        lv_obj_add_style(nm, &g.st_heading, 0);
        lv_label_set_text(nm, tp->label);

        lv_obj_t *sb = lv_label_create(txt);
        lv_obj_add_style(sb, &g.st_muted, 0);
        lv_label_set_text(sb, tp->sub);

        g.theme_cards[i] = card;
    }

    /* Right: Seed Color + Motion + Live Preview */
    lv_obj_t *right = lv_obj_create(tab);
    lv_obj_remove_style_all(right);
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 14, 0);

    lv_obj_t *seed_card = lv_obj_create(right);
    lv_obj_remove_style_all(seed_card);
    lv_obj_add_style(seed_card, &g.st_card, 0);
    lv_obj_set_size(seed_card, LV_PCT(100), 178);
    lv_obj_set_flex_flow(seed_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(seed_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *st = lv_label_create(seed_card);
    lv_obj_add_style(st, &g.st_heading, 0);
    lv_label_set_text(st, "Warna Aksen (Seed)");

    lv_obj_t *srow = lv_obj_create(seed_card);
    lv_obj_remove_style_all(srow);
    lv_obj_set_size(srow, LV_PCT(100), 96);
    lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < NUM_SEEDS; i++) {
        lv_obj_t *wrap = lv_obj_create(srow);
        lv_obj_remove_style_all(wrap);
        lv_obj_set_size(wrap, 84, 92);
        lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(wrap, 8, 0);

        lv_obj_t *sb = lv_button_create(wrap);
        lv_obj_remove_style_all(sb);
        lv_obj_add_style(sb, &g.st_focus, LV_STATE_FOCUS_KEY);
        lv_obj_set_size(sb, 54, 54);
        lv_obj_set_style_radius(sb, 27, 0);
        lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
        lv_obj_set_style_opa(sb, LV_OPA_80, LV_STATE_PRESSED);
        lv_obj_add_event_cb(sb, on_seed_pick, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        if (g.group) lv_group_add_obj(g.group, sb);
        g.seed_btns[i] = sb;

        g.seed_lbls[i] = lv_label_create(wrap);
        lv_obj_add_style(g.seed_lbls[i], &g.st_muted, 0);
        lv_label_set_text(g.seed_lbls[i], THEMES[0].seeds[i].name);
    }

    lv_obj_t *mot_card = lv_obj_create(right);
    lv_obj_remove_style_all(mot_card);
    lv_obj_add_style(mot_card, &g.st_card, 0);
    lv_obj_set_size(mot_card, LV_PCT(100), 126);
    lv_obj_set_flex_flow(mot_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(mot_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *mt = lv_label_create(mot_card);
    lv_obj_add_style(mt, &g.st_heading, 0);
    lv_label_set_text(mt, "Gaya Animasi");

    lv_obj_t *mrow = lv_obj_create(mot_card);
    lv_obj_remove_style_all(mrow);
    lv_obj_set_size(mrow, LV_PCT(100), 50);
    lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(mrow, 8, 0);

    const char *mnames[3] = { "Bouncy", "Standar", "Minimal" };
    for (int i = 0; i < 3; i++) {
        g.motion_btns[i] = make_btn(mrow, mnames[i], &g.st_btn, 48, on_motion_pick, (void *)(uintptr_t)i, NULL);
    }

    /* Live Preview Card */
    lv_obj_t *prev_card = lv_obj_create(right);
    lv_obj_remove_style_all(prev_card);
    lv_obj_add_style(prev_card, &g.st_card, 0);
    lv_obj_set_width(prev_card, LV_PCT(100));
    lv_obj_set_flex_grow(prev_card, 1);
    lv_obj_set_flex_flow(prev_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(prev_card, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.tema_prev_shape = m3_shape_create(prev_card, M3_SHAPE_COOKIE9, true, 128, seed()->primary);
    g.tema_prev_title = lv_label_create(prev_card);
    lv_obj_add_style(g.tema_prev_title, &g.st_title, 0);

    g.tema_prev_pill = lv_obj_create(prev_card);
    lv_obj_remove_style_all(g.tema_prev_pill);
    lv_obj_set_size(g.tema_prev_pill, LV_SIZE_CONTENT, 36);
    lv_obj_set_style_radius(g.tema_prev_pill, 18, 0);
    lv_obj_set_style_pad_hor(g.tema_prev_pill, 18, 0);
    lv_obj_set_style_bg_opa(g.tema_prev_pill, LV_OPA_COVER, 0);
    g.tema_prev_pill_lbl = lv_label_create(g.tema_prev_pill);
    lv_obj_set_style_text_font(g.tema_prev_pill_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(g.tema_prev_pill_lbl);
}

static void build_tab_sistem(lv_obj_t *body)
{
    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tab, 16, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[7] = tab;

    /* Left: Hardware & Layar */
    lv_obj_t *left = lv_obj_create(tab);
    lv_obj_remove_style_all(left);
    lv_obj_add_style(left, &g.st_card, 0);
    lv_obj_set_size(left, LV_PCT(50), LV_PCT(100));
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 10, 0);

    lv_obj_t *lt = lv_label_create(left);
    lv_obj_add_style(lt, &g.st_title, 0);
    lv_label_set_text(lt, "Hardware & Layar");

    lv_obj_t *bl_card = lv_obj_create(left);
    lv_obj_remove_style_all(bl_card);
    lv_obj_add_style(bl_card, &g.st_card_high, 0);
    lv_obj_set_size(bl_card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(bl_card, 14, 0);
    lv_obj_set_flex_flow(bl_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(bl_card, 8, 0);

    char br_init[16];
    snprintf(br_init, sizeof(br_init), "%d%%", (int)g.prefs.screen_bright);
    make_slider_row(bl_card, "Kecerahan Layar", 10, 100, g.prefs.screen_bright, br_init, 4,
                    &g.sys_bright_slider, &g.sys_bright_lbl, NULL);

    lv_obj_t *bl_foot = lv_obj_create(bl_card);
    lv_obj_remove_style_all(bl_foot);
    lv_obj_set_size(bl_foot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bl_foot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bl_foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.sys_bright_mode_lbl = lv_label_create(bl_foot);
    lv_obj_add_style(g.sys_bright_mode_lbl, &g.st_muted, 0);

    lv_obj_t *sw_box = lv_obj_create(bl_foot);
    lv_obj_remove_style_all(sw_box);
    lv_obj_set_size(sw_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sw_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sw_box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sw_box, 8, 0);

    lv_obj_t *swl = lv_label_create(sw_box);
    lv_obj_add_style(swl, &g.st_muted, 0);
    lv_label_set_text(swl, "Dimmer");

    g.sys_dimmer_sw = lv_switch_create(sw_box);
    lv_obj_set_size(g.sys_dimmer_sw, 52, 28);
    if (g.prefs.use_dimmer) lv_obj_add_state(g.sys_dimmer_sw, LV_STATE_CHECKED);
    lv_obj_add_style(g.sys_dimmer_sw, &g.st_focus, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(g.sys_dimmer_sw, on_dimmer_sw_changed, LV_EVENT_VALUE_CHANGED, NULL);
    if (g.group) lv_group_add_obj(g.group, g.sys_dimmer_sw);

    char buf[256];
    g.sys_fb_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_fb_lbl, &g.st_body, 0);
    snprintf(buf, sizeof(buf), "Display: %dx%d (%s, efifb)", (int)g.fb_w, (int)g.fb_h, g.fb_path);
    lv_label_set_text(g.sys_fb_lbl, buf);

    g.sys_touch_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_touch_lbl, &g.st_body, 0);
    snprintf(buf, sizeof(buf), "Touch Input: %s (%s)", g.touch_name, g.touch_path);
    lv_label_set_text(g.sys_touch_lbl, buf);

    g.sys_i2c_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_i2c_lbl, &g.st_body, 0);

    g.sys_up_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_up_lbl, &g.st_body, 0);

    g.sys_ntp_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_ntp_lbl, &g.st_body, 0);
    lv_label_set_text(g.sys_ntp_lbl, "Sinkronisasi Jam: menunggu...");

    g.sys_mem_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_mem_lbl, &g.st_body, 0);

    g.sys_storage_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_storage_lbl, &g.st_body, 0);

    g.sys_tap_lbl = lv_label_create(left);
    lv_obj_add_style(g.sys_tap_lbl, &g.st_heading, 0);

    lv_obj_t *shell_note = lv_label_create(left);
    lv_obj_add_style(shell_note, &g.st_muted, 0);
    lv_label_set_text(shell_note, "ThinkPad Tablet 2 (3682)  |  Linux 6.12.117  |  Shell: Ctrl+Alt+F2");

    /* Right: Web Configurator & Home Assistant */
    lv_obj_t *right = lv_obj_create(tab);
    lv_obj_remove_style_all(right);
    lv_obj_add_style(right, &g.st_card, 0);
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *rtop = lv_obj_create(right);
    lv_obj_remove_style_all(rtop);
    lv_obj_set_size(rtop, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rtop, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rtop, 12, 0);

    lv_obj_t *rt = lv_label_create(rtop);
    lv_obj_add_style(rt, &g.st_title, 0);
    lv_label_set_text(rt, "Web Config & Home Assistant");

    lv_obj_t *url_box = lv_obj_create(rtop);
    lv_obj_remove_style_all(url_box);
    lv_obj_add_style(url_box, &g.st_card_high, 0);
    lv_obj_set_size(url_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(url_box, 16, 0);
    lv_obj_set_flex_flow(url_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(url_box, 6, 0);

    lv_obj_t *ul1 = lv_label_create(url_box);
    lv_obj_add_style(ul1, &g.st_muted, 0);
    lv_label_set_text(ul1, "Buka dari browser HP atau PC (satu jaringan) untuk tambah/edit perangkat:");

    g.sys_web_url_lbl = lv_label_create(url_box);
    lv_obj_set_style_text_font(g.sys_web_url_lbl, &lv_font_montserrat_24, 0);
    lv_label_set_text(g.sys_web_url_lbl, "http://<ip-tablet>:8080");

    lv_obj_t *ul2 = lv_label_create(url_box);
    lv_obj_add_style(ul2, &g.st_muted, 0);
    lv_label_set_text(ul2, "File konfigurasi: /etc/bochix/config.json  |  Preferensi: /etc/bochix/prefs.json");

    g.sys_ha_status_lbl = lv_label_create(rtop);
    lv_obj_add_style(g.sys_ha_status_lbl, &g.st_body, 0);
    lv_obj_set_width(g.sys_ha_status_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.sys_ha_status_lbl, LV_LABEL_LONG_WRAP);

    g.sys_weather_cfg_lbl = lv_label_create(rtop);
    lv_obj_add_style(g.sys_weather_cfg_lbl, &g.st_body, 0);

    g.sys_oled_cfg_lbl = lv_label_create(rtop);
    lv_obj_add_style(g.sys_oled_cfg_lbl, &g.st_body, 0);

    lv_obj_t *btn_row = lv_obj_create(right);
    lv_obj_remove_style_all(btn_row);
    lv_obj_set_size(btn_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(btn_row, 10, 0);
    lv_obj_set_style_pad_row(btn_row, 10, 0);

    make_btn(btn_row, "Muat Ulang Config", &g.st_btn_primary, 48, on_reload_all_btn, NULL, NULL);
    make_btn(btn_row, "Sync Jam (NTP)", &g.st_btn, 48, on_ntp_sync_btn, NULL, NULL);
    make_btn(btn_row, "Katalog 12 Shape", &g.st_btn, 48, on_open_catalog, NULL, NULL);
    make_btn(btn_row, LV_SYMBOL_POWER " Menu Daya", &g.st_btn, 48, on_open_power, NULL, NULL);

    refresh_system_telemetry();
}

/* ==================== Tab 7: Install BochiX ke eMMC (USB Live Only) ==================== */

static void refresh_install_ui(void)
{
    if (!g.show_install_tab || !g.inst_bar) return;
    const theme_preset_t *sf = thm();
    const seed_colors_t *sd = seed();
    const emmc_snapshot_t *es = &g.emmc_snap;
    char buf[128];

    m3_shape_t sh = M3_SHAPE_COOKIE9;
    uint32_t col = sd->primary_container;
    uint32_t ic_col = sd->on_primary_container;
    const char *sym = LV_SYMBOL_DOWNLOAD;
    const char *bd_txt = "USB Live";
    uint32_t bd_bg = sf->surface_highest;
    uint32_t bd_fg = sf->text_primary;

    if (es->state == EMMC_ST_RUNNING) {
        sh = M3_SHAPE_CLOVER4;
        col = sd->primary;
        ic_col = sd->on_primary;
        sym = LV_SYMBOL_REFRESH;
        bd_txt = "Menginstal...";
        bd_bg = sd->primary_container;
        bd_fg = sd->on_primary_container;
    } else if (es->state == EMMC_ST_DONE) {
        sh = M3_SHAPE_SOFT_BURST;
        col = sf->ok_bg;
        ic_col = sf->ok_fg;
        sym = LV_SYMBOL_OK;
        bd_txt = "Selesai";
        bd_bg = sf->ok_bg;
        bd_fg = sf->ok_fg;
    } else if (es->state == EMMC_ST_ERROR) {
        sh = M3_SHAPE_DIAMOND;
        col = sf->danger_bg;
        ic_col = sf->danger_fg;
        sym = LV_SYMBOL_WARNING;
        bd_txt = "Gagal";
        bd_bg = sf->danger_bg;
        bd_fg = sf->danger_fg;
    } else if (!es->emmc_present) {
        sh = M3_SHAPE_CIRCLE;
        col = sf->surface_highest;
        ic_col = sf->text_secondary;
        bd_txt = "Tidak Ada eMMC";
    }

    m3_shape_set(g.inst_shape, sh, false, col);
    lv_label_set_text(g.inst_icon_lbl, sym);
    lv_obj_set_style_text_color(g.inst_icon_lbl, lv_color_hex(ic_col), 0);
    lv_obj_set_style_bg_color(g.inst_badge, lv_color_hex(bd_bg), 0);
    lv_obj_set_style_text_color(g.inst_badge_lbl, lv_color_hex(bd_fg), 0);
    lv_label_set_text(g.inst_badge_lbl, bd_txt);

    snprintf(buf, sizeof(buf), "Sumber USB : %s", es->root_dev);
    lv_label_set_text(g.inst_src_lbl, buf);
    if (es->emmc_present) {
        snprintf(buf, sizeof(buf), "Target eMMC : %s (%s, %s)",
                 es->emmc_dev, es->emmc_model, es->emmc_size_str);
    } else {
        snprintf(buf, sizeof(buf), "Target eMMC : /dev/mmcblk0 tidak terdeteksi");
    }
    lv_label_set_text(g.inst_tgt_lbl, buf);

    lv_bar_set_value(g.inst_bar, es->progress, LV_ANIM_OFF);
    snprintf(buf, sizeof(buf), "%d%%", es->progress);
    lv_label_set_text(g.inst_pct_lbl, buf);
    lv_label_set_text(g.inst_step_lbl, es->step_text);
    lv_label_set_text(g.inst_log_lbl, es->log_text);

    /* Action controls visibility by state */
    if (es->state == EMMC_ST_IDLE) {
        if (es->emmc_present) lv_obj_remove_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_done_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_retry_btn, LV_OBJ_FLAG_HIDDEN);
    } else if (es->state == EMMC_ST_RUNNING) {
        lv_obj_add_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_done_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_retry_btn, LV_OBJ_FLAG_HIDDEN);
    } else if (es->state == EMMC_ST_DONE) {
        lv_obj_add_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g.inst_done_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_retry_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.inst_done_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g.inst_retry_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_inst_open_confirm(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    if (!g.emmc_snap.emmc_present || g.emmc_snap.state != EMMC_ST_IDLE) return;
    lv_obj_add_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
}

static void on_inst_cancel_confirm(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.inst_start_btn, LV_OBJ_FLAG_HIDDEN);
}

static void on_inst_confirm_yes(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);
    if (emmc_inst_start()) {
        m3_anim_bounce_scale(g.inst_shape, 224, g.prefs.motion, 420);
        add_log("Memulai instalasi BochiX ke eMMC...", true);
    } else {
        show_toast("Gagal memulai instalasi eMMC");
    }
}

static void on_inst_retry(lv_event_t *e)
{
    (void)e;
    g.tap_count++;
    emmc_inst_reset_error();
}

static void on_inst_poweroff(lv_event_t *e)
{
    (void)e;
    lv_label_set_text(g.standby_clock_lbl, "Mematikan...");
    if (g.standby_date_lbl) lv_label_set_text(g.standby_date_lbl, "Cabut USB lalu nyalakan tablet");
    if (g.standby_weather_lbl) lv_label_set_text(g.standby_weather_lbl, "BochiX siap boot dari eMMC internal");
    lv_obj_remove_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_refr_now(NULL);
    emmc_inst_poweroff_now(false);
}

static void on_inst_reboot(lv_event_t *e)
{
    (void)e;
    lv_label_set_text(g.standby_clock_lbl, "Restart...");
    if (g.standby_date_lbl) lv_label_set_text(g.standby_date_lbl, "Cabut flashdisk USB sekarang");
    if (g.standby_weather_lbl) lv_label_set_text(g.standby_weather_lbl, "BochiX siap boot dari eMMC internal");
    lv_obj_remove_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_refr_now(NULL);
    emmc_inst_poweroff_now(true);
}

static void build_tab_install(lv_obj_t *body)
{
    if (!g.show_install_tab) return;

    lv_obj_t *tab = lv_obj_create(body);
    lv_obj_remove_style_all(tab);
    lv_obj_set_size(tab, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tab, 16, 0);
    lv_obj_add_flag(tab, LV_OBJ_FLAG_HIDDEN);
    g.tab_views[8] = tab;

    /* Left: Installer Summary, Warning & Safe 2-Step Confirmation */
    lv_obj_t *left = lv_obj_create(tab);
    lv_obj_remove_style_all(left);
    lv_obj_add_style(left, &g.st_card, 0);
    lv_obj_set_size(left, LV_PCT(46), LV_PCT(100));
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *ltop = lv_obj_create(left);
    lv_obj_remove_style_all(ltop);
    lv_obj_set_size(ltop, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ltop, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ltop, 12, 0);

    lv_obj_t *hdr = lv_obj_create(ltop);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), 68);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *hleft = lv_obj_create(hdr);
    lv_obj_remove_style_all(hleft);
    lv_obj_set_size(hleft, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hleft, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hleft, 14, 0);

    lv_obj_t *sbox = lv_obj_create(hleft);
    lv_obj_remove_style_all(sbox);
    lv_obj_set_size(sbox, 62, 62);
    g.inst_shape = m3_shape_create(sbox, M3_SHAPE_COOKIE9, false, 58, seed()->primary_container);
    lv_obj_center(g.inst_shape);
    g.inst_icon_lbl = lv_label_create(sbox);
    lv_label_set_text(g.inst_icon_lbl, LV_SYMBOL_DOWNLOAD);
    lv_obj_set_style_text_font(g.inst_icon_lbl, &lv_font_montserrat_20, 0);
    lv_obj_center(g.inst_icon_lbl);

    lv_obj_t *hcol = lv_obj_create(hleft);
    lv_obj_remove_style_all(hcol);
    lv_obj_set_size(hcol, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hcol, 4, 0);

    lv_obj_t *ht = lv_label_create(hcol);
    lv_obj_add_style(ht, &g.st_title, 0);
    lv_label_set_text(ht, "Install ke eMMC");

    lv_obj_t *hs = lv_label_create(hcol);
    lv_obj_add_style(hs, &g.st_muted, 0);
    lv_label_set_text(hs, "Halaman ini hilang otomatis setelah di eMMC");

    g.inst_badge = lv_obj_create(hdr);
    lv_obj_remove_style_all(g.inst_badge);
    lv_obj_set_size(g.inst_badge, 114, 30);
    lv_obj_set_style_radius(g.inst_badge, 15, 0);
    lv_obj_set_style_bg_opa(g.inst_badge, LV_OPA_COVER, 0);
    g.inst_badge_lbl = lv_label_create(g.inst_badge);
    lv_obj_set_style_text_font(g.inst_badge_lbl, &lv_font_montserrat_12, 0);
    lv_obj_center(g.inst_badge_lbl);

    /* Disk details card */
    lv_obj_t *dcard = lv_obj_create(ltop);
    lv_obj_remove_style_all(dcard);
    lv_obj_add_style(dcard, &g.st_card_high, 0);
    lv_obj_set_size(dcard, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(dcard, 14, 0);
    lv_obj_set_flex_flow(dcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(dcard, 8, 0);

    g.inst_src_lbl = lv_label_create(dcard);
    lv_obj_add_style(g.inst_src_lbl, &g.st_body, 0);

    g.inst_tgt_lbl = lv_label_create(dcard);
    lv_obj_add_style(g.inst_tgt_lbl, &g.st_heading, 0);
    lv_obj_set_width(g.inst_tgt_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.inst_tgt_lbl, LV_LABEL_LONG_WRAP);

    lv_obj_t *dlay = lv_label_create(dcard);
    lv_obj_add_style(dlay, &g.st_muted, 0);
    lv_obj_set_width(dlay, LV_PCT(100));
    lv_label_set_long_mode(dlay, LV_LABEL_LONG_WRAP);
    lv_label_set_text(dlay,
        "Partisi otomatis: 128 MB FAT32 UEFI (GRUB2 IA32) + sisa kapasitas penuh ext4.\n"
        "Profil Wi-Fi, konfigurasi Home Assistant, dan Tema Anda saat ini ikut disalin.");

    /* Warning notice */
    g.inst_warn_lbl = lv_label_create(ltop);
    lv_obj_add_style(g.inst_warn_lbl, &g.st_body, 0);
    lv_obj_set_width(g.inst_warn_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.inst_warn_lbl, LV_LABEL_LONG_WRAP);
    lv_label_set_text(g.inst_warn_lbl,
        "PERINGATAN: Seluruh data dan sistem operasi lama (Windows) di eMMC internal akan dihapus permanen. Pastikan charger terpasang.");

    /* Bottom action container */
    lv_obj_t *lbot = lv_obj_create(left);
    lv_obj_remove_style_all(lbot);
    lv_obj_set_size(lbot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lbot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(lbot, 10, 0);

    g.inst_start_btn = make_btn(lbot, LV_SYMBOL_DOWNLOAD "  Install BochiX ke eMMC Internal",
                                &g.st_btn_primary, 56, on_inst_open_confirm, NULL, NULL);
    lv_obj_set_width(g.inst_start_btn, LV_PCT(100));

    /* Safe inline 2-step confirmation box */
    g.inst_confirm_box = lv_obj_create(lbot);
    lv_obj_remove_style_all(g.inst_confirm_box);
    lv_obj_add_style(g.inst_confirm_box, &g.st_card_high, 0);
    lv_obj_set_size(g.inst_confirm_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(g.inst_confirm_box, 14, 0);
    lv_obj_set_flex_flow(g.inst_confirm_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g.inst_confirm_box, 12, 0);
    lv_obj_add_flag(g.inst_confirm_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *clbl = lv_label_create(g.inst_confirm_box);
    lv_obj_add_style(clbl, &g.st_heading, 0);
    lv_obj_set_width(clbl, LV_PCT(100));
    lv_label_set_long_mode(clbl, LV_LABEL_LONG_WRAP);
    lv_label_set_text(clbl, "Yakin hapus seluruh isi eMMC (/dev/mmcblk0) dan pasang BochiX sekarang?");

    lv_obj_t *crow = lv_obj_create(g.inst_confirm_box);
    lv_obj_remove_style_all(crow);
    lv_obj_set_size(crow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(crow, 10, 0);

    lv_obj_t *cb_no = make_btn(crow, "Batal", &g.st_btn, 52, on_inst_cancel_confirm, NULL, NULL);
    lv_obj_set_flex_grow(cb_no, 10);

    g.inst_confirm_yes_btn = make_btn(crow, "Ya, Hapus & Install", &g.st_btn, 52, on_inst_confirm_yes, NULL, NULL);
    lv_obj_set_flex_grow(g.inst_confirm_yes_btn, 14);

    /* Post-install finish actions */
    g.inst_done_box = lv_obj_create(lbot);
    lv_obj_remove_style_all(g.inst_done_box);
    lv_obj_set_size(g.inst_done_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g.inst_done_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g.inst_done_box, 10, 0);
    lv_obj_add_flag(g.inst_done_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *b_off = make_btn(g.inst_done_box, LV_SYMBOL_POWER "  Matikan Tablet (Cabut USB lalu Nyalakan)",
                               &g.st_btn_primary, 54, on_inst_poweroff, NULL, NULL);
    lv_obj_set_width(b_off, LV_PCT(100));

    lv_obj_t *b_reb = make_btn(g.inst_done_box, LV_SYMBOL_REFRESH "  Restart Sekarang",
                               &g.st_btn, 48, on_inst_reboot, NULL, NULL);
    lv_obj_set_width(b_reb, LV_PCT(100));

    g.inst_retry_btn = make_btn(lbot, LV_SYMBOL_REFRESH "  Coba Lagi", &g.st_btn_primary, 52,
                                on_inst_retry, NULL, NULL);
    lv_obj_set_width(g.inst_retry_btn, LV_PCT(100));
    lv_obj_add_flag(g.inst_retry_btn, LV_OBJ_FLAG_HIDDEN);

    /* Right: Live Progress Bar & Real-Time Log */
    lv_obj_t *right = lv_obj_create(tab);
    lv_obj_remove_style_all(right);
    lv_obj_add_style(right, &g.st_card, 0);
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 12, 0);

    lv_obj_t *rhdr = lv_obj_create(right);
    lv_obj_remove_style_all(rhdr);
    lv_obj_set_size(rhdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rhdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rhdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *rt = lv_label_create(rhdr);
    lv_obj_add_style(rt, &g.st_title, 0);
    lv_label_set_text(rt, "Progres Instalasi");

    g.inst_pct_lbl = lv_label_create(rhdr);
    lv_obj_add_style(g.inst_pct_lbl, &g.st_title, 0);
    lv_label_set_text(g.inst_pct_lbl, "0%");

    g.inst_bar = lv_bar_create(right);
    lv_obj_set_size(g.inst_bar, LV_PCT(100), 22);
    lv_bar_set_range(g.inst_bar, 0, 100);
    lv_bar_set_value(g.inst_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(g.inst_bar, 11, LV_PART_MAIN);
    lv_obj_set_style_radius(g.inst_bar, 11, LV_PART_INDICATOR);

    g.inst_step_lbl = lv_label_create(right);
    lv_obj_add_style(g.inst_step_lbl, &g.st_heading, 0);
    lv_obj_set_width(g.inst_step_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.inst_step_lbl, LV_LABEL_LONG_WRAP);

    lv_obj_t *log_wrap = lv_obj_create(right);
    lv_obj_remove_style_all(log_wrap);
    lv_obj_add_style(log_wrap, &g.st_card_high, 0);
    lv_obj_set_width(log_wrap, LV_PCT(100));
    lv_obj_set_flex_grow(log_wrap, 1);
    lv_obj_set_style_pad_all(log_wrap, 14, 0);
    lv_obj_set_scroll_dir(log_wrap, LV_DIR_VER);

    g.inst_log_lbl = lv_label_create(log_wrap);
    lv_obj_add_style(g.inst_log_lbl, &g.st_muted, 0);
    lv_obj_set_width(g.inst_log_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.inst_log_lbl, LV_LABEL_LONG_WRAP);
}

static void build_catalog_modal(lv_obj_t *scr)
{
    lv_obj_t *bg = lv_obj_create(scr);
    lv_obj_remove_style_all(bg);
    lv_obj_set_size(bg, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x0A0C10), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_80, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_HIDDEN);
    g.cat_modal = bg;

    lv_obj_t *panel = lv_obj_create(bg);
    lv_obj_remove_style_all(panel);
    lv_obj_add_style(panel, &g.st_card, 0);
    lv_obj_set_size(panel, 1180, 650);
    lv_obj_set_style_radius(panel, 30, 0);
    lv_obj_set_style_pad_all(panel, 22, 0);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 16, 0);

    lv_obj_t *hdr = lv_obj_create(panel);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *t = lv_label_create(hdr);
    lv_obj_add_style(t, &g.st_title, 0);
    lv_label_set_text(t, "Katalog 12 Shape BochiX");
    lv_obj_t *close_btn = make_btn(hdr, "Tutup", &g.st_btn, 46, on_close_catalog, NULL, NULL);
    lv_obj_add_event_cb(close_btn, on_overlay_key, LV_EVENT_KEY, NULL);

    lv_obj_t *row = lv_obj_create(panel);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_flex_grow(row, 1);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 18, 0);

    lv_obj_t *grid = lv_obj_create(row);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, 736, LV_PCT(100));
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 12, 0);

    for (int i = 0; i < M3_SHAPE_COUNT; i++) {
        lv_obj_t *cc = lv_obj_create(grid);
        lv_obj_remove_style_all(cc);
        lv_obj_add_style(cc, &g.st_card_high, 0);
        lv_obj_set_size(cc, 174, 168);
        lv_obj_set_style_radius(cc, 20, 0);
        lv_obj_set_flex_flow(cc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(cc, 10, 0);
        lv_obj_add_flag(cc, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_style(cc, &g.st_focus, LV_STATE_FOCUS_KEY);
        lv_obj_add_event_cb(cc, on_cat_pick, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        lv_obj_add_event_cb(cc, on_overlay_key, LV_EVENT_KEY, NULL);
        if (g.group) lv_group_add_obj(g.group, cc);

        g.cat_shapes[i] = m3_shape_create(cc, (m3_shape_t)i, false, 64, seed()->primary);

        lv_obj_t *lb = lv_label_create(cc);
        lv_obj_add_style(lb, &g.st_body, 0);
        lv_label_set_text(lb, m3_shape_name((m3_shape_t)i));

        g.cat_cards[i] = cc;
    }

    lv_obj_t *prev = lv_obj_create(row);
    lv_obj_remove_style_all(prev);
    lv_obj_add_style(prev, &g.st_card_high, 0);
    lv_obj_set_flex_grow(prev, 1);
    lv_obj_set_height(prev, LV_PCT(100));
    lv_obj_set_style_radius(prev, 24, 0);
    lv_obj_set_style_pad_all(prev, 22, 0);
    lv_obj_set_flex_flow(prev, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(prev, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.cat_preview_shape = m3_shape_create(prev, M3_SHAPE_COOKIE9, true, 160, seed()->primary);
    g.cat_preview_name = lv_label_create(prev);
    lv_obj_add_style(g.cat_preview_name, &g.st_title, 0);
    g.cat_preview_mem = lv_label_create(prev);
    lv_obj_add_style(g.cat_preview_mem, &g.st_muted, 0);

    lv_obj_t *test_btn = make_btn(prev, "Tes Bounce + Spin", &g.st_btn_primary, 52, on_cat_test_btn, NULL, NULL);
    lv_obj_add_event_cb(test_btn, on_overlay_key, LV_EVENT_KEY, NULL);
}

static void build_wifi_pw_modal(lv_obj_t *layer)
{
    lv_obj_t *bg = lv_obj_create(layer);
    lv_obj_remove_style_all(bg);
    lv_obj_set_size(bg, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x0A0C10), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_80, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_HIDDEN);
    g.wifi_pw_modal = bg;

    lv_obj_t *panel = lv_obj_create(bg);
    lv_obj_remove_style_all(panel);
    lv_obj_add_style(panel, &g.st_card, 0);
    lv_obj_set_size(panel, 1220, 620);
    lv_obj_set_style_radius(panel, 28, 0);
    lv_obj_set_style_pad_all(panel, 20, 0);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 14, 0);

    lv_obj_t *hdr = lv_obj_create(panel);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g.wifi_pw_title_lbl = lv_label_create(hdr);
    lv_obj_add_style(g.wifi_pw_title_lbl, &g.st_title, 0);
    lv_label_set_text(g.wifi_pw_title_lbl, "Hubungkan ke Wi-Fi");

    lv_obj_t *cbtn = make_btn(hdr, "Batal", &g.st_btn, 46, on_wifi_pw_cancel, NULL, NULL);
    lv_obj_add_event_cb(cbtn, on_overlay_key, LV_EVENT_KEY, NULL);

    lv_obj_t *in_row = lv_obj_create(panel);
    lv_obj_remove_style_all(in_row);
    lv_obj_set_size(in_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(in_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(in_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(in_row, 12, 0);

    g.wifi_pw_ta = lv_textarea_create(in_row);
    lv_obj_set_flex_grow(g.wifi_pw_ta, 1);
    lv_obj_set_height(g.wifi_pw_ta, 56);
    lv_textarea_set_one_line(g.wifi_pw_ta, true);
    lv_textarea_set_password_mode(g.wifi_pw_ta, true);
    lv_textarea_set_max_length(g.wifi_pw_ta, 63);
    lv_textarea_set_placeholder_text(g.wifi_pw_ta, "Ketik kata sandi Wi-Fi...");
    lv_obj_set_style_text_font(g.wifi_pw_ta, &lv_font_montserrat_16, 0);
    lv_obj_set_style_radius(g.wifi_pw_ta, 18, 0);
    lv_obj_set_style_border_width(g.wifi_pw_ta, 2, 0);
    lv_obj_set_style_pad_hor(g.wifi_pw_ta, 16, 0);
    lv_obj_set_style_pad_ver(g.wifi_pw_ta, 14, 0);
    lv_obj_add_style(g.wifi_pw_ta, &g.st_focus, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(g.wifi_pw_ta, on_overlay_key, LV_EVENT_KEY, NULL);
    if (g.group) lv_group_add_obj(g.group, g.wifi_pw_ta);

    lv_obj_t *sbtn = make_btn(in_row, "Tampilkan", &g.st_btn, 56, on_wifi_pw_toggle_show, NULL, &g.wifi_pw_show_lbl);
    lv_obj_add_event_cb(sbtn, on_overlay_key, LV_EVENT_KEY, NULL);

    lv_obj_t *kbtn = make_btn(in_row, "Hubungkan", &g.st_btn_primary, 56, on_wifi_pw_connect, NULL, NULL);
    lv_obj_add_event_cb(kbtn, on_overlay_key, LV_EVENT_KEY, NULL);

    g.wifi_pw_err_lbl = lv_label_create(panel);
    lv_obj_add_style(g.wifi_pw_err_lbl, &g.st_body, 0);
    lv_obj_add_flag(g.wifi_pw_err_lbl, LV_OBJ_FLAG_HIDDEN);

    g.wifi_kbd = lv_keyboard_create(panel);
    lv_obj_set_width(g.wifi_kbd, LV_PCT(100));
    lv_obj_set_flex_grow(g.wifi_kbd, 1);
    lv_obj_set_style_radius(g.wifi_kbd, 20, LV_PART_MAIN);
    lv_obj_set_style_pad_all(g.wifi_kbd, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_gap(g.wifi_kbd, 8, LV_PART_MAIN);
    lv_obj_set_style_radius(g.wifi_kbd, 14, LV_PART_ITEMS);
    lv_obj_set_style_border_width(g.wifi_kbd, 1, LV_PART_ITEMS);
    lv_obj_set_style_text_font(g.wifi_kbd, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_keyboard_set_textarea(g.wifi_kbd, g.wifi_pw_ta);
    lv_obj_add_event_cb(g.wifi_kbd, on_wifi_kbd_ev, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g.wifi_kbd, on_wifi_kbd_ev, LV_EVENT_CANCEL, NULL);
}

static void build_power_modal(lv_obj_t *layer)
{
    lv_obj_t *bg = lv_obj_create(layer);
    lv_obj_remove_style_all(bg);
    lv_obj_set_size(bg, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x0A0C10), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_80, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_HIDDEN);
    g.power_modal = bg;

    lv_obj_t *panel = lv_obj_create(bg);
    lv_obj_remove_style_all(panel);
    lv_obj_add_style(panel, &g.st_card, 0);
    lv_obj_set_size(panel, 560, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(panel, 28, 0);
    lv_obj_set_style_pad_all(panel, 24, 0);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 16, 0);

    lv_obj_t *hdr = lv_obj_create(panel);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *t = lv_label_create(hdr);
    lv_obj_add_style(t, &g.st_title, 0);
    lv_label_set_text(t, "Menu Daya Tablet");

    lv_obj_t *xbtn = make_btn(hdr, "Tutup", &g.st_btn, 44, on_close_power, NULL, NULL);
    lv_obj_add_event_cb(xbtn, on_overlay_key, LV_EVENT_KEY, NULL);

    g.power_actions_box = lv_obj_create(panel);
    lv_obj_remove_style_all(g.power_actions_box);
    lv_obj_set_size(g.power_actions_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g.power_actions_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g.power_actions_box, 12, 0);

    lv_obj_t *b1 = make_btn(g.power_actions_box, "Mode OLED (Layar Hitam)", &g.st_btn, 56, on_power_standby, NULL, NULL);
    lv_obj_set_width(b1, LV_PCT(100));
    lv_obj_add_event_cb(b1, on_overlay_key, LV_EVENT_KEY, NULL);

    lv_obj_t *b2 = make_btn(g.power_actions_box, LV_SYMBOL_REFRESH "  Mulai Ulang (Restart)", &g.st_btn_primary, 56,
                            on_power_pick_reboot, NULL, NULL);
    lv_obj_set_width(b2, LV_PCT(100));
    lv_obj_add_event_cb(b2, on_overlay_key, LV_EVENT_KEY, NULL);

    g.power_shutdown_btn = make_btn(g.power_actions_box, LV_SYMBOL_POWER "  Matikan Daya (Shutdown)", &g.st_btn, 56,
                                    on_power_pick_shutdown, NULL, NULL);
    lv_obj_set_width(g.power_shutdown_btn, LV_PCT(100));
    lv_obj_add_event_cb(g.power_shutdown_btn, on_overlay_key, LV_EVENT_KEY, NULL);

    g.power_confirm_box = lv_obj_create(panel);
    lv_obj_remove_style_all(g.power_confirm_box);
    lv_obj_set_size(g.power_confirm_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g.power_confirm_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g.power_confirm_box, 16, 0);
    lv_obj_add_flag(g.power_confirm_box, LV_OBJ_FLAG_HIDDEN);

    g.power_confirm_lbl = lv_label_create(g.power_confirm_box);
    lv_obj_add_style(g.power_confirm_lbl, &g.st_heading, 0);
    lv_obj_set_width(g.power_confirm_lbl, LV_PCT(100));
    lv_label_set_long_mode(g.power_confirm_lbl, LV_LABEL_LONG_WRAP);

    lv_obj_t *crow = lv_obj_create(g.power_confirm_box);
    lv_obj_remove_style_all(crow);
    lv_obj_set_size(crow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(crow, 12, 0);

    lv_obj_t *nob = make_btn(crow, "Batal", &g.st_btn, 52, on_power_confirm_no, NULL, NULL);
    lv_obj_set_flex_grow(nob, 1);
    lv_obj_add_event_cb(nob, on_overlay_key, LV_EVENT_KEY, NULL);

    g.power_confirm_yes_btn = make_btn(crow, "Ya", &g.st_btn, 52, on_power_confirm_yes, NULL, &g.power_confirm_yes_lbl);
    lv_obj_set_flex_grow(g.power_confirm_yes_btn, 1);
    lv_obj_add_event_cb(g.power_confirm_yes_btn, on_overlay_key, LV_EVENT_KEY, NULL);
}

static void build_standby_and_toast(lv_obj_t *layer)
{
    g.toast_box = lv_obj_create(layer);
    lv_obj_remove_style_all(g.toast_box);
    lv_obj_set_size(g.toast_box, LV_SIZE_CONTENT, 46);
    lv_obj_set_pos(g.toast_box, g.fb_w - 340, g.fb_h - 66);
    lv_obj_set_style_radius(g.toast_box, 23, 0);
    lv_obj_set_style_bg_opa(g.toast_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g.toast_box, 2, 0);
    lv_obj_set_style_pad_hor(g.toast_box, 20, 0);
    lv_obj_add_flag(g.toast_box, LV_OBJ_FLAG_HIDDEN);
    g.toast_lbl = lv_label_create(g.toast_box);
    lv_obj_set_style_text_font(g.toast_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(g.toast_lbl);

    /* Pitch-black Auto-OLED Standby with periodic pixel drift */
    g.standby_overlay = lv_obj_create(layer);
    lv_obj_remove_style_all(g.standby_overlay);
    lv_obj_set_size(g.standby_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(g.standby_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g.standby_overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(g.standby_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g.standby_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g.standby_overlay, on_wake_standby, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g.standby_overlay, on_overlay_key, LV_EVENT_KEY, NULL);
    if (g.group) lv_group_add_obj(g.group, g.standby_overlay);

    g.standby_box = lv_obj_create(g.standby_overlay);
    lv_obj_remove_style_all(g.standby_box);
    lv_obj_set_size(g.standby_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(g.standby_box, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_flex_flow(g.standby_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g.standby_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g.standby_box, 10, 0);
    lv_obj_remove_flag(g.standby_box, LV_OBJ_FLAG_CLICKABLE);

    g.standby_clock_lbl = lv_label_create(g.standby_box);
    lv_obj_set_style_text_font(g.standby_clock_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(g.standby_clock_lbl, lv_color_hex(0x9CA3AF), 0);

    g.standby_date_lbl = lv_label_create(g.standby_box);
    lv_obj_set_style_text_font(g.standby_date_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(g.standby_date_lbl, lv_color_hex(0x6B7280), 0);

    g.standby_weather_lbl = lv_label_create(g.standby_box);
    lv_obj_set_style_text_font(g.standby_weather_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g.standby_weather_lbl, lv_color_hex(0x525866), 0);
}

/* ==================== Input Device Discovery ==================== */

static int score_pointer_evdev(const char *path, char *name_out, size_t name_sz)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return -1;

    char name[128] = "unknown";
    if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) snprintf(name, sizeof(name), "unknown");

    unsigned long ev_bits[NBITS(EV_MAX)] = {0};
    unsigned long abs_bits[NBITS(ABS_MAX)] = {0};
    unsigned long key_bits[NBITS(KEY_MAX)] = {0};
    unsigned long rel_bits[NBITS(REL_MAX)] = {0};

    ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits);
    if (TEST_BIT(EV_ABS, ev_bits)) ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits);
    if (TEST_BIT(EV_KEY, ev_bits)) ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits);
    if (TEST_BIT(EV_REL, ev_bits)) ioctl(fd, EVIOCGBIT(EV_REL, sizeof(rel_bits)), rel_bits);
    close(fd);

    if (contains_ci(name, "unknown")) return 0;

    int score = 0;
    bool has_abs_xy = TEST_BIT(EV_ABS, ev_bits) &&
                      ((TEST_BIT(ABS_X, abs_bits) && TEST_BIT(ABS_Y, abs_bits)) ||
                       (TEST_BIT(ABS_MT_POSITION_X, abs_bits) && TEST_BIT(ABS_MT_POSITION_Y, abs_bits)));
    bool has_touch = TEST_BIT(BTN_TOUCH, key_bits);
    bool has_mouse = TEST_BIT(EV_REL, ev_bits) && TEST_BIT(REL_X, rel_bits) &&
                     TEST_BIT(REL_Y, rel_bits) && TEST_BIT(BTN_LEFT, key_bits);

    if (has_abs_xy && has_touch) {
        score = 50;
        if (contains_ci(name, "atml") || contains_ci(name, "maxtouch") ||
            contains_ci(name, "touch") || contains_ci(name, "pnp0c50")) score = 100;
        if (contains_ci(name, "wacom") || contains_ci(name, "pen") || contains_ci(name, "stylus")) score = 40;
    } else if (has_mouse) {
        score = 20;
    }

    if (score > 0 && name_out && name_sz > 0) snprintf(name_out, name_sz, "%s", name);
    return score;
}

static bool detect_pointer(char *path_out, size_t path_sz, char *name_out, size_t name_sz)
{
    char best_path[64] = {0}, best_name[128] = "none";
    int best_score = 0;

    if (access("/dev/input/touchscreen", R_OK) == 0) {
        int s = score_pointer_evdev("/dev/input/touchscreen", best_name, sizeof(best_name));
        if (s > 0) {
            snprintf(path_out, path_sz, "/dev/input/touchscreen");
            snprintf(name_out, name_sz, "%s", best_name);
            return true;
        }
    }

    for (int i = 0; i < 32; i++) {
        char cand[64], cand_name[128];
        snprintf(cand, sizeof(cand), "/dev/input/event%d", i);
        int s = score_pointer_evdev(cand, cand_name, sizeof(cand_name));
        if (s > best_score) {
            best_score = s;
            snprintf(best_path, sizeof(best_path), "%s", cand);
            snprintf(best_name, sizeof(best_name), "%s", cand_name);
        }
    }

    if (best_score > 0) {
        snprintf(path_out, path_sz, "%s", best_path);
        snprintf(name_out, name_sz, "%s", best_name);
        return true;
    }
    snprintf(path_out, path_sz, "none");
    snprintf(name_out, name_sz, "not detected");
    return false;
}

static bool detect_keyboard(char *path_out, size_t path_sz)
{
    for (int i = 0; i < 32; i++) {
        char cand[64];
        snprintf(cand, sizeof(cand), "/dev/input/event%d", i);
        int fd = open(cand, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long ev_bits[NBITS(EV_MAX)] = {0}, key_bits[NBITS(KEY_MAX)] = {0};
        ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits);
        if (TEST_BIT(EV_KEY, ev_bits)) ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits);
        close(fd);
        if (TEST_BIT(KEY_TAB, key_bits) && TEST_BIT(KEY_ENTER, key_bits) && TEST_BIT(KEY_Q, key_bits)) {
            snprintf(path_out, path_sz, "%s", cand);
            return true;
        }
    }
    snprintf(path_out, path_sz, "none");
    return false;
}

int main(int argc, char **argv)
{
    const char *fb_path = getenv("LV_FBDEV_PATH");
    if (!fb_path || !*fb_path) fb_path = "/dev/fb0";
    const char *evdev_override = getenv("LV_EVDEV_PATH");

    bochix_prefs_load(&g.prefs);
    g.active_tab = 0;
    g.active_scene_idx = -1;
    g.selected_cat_shape = M3_SHAPE_COOKIE9;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fb") == 0 && i + 1 < argc) fb_path = argv[++i];
        else if (strcmp(argv[i], "--evdev") == 0 && i + 1 < argc) evdev_override = argv[++i];
        else if (strcmp(argv[i], "--dark") == 0) g.prefs.theme = THEME_M3_DARK;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    lv_init();
    lv_tick_set_cb(monotonic_ms);
    m3_shapes_init();

    lv_display_t *disp = lv_linux_fbdev_create();
    if (!disp) {
        fprintf(stderr, "ERROR: lv_linux_fbdev_create() failed\n");
        return 1;
    }
    lv_linux_fbdev_set_file(disp, fb_path);

    g.fb_w = lv_display_get_horizontal_resolution(disp);
    g.fb_h = lv_display_get_vertical_resolution(disp);
    snprintf(g.fb_path, sizeof(g.fb_path), "%s", fb_path);
    g.group = lv_group_create();

    bool have_ptr = false;
    if (evdev_override && *evdev_override) {
        snprintf(g.touch_path, sizeof(g.touch_path), "%s", evdev_override);
        score_pointer_evdev(g.touch_path, g.touch_name, sizeof(g.touch_name));
        have_ptr = true;
    } else {
        have_ptr = detect_pointer(g.touch_path, sizeof(g.touch_path), g.touch_name, sizeof(g.touch_name));
    }

    if (have_ptr) {
        lv_indev_t *ptr = lv_evdev_create(LV_INDEV_TYPE_POINTER, g.touch_path);
        if (ptr) lv_indev_set_display(ptr, disp);
    }
    if (detect_keyboard(g.kbd_path, sizeof(g.kbd_path))) {
        lv_indev_t *kbd = lv_evdev_create(LV_INDEV_TYPE_KEYPAD, g.kbd_path);
        if (kbd) {
            lv_indev_set_display(kbd, disp);
            lv_indev_set_group(kbd, g.group);
        }
    }

    init_backlight();
    emmc_inst_init();
    emmc_inst_get_snapshot(&g.emmc_snap);
    g.last_emmc_gen = g.emmc_snap.generation;
    g.show_install_tab = !g.emmc_snap.booted_from_emmc;

    ntp_sync_init();
    wifi_mgr_init();
    ha_client_init();
    web_cfg_start(8080);

    ha_client_get_snapshot(&g.ha_snap);
    g.last_ha_gen = g.ha_snap.generation;
    g.last_cfg_ver = g.ha_snap.cfg_version;

    init_styles();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_add_style(scr, &g.st_screen, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_ROW);

    build_nav_rail(scr);

    lv_obj_t *main_col = lv_obj_create(scr);
    lv_obj_remove_style_all(main_col);
    lv_obj_set_flex_grow(main_col, 1);
    lv_obj_set_height(main_col, LV_PCT(100));
    lv_obj_set_style_pad_hor(main_col, 18, 0);
    lv_obj_set_style_pad_ver(main_col, 12, 0);
    lv_obj_set_flex_flow(main_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(main_col, 12, 0);

    build_topbar(main_col);

    lv_obj_t *body = lv_obj_create(main_col);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);

    build_tab_beranda(body);
    build_tab_ruangan(body);
    build_tab_otomasi(body);
    build_tab_energi(body);
    build_tab_server(body);
    build_tab_wifi(body);
    build_tab_tema(body);
    build_tab_sistem(body);
    build_tab_install(body);

    build_catalog_modal(lv_layer_top());
    build_wifi_pw_modal(lv_layer_top());
    build_power_modal(lv_layer_top());
    build_standby_and_toast(lv_layer_top());
    show_bochix_splash(lv_layer_top());

    g.dimmer_overlay = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(g.dimmer_overlay);
    lv_obj_set_size(g.dimmer_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(g.dimmer_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g.dimmer_overlay, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(g.dimmer_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(g.dimmer_overlay, LV_OBJ_FLAG_SCROLLABLE);

    rebuild_dynamic_ui();
    add_log("BochiX Smart Home OS siap", false);
    add_log("Web Config aktif di port 8080", false);

    apply_screen_brightness(g.prefs.screen_bright);
    apply_theme();
    on_clock_timer(NULL);
    on_poll_timer(NULL);
    lv_timer_create(on_clock_timer, 2000, NULL);
    lv_timer_create(on_poll_timer, 500, NULL);

    fprintf(stderr, "bochix: running (%dx%d), input=%s (%s), bl=%s, web=:8080\n",
            (int)g.fb_w, (int)g.fb_h, g.touch_name, g.touch_path, g.bl_name);

    while (g_running) {
        uint32_t wait_ms = lv_timer_handler();
        if (wait_ms > 50) wait_ms = 50;
        if (wait_ms < 5) wait_ms = 5;
        struct timespec ts = { .tv_sec = 0, .tv_nsec = (long)wait_ms * 1000000L };
        nanosleep(&ts, NULL);
    }

    dismiss_splash();
    web_cfg_stop();
    ha_client_shutdown();
    wifi_mgr_shutdown();
    ntp_sync_shutdown();
    emmc_inst_shutdown();
    return 0;
}
