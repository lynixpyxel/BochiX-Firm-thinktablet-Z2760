#ifndef BOCHIX_CFG_H
#define BOCHIX_CFG_H

#include <stdbool.h>
#include <stdint.h>
#include "m3_shapes.h"

#define BOCHIX_CFG_DIR   "/etc/bochix"
#define BOCHIX_CFG_PATH  "/etc/bochix/config.json"
#define BOCHIX_PREF_PATH "/etc/bochix/prefs.json"

#define BX_MAX_DEVICES 16
#define BX_MAX_SCENES   4
#define BX_MAX_AUTOS    8
#define BX_MAX_SENSORS  4
#define BX_MAX_SERVERS  4

typedef enum {
    THEME_M3_LIGHT = 0,
    THEME_M3_DARK,
    THEME_CTP_LATTE,
    THEME_CTP_FRAPPE,
    THEME_CTP_MACCHIATO,
    THEME_CTP_MOCHA,
    THEME_COUNT
} bochix_theme_t;

typedef struct {
    char name[48];
    char room[32];
    char entity_id[96];
    char type[20]; /* light, switch, fan, lock, input_boolean */
    m3_shape_t shape_off;
    m3_shape_t shape_on;
} bx_dev_cfg_t;

typedef struct {
    char name[32];
    char entity_id[96];
} bx_scene_cfg_t;

typedef struct {
    char name[48];
    char desc[96];
    char entity_id[96];
    m3_shape_t shape;
} bx_auto_cfg_t;

typedef struct {
    char name[32];
    char entity_id[96];
    char unit[12];
    m3_shape_t shape;
} bx_sensor_cfg_t;

typedef struct {
    char name[48];
    char wol_entity[96];
    char shutdown_entity[96];
    char sleep_entity[96];
} bx_pc_cfg_t;

typedef struct {
    char name[48];
    char host[48];
    char status_entity[96];
    char cpu_entity[96];
    char ram_entity[96];
    char ram_used_entity[96];
    char ram_total_entity[96];
    char disk_entity[96];
    char disk_used_entity[96];
    char disk_total_entity[96];
    char temp_entity[96];
    char uptime_entity[96];
} bx_server_cfg_t;

typedef struct {
    char ha_url[160];
    char ha_token[280];
    int  poll_interval_sec;
    int  idle_oled_min;

    char   weather_name[48];
    double weather_lat;
    double weather_lon;

    char light_slider_name[48];
    char light_slider_entity[96];

    char vol_slider_name[48];
    char vol_slider_entity[96];

    char pzem_power_entity[96];
    char pzem_voltage_entity[96];
    char pzem_current_entity[96];
    char pzem_energy_entity[96];

    int dev_count;
    bx_dev_cfg_t devices[BX_MAX_DEVICES];

    int scene_count;
    bx_scene_cfg_t scenes[BX_MAX_SCENES];

    int auto_count;
    bx_auto_cfg_t autos[BX_MAX_AUTOS];

    int sensor_count;
    bx_sensor_cfg_t sensors[BX_MAX_SENSORS];

    bx_pc_cfg_t pc;

    int server_count;
    bx_server_cfg_t servers[BX_MAX_SERVERS];
} bochix_config_t;

typedef struct {
    bochix_theme_t theme;
    int            seed_idx;
    m3_motion_t    motion;
    int32_t        screen_bright;
    bool           use_dimmer;
} bochix_prefs_t;

void bochix_cfg_defaults(bochix_config_t *cfg);
bool bochix_cfg_load(bochix_config_t *cfg);
bool bochix_cfg_save_raw(const char *json_text, char *err_out, size_t err_sz);
char *bochix_cfg_read_raw(void);

void bochix_prefs_load(bochix_prefs_t *prefs);
void bochix_prefs_save(const bochix_prefs_t *prefs);

m3_shape_t bochix_shape_from_name(const char *s, m3_shape_t fallback);
const char *bochix_shape_key(m3_shape_t s);

#endif /* BOCHIX_CFG_H */
