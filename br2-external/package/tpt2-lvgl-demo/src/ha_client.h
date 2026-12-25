#ifndef HA_CLIENT_H
#define HA_CLIENT_H

#include <stdbool.h>
#include <stdint.h>
#include "bochix_cfg.h"

#define BX_WATT_HIST_LEN 24

typedef enum {
    HA_STATE_UNCONFIGURED = 0,
    HA_STATE_CONNECTING,
    HA_STATE_CONNECTED,
    HA_STATE_ERROR,
} ha_conn_state_t;

typedef struct {
    bool valid;
    bool on;
    int  brightness_pct; /* 0..100 if light */
    char raw_state[24];
} bx_dev_state_t;

typedef struct {
    bool valid;
    bool on;
} bx_auto_state_t;

typedef struct {
    bool   valid;
    char   value_str[24];
} bx_sensor_state_t;

typedef struct {
    bool   status_valid;
    bool   online;
    bool   has_cpu;
    double cpu_pct;
    bool   has_ram;
    double ram_pct;
    bool   has_ram_used;
    double ram_used_gb;
    bool   has_ram_total;
    double ram_total_gb;
    bool   has_disk;
    double disk_pct;
    bool   has_disk_used;
    double disk_used_gb;
    bool   has_disk_total;
    double disk_total_gb;
    bool   has_temp;
    double temp_c;
    bool   has_uptime;
    char   uptime_str[32];
} bx_server_state_t;

typedef struct {
    bool   valid;
    bool   playing;
    bool   paused;
    bool   muted;
    char   state_str[20];
    char   title[128];
    char   artist[96];
    char   album[96];
    double duration_sec;
    double position_sec;
} bx_media_state_t;

typedef struct {
    bool   valid;
    bool   loading;
    double temp_c;
    int    humidity;
    double wind_kmh;
    int    wmo_code;
    char   cond_text[32];
    char   location[48];
    char   err_msg[64];
} bx_weather_t;

typedef struct {
    bool   has_power;
    bool   has_voltage;
    bool   has_current;
    bool   has_energy;
    double power_w;
    double voltage_v;
    double current_a;
    double energy_kwh;
    int    hist_count;
    int32_t watt_hist[BX_WATT_HIST_LEN];
    int32_t watt_peak;
} bx_pzem_t;

typedef struct {
    bochix_config_t cfg;
    uint32_t        cfg_version;

    ha_conn_state_t ha_state;
    char            ha_msg[128];

    bx_dev_state_t    devs[BX_MAX_DEVICES];
    bx_auto_state_t   autos[BX_MAX_AUTOS];
    bx_sensor_state_t sensors[BX_MAX_SENSORS];

    bool light_slider_valid;
    int  light_slider_pct;

    bool vol_slider_valid;
    int  vol_slider_pct;

    bool pc_status_valid;
    bool pc_online;

    bx_media_state_t media;

    bx_server_state_t servers[BX_MAX_SERVERS];

    bx_pzem_t    pzem;
    bx_weather_t weather;

    uint32_t generation;
} ha_snapshot_t;

void ha_client_init(void);
void ha_client_shutdown(void);
void ha_client_get_snapshot(ha_snapshot_t *out);

void ha_client_reload_config(void);
void ha_client_refresh_weather(void);
void ha_client_toggle_device(int idx);
void ha_client_set_light_brightness(int pct);
void ha_client_set_volume(int pct);
void ha_client_trigger_scene(int idx);
void ha_client_toggle_auto(int idx);
void ha_client_trigger_auto(int idx);
void ha_client_master_all_off(void);
void ha_client_pc_wake(void);
void ha_client_pc_sleep(void);
void ha_client_pc_shutdown(void);
void ha_client_media_play_pause(void);
void ha_client_media_prev(void);
void ha_client_media_next(void);
void ha_client_media_toggle_mute(void);

#endif /* HA_CLIENT_H */
