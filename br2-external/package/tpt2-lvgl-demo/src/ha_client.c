#define _GNU_SOURCE
#include "ha_client.h"
#include "bochix_net.h"
#include "mini_json.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define MAX_CMD_QUEUE 16

typedef enum {
    HACMD_NONE = 0,
    HACMD_RELOAD_CFG,
    HACMD_REFRESH_WEATHER,
    HACMD_TOGGLE_DEV,
    HACMD_SET_LIGHT,
    HACMD_SET_VOL,
    HACMD_SCENE,
    HACMD_TOGGLE_AUTO,
    HACMD_TRIGGER_AUTO,
    HACMD_MASTER_OFF,
    HACMD_PC_WAKE,
    HACMD_PC_SLEEP,
    HACMD_PC_SHUTDOWN,
    HACMD_MEDIA_PLAY_PAUSE,
    HACMD_MEDIA_PREV,
    HACMD_MEDIA_NEXT,
    HACMD_MEDIA_TOGGLE_MUTE,
} ha_cmd_type_t;

typedef struct {
    ha_cmd_type_t type;
    int arg;
} ha_cmd_t;

static pthread_t g_thr;
static bool g_started = false;
static bool g_stop = false;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cv  = PTHREAD_COND_INITIALIZER;

static ha_cmd_t g_q[MAX_CMD_QUEUE];
static int g_q_head = 0, g_q_tail = 0, g_q_cnt = 0;

static ha_snapshot_t g_snap;

static const char *wmo_to_id(int code)
{
    if (code == 0) return "Cerah";
    if (code == 1 || code == 2) return "Cerah Berawan";
    if (code == 3) return "Berawan";
    if (code == 45 || code == 48) return "Berkabut";
    if (code >= 51 && code <= 57) return "Gerimis";
    if (code >= 61 && code <= 63) return "Hujan Ringan";
    if (code >= 65 && code <= 67) return "Hujan Lebat";
    if (code >= 80 && code <= 82) return "Hujan Lokal";
    if (code >= 95) return "Badai Petir";
    return "Berawan";
}

static void extract_domain(const char *entity_id, const char *fallback, char *out, size_t sz)
{
    if (entity_id && *entity_id) {
        const char *dot = strchr(entity_id, '.');
        if (dot && dot > entity_id) {
            size_t n = (size_t)(dot - entity_id);
            if (n >= sz) n = sz - 1;
            memcpy(out, entity_id, n);
            out[n] = '\0';
            return;
        }
    }
    snprintf(out, sz, "%s", (fallback && *fallback) ? fallback : "homeassistant");
}

static bool ha_call_service(const bochix_config_t *cfg, const char *domain,
                            const char *service, const char *json_body)
{
    if (!cfg->ha_url[0] || !cfg->ha_token[0]) return false;
    char url[280];
    snprintf(url, sizeof(url), "%s/api/services/%s/%s", cfg->ha_url, domain, service);
    char *resp = NULL;
    int st = bochix_http_req("POST", url, cfg->ha_token, json_body, &resp, NULL, 4);
    free(resp);
    return (st >= 200 && st < 300);
}

static void fetch_weather(const bochix_config_t *cfg)
{
    pthread_mutex_lock(&g_mtx);
    g_snap.weather.loading = true;
    snprintf(g_snap.weather.location, sizeof(g_snap.weather.location), "%s", cfg->weather_name);
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    char url[320];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m"
             "&timezone=Asia%%2FJakarta",
             cfg->weather_lat, cfg->weather_lon);

    char *resp = NULL;
    int st = bochix_http_req("GET", url, NULL, NULL, &resp, NULL, 5);
    if (st == 200 && resp) {
        mj_val_t *root = mj_parse(resp);
        if (root) {
            const mj_val_t *cur = mj_get(root, "current");
            if (cur && cur->type == MJ_OBJ) {
                double tc = mj_num(cur, "temperature_2m", 0.0);
                int hum = (int)lround(mj_num(cur, "relative_humidity_2m", 0.0));
                double wind = mj_num(cur, "wind_speed_10m", 0.0);
                int wmo = (int)mj_num(cur, "weather_code", 0);

                pthread_mutex_lock(&g_mtx);
                g_snap.weather.valid = true;
                g_snap.weather.loading = false;
                g_snap.weather.temp_c = tc;
                g_snap.weather.humidity = hum;
                g_snap.weather.wind_kmh = wind;
                g_snap.weather.wmo_code = wmo;
                snprintf(g_snap.weather.cond_text, sizeof(g_snap.weather.cond_text), "%s", wmo_to_id(wmo));
                g_snap.weather.err_msg[0] = '\0';
                g_snap.generation++;
                pthread_mutex_unlock(&g_mtx);
                mj_free(root);
                free(resp);
                return;
            }
            mj_free(root);
        }
    }
    free(resp);

    pthread_mutex_lock(&g_mtx);
    g_snap.weather.loading = false;
    snprintf(g_snap.weather.err_msg, sizeof(g_snap.weather.err_msg), "Cuaca gagal dimuat (cek internet)");
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);
}

static bool is_valid_ha_num(const char *s, double *out)
{
    if (!s || !*s) return false;
    if (strcasecmp(s, "unknown") == 0 || strcasecmp(s, "unavailable") == 0) return false;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || !isfinite(v)) return false;
    *out = v;
    return true;
}

static void poll_ha_states(const bochix_config_t *cfg)
{
    if (!cfg->ha_url[0] || !cfg->ha_token[0]) {
        pthread_mutex_lock(&g_mtx);
        g_snap.ha_state = HA_STATE_UNCONFIGURED;
        snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg),
                 "Belum terhubung ke Home Assistant. Buka Web Config :8080.");
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }

    char url[256];
    snprintf(url, sizeof(url), "%s/api/states", cfg->ha_url);
    char *resp = NULL;
    int st = bochix_http_req("GET", url, cfg->ha_token, NULL, &resp, NULL, 4);

    if (st != 200 || !resp) {
        free(resp);
        pthread_mutex_lock(&g_mtx);
        g_snap.ha_state = HA_STATE_ERROR;
        if (st == 401 || st == 403) {
            snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg), "Token Home Assistant ditolak (HTTP %d).", st);
        } else if (st < 0) {
            snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg), "Home Assistant tidak dapat dijangkau (%.75s).", cfg->ha_url);
        } else {
            snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg), "Gagal membaca Home Assistant (HTTP %d).", st);
        }
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }

    mj_val_t *arr = mj_parse(resp);
    free(resp);
    if (!arr || arr->type != MJ_ARR) {
        mj_free(arr);
        pthread_mutex_lock(&g_mtx);
        g_snap.ha_state = HA_STATE_ERROR;
        snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg), "Respon Home Assistant bukan JSON valid.");
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }

    pthread_mutex_lock(&g_mtx);
    g_snap.ha_state = HA_STATE_CONNECTED;
    snprintf(g_snap.ha_msg, sizeof(g_snap.ha_msg), "Terhubung ke %.100s", cfg->ha_url);

    for (const mj_val_t *it = arr->child; it; it = it->next) {
        if (it->type != MJ_OBJ) continue;
        const char *eid = mj_str(it, "entity_id", "");
        const char *stt = mj_str(it, "state", "");
        const mj_val_t *attr = mj_get(it, "attributes");
        if (!*eid) continue;

        bool is_on = (strcasecmp(stt, "on") == 0 || strcasecmp(stt, "playing") == 0 ||
                      strcasecmp(stt, "unlocked") == 0 || strcasecmp(stt, "open") == 0);
        bool is_unavail = (strcasecmp(stt, "unavailable") == 0 || strcasecmp(stt, "unknown") == 0);

        /* Match devices */
        for (int i = 0; i < cfg->dev_count; i++) {
            if (cfg->devices[i].entity_id[0] && strcmp(eid, cfg->devices[i].entity_id) == 0) {
                g_snap.devs[i].valid = !is_unavail;
                g_snap.devs[i].on = is_on;
                snprintf(g_snap.devs[i].raw_state, sizeof(g_snap.devs[i].raw_state), "%.23s", stt);
                double br = mj_num(attr, "brightness", -1.0);
                if (br >= 0.0) g_snap.devs[i].brightness_pct = (int)lround((br * 100.0) / 255.0);
                else g_snap.devs[i].brightness_pct = is_on ? 100 : 0;
            }
        }

        /* Match automations */
        for (int i = 0; i < cfg->auto_count; i++) {
            if (cfg->autos[i].entity_id[0] && strcmp(eid, cfg->autos[i].entity_id) == 0) {
                g_snap.autos[i].valid = !is_unavail;
                g_snap.autos[i].on = is_on;
            }
        }

        /* Match sensors */
        for (int i = 0; i < cfg->sensor_count; i++) {
            if (cfg->sensors[i].entity_id[0] && strcmp(eid, cfg->sensors[i].entity_id) == 0) {
                g_snap.sensors[i].valid = !is_unavail;
                double nv = 0.0;
                if (is_valid_ha_num(stt, &nv)) {
                    if (fabs(nv) >= 100.0) snprintf(g_snap.sensors[i].value_str, 24, "%.0f", nv);
                    else snprintf(g_snap.sensors[i].value_str, 24, "%.1f", nv);
                } else {
                    snprintf(g_snap.sensors[i].value_str, 24, "%s", is_unavail ? "-" : stt);
                }
            }
        }

        /* Match light_slider (Bardi) */
        if (cfg->light_slider_entity[0] && strcmp(eid, cfg->light_slider_entity) == 0) {
            g_snap.light_slider_valid = !is_unavail;
            if (!is_on) {
                g_snap.light_slider_pct = 0;
            } else {
                double br = mj_num(attr, "brightness", 255.0);
                int pct = (int)lround((br * 100.0) / 255.0);
                if (pct < 1) pct = 1;
                if (pct > 100) pct = 100;
                g_snap.light_slider_pct = pct;
            }
        }

        /* Match volume_slider + media player metadata (PC via HASS.Agent media_player) */
        if (cfg->vol_slider_entity[0] && strcmp(eid, cfg->vol_slider_entity) == 0) {
            g_snap.vol_slider_valid = !is_unavail;
            double vl = mj_num(attr, "volume_level", -1.0);
            if (vl >= 0.0 && vl <= 1.01) {
                g_snap.vol_slider_pct = (int)lround(vl * 100.0);
            } else {
                double nv = 0.0;
                if (is_valid_ha_num(stt, &nv)) {
                    int pct = (int)lround(nv);
                    if (pct < 0) pct = 0;
                    if (pct > 100) pct = 100;
                    g_snap.vol_slider_pct = pct;
                }
            }
            g_snap.media.valid = !is_unavail;
            g_snap.media.playing = (strcasecmp(stt, "playing") == 0);
            g_snap.media.paused  = (strcasecmp(stt, "paused") == 0);
            g_snap.media.muted   = mj_bool(attr, "is_volume_muted", false);
            snprintf(g_snap.media.state_str, sizeof(g_snap.media.state_str), "%s", stt);
            snprintf(g_snap.media.title, sizeof(g_snap.media.title), "%s", mj_str(attr, "media_title", ""));
            snprintf(g_snap.media.artist, sizeof(g_snap.media.artist), "%s", mj_str(attr, "media_artist", ""));
            snprintf(g_snap.media.album, sizeof(g_snap.media.album), "%s", mj_str(attr, "media_album_name", ""));
            g_snap.media.duration_sec = mj_num(attr, "media_duration", 0.0);
            g_snap.media.position_sec = mj_num(attr, "media_position", 0.0);
        }

        /* Match PZEM power / voltage / current / energy */
        double nv = 0.0;
        if (cfg->pzem_power_entity[0] && strcmp(eid, cfg->pzem_power_entity) == 0 && is_valid_ha_num(stt, &nv)) {
            g_snap.pzem.has_power = true;
            g_snap.pzem.power_w = nv;
            int32_t iw = (int32_t)lround(nv);
            if (iw < 0) iw = 0;
            if (g_snap.pzem.hist_count < BX_WATT_HIST_LEN) {
                g_snap.pzem.watt_hist[g_snap.pzem.hist_count++] = iw;
            } else {
                memmove(&g_snap.pzem.watt_hist[0], &g_snap.pzem.watt_hist[1],
                        (BX_WATT_HIST_LEN - 1) * sizeof(int32_t));
                g_snap.pzem.watt_hist[BX_WATT_HIST_LEN - 1] = iw;
            }
            if (iw > g_snap.pzem.watt_peak) g_snap.pzem.watt_peak = iw;
        }
        if (cfg->pzem_voltage_entity[0] && strcmp(eid, cfg->pzem_voltage_entity) == 0 && is_valid_ha_num(stt, &nv)) {
            g_snap.pzem.has_voltage = true;
            g_snap.pzem.voltage_v = nv;
        }
        if (cfg->pzem_current_entity[0] && strcmp(eid, cfg->pzem_current_entity) == 0 && is_valid_ha_num(stt, &nv)) {
            g_snap.pzem.has_current = true;
            g_snap.pzem.current_a = nv;
        }
        if (cfg->pzem_energy_entity[0] && strcmp(eid, cfg->pzem_energy_entity) == 0 && is_valid_ha_num(stt, &nv)) {
            g_snap.pzem.has_energy = true;
            g_snap.pzem.energy_kwh = nv;
        }

        /* Match PC control WoL status */
        if (cfg->pc.wol_entity[0] && strcmp(eid, cfg->pc.wol_entity) == 0) {
            g_snap.pc_status_valid = !is_unavail;
            g_snap.pc_online = is_on;
        }

        /* Match Server telemetry cards */
        for (int i = 0; i < cfg->server_count; i++) {
            const bx_server_cfg_t *sc = &cfg->servers[i];
            bx_server_state_t *ss = &g_snap.servers[i];
            if (sc->status_entity[0] && strcmp(eid, sc->status_entity) == 0) {
                ss->status_valid = !is_unavail;
                ss->online = is_on;
            }
            if (sc->cpu_entity[0] && strcmp(eid, sc->cpu_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_cpu = true; ss->cpu_pct = nv; }
                else { ss->has_cpu = false; }
            }
            if (sc->ram_entity[0] && strcmp(eid, sc->ram_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_ram = true; ss->ram_pct = nv; }
                else { ss->has_ram = false; }
            }
            if (sc->ram_used_entity[0] && strcmp(eid, sc->ram_used_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_ram_used = true; ss->ram_used_gb = nv; }
                else { ss->has_ram_used = false; }
            }
            if (sc->ram_total_entity[0] && strcmp(eid, sc->ram_total_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_ram_total = true; ss->ram_total_gb = nv; }
                else { ss->has_ram_total = false; }
            }
            if (sc->disk_entity[0] && strcmp(eid, sc->disk_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_disk = true; ss->disk_pct = nv; }
                else { ss->has_disk = false; }
            }
            if (sc->disk_used_entity[0] && strcmp(eid, sc->disk_used_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_disk_used = true; ss->disk_used_gb = nv; }
                else { ss->has_disk_used = false; }
            }
            if (sc->disk_total_entity[0] && strcmp(eid, sc->disk_total_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_disk_total = true; ss->disk_total_gb = nv; }
                else { ss->has_disk_total = false; }
            }
            if (sc->temp_entity[0] && strcmp(eid, sc->temp_entity) == 0) {
                if (is_valid_ha_num(stt, &nv)) { ss->has_temp = true; ss->temp_c = nv; }
                else { ss->has_temp = false; }
            }
            if (sc->uptime_entity[0] && strcmp(eid, sc->uptime_entity) == 0) {
                if (!is_unavail && stt[0]) {
                    ss->has_uptime = true;
                    if (is_valid_ha_num(stt, &nv)) {
                        long hrs = (long)floor(nv);
                        if (hrs >= 24) snprintf(ss->uptime_str, sizeof(ss->uptime_str), "%ldh %ldj", hrs / 24, hrs % 24);
                        else snprintf(ss->uptime_str, sizeof(ss->uptime_str), "%.1f jam", nv);
                    } else {
                        snprintf(ss->uptime_str, sizeof(ss->uptime_str), "%.28s", stt);
                    }
                } else {
                    ss->has_uptime = false;
                }
            }
        }
    }

    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);
    mj_free(arr);
}

static void handle_cmd(const ha_cmd_t *cmd, bochix_config_t *cfg, time_t *last_weather)
{
    char esc[128], body[256], dom[32];

    switch (cmd->type) {
    case HACMD_RELOAD_CFG: {
        bochix_config_t next;
        bochix_cfg_load(&next);
        *cfg = next;
        pthread_mutex_lock(&g_mtx);
        g_snap.cfg = next;
        g_snap.cfg_version++;
        memset(g_snap.devs, 0, sizeof(g_snap.devs));
        memset(g_snap.autos, 0, sizeof(g_snap.autos));
        memset(g_snap.sensors, 0, sizeof(g_snap.sensors));
        g_snap.light_slider_valid = false;
        g_snap.vol_slider_valid = false;
        g_snap.pc_status_valid = false;
        g_snap.pc_online = false;
        memset(g_snap.servers, 0, sizeof(g_snap.servers));
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        poll_ha_states(cfg);
        fetch_weather(cfg);
        *last_weather = time(NULL);
        break;
    }
    case HACMD_REFRESH_WEATHER:
        fetch_weather(cfg);
        *last_weather = time(NULL);
        break;
    case HACMD_TOGGLE_DEV: {
        int i = cmd->arg;
        if (i < 0 || i >= cfg->dev_count || !cfg->devices[i].entity_id[0]) break;
        extract_domain(cfg->devices[i].entity_id, cfg->devices[i].type, dom, sizeof(dom));
        mj_escape_str(cfg->devices[i].entity_id, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        const char *svc = "toggle";
        if (strcmp(dom, "lock") == 0) {
            bool cur_on = false;
            pthread_mutex_lock(&g_mtx); cur_on = g_snap.devs[i].on; pthread_mutex_unlock(&g_mtx);
            svc = cur_on ? "lock" : "unlock";
        }
        ha_call_service(cfg, dom, svc, body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_SET_LIGHT: {
        if (!cfg->light_slider_entity[0]) break;
        int pct = cmd->arg;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        mj_escape_str(cfg->light_slider_entity, esc, sizeof(esc));
        if (pct == 0) {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
            ha_call_service(cfg, "light", "turn_off", body);
        } else {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"brightness_pct\":%d}", esc, pct);
            ha_call_service(cfg, "light", "turn_on", body);
        }
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_SET_VOL: {
        if (!cfg->vol_slider_entity[0]) break;
        int pct = cmd->arg;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        extract_domain(cfg->vol_slider_entity, "media_player", dom, sizeof(dom));
        mj_escape_str(cfg->vol_slider_entity, esc, sizeof(esc));
        if (strcmp(dom, "media_player") == 0) {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"volume_level\":%.2f}", esc, pct / 100.0);
            ha_call_service(cfg, "media_player", "volume_set", body);
        } else {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"value\":%d}", esc, pct);
            ha_call_service(cfg, dom, "set_value", body);
        }
        usleep(200000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_SCENE: {
        int i = cmd->arg;
        if (i < 0 || i >= cfg->scene_count || !cfg->scenes[i].entity_id[0]) break;
        extract_domain(cfg->scenes[i].entity_id, "scene", dom, sizeof(dom));
        mj_escape_str(cfg->scenes[i].entity_id, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, "turn_on", body);
        usleep(300000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_TOGGLE_AUTO: {
        int i = cmd->arg;
        if (i < 0 || i >= cfg->auto_count || !cfg->autos[i].entity_id[0]) break;
        extract_domain(cfg->autos[i].entity_id, "automation", dom, sizeof(dom));
        mj_escape_str(cfg->autos[i].entity_id, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, "toggle", body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_TRIGGER_AUTO: {
        int i = cmd->arg;
        if (i < 0 || i >= cfg->auto_count || !cfg->autos[i].entity_id[0]) break;
        extract_domain(cfg->autos[i].entity_id, "automation", dom, sizeof(dom));
        mj_escape_str(cfg->autos[i].entity_id, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, strcmp(dom, "script") == 0 ? "turn_on" : "trigger", body);
        break;
    }
    case HACMD_MASTER_OFF: {
        for (int i = 0; i < cfg->dev_count; i++) {
            if (!cfg->devices[i].entity_id[0]) continue;
            extract_domain(cfg->devices[i].entity_id, cfg->devices[i].type, dom, sizeof(dom));
            if (strcmp(dom, "lock") == 0) continue;
            mj_escape_str(cfg->devices[i].entity_id, esc, sizeof(esc));
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
            ha_call_service(cfg, "homeassistant", "turn_off", body);
        }
        usleep(350000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_PC_WAKE: {
        if (!cfg->pc.wol_entity[0]) break;
        extract_domain(cfg->pc.wol_entity, "switch", dom, sizeof(dom));
        mj_escape_str(cfg->pc.wol_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, "turn_on", body);
        usleep(300000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_PC_SLEEP: {
        if (!cfg->pc.sleep_entity[0]) break;
        extract_domain(cfg->pc.sleep_entity, "button", dom, sizeof(dom));
        mj_escape_str(cfg->pc.sleep_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, strcmp(dom, "button") == 0 ? "press" : "turn_on", body);
        usleep(300000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_PC_SHUTDOWN: {
        if (!cfg->pc.shutdown_entity[0]) break;
        extract_domain(cfg->pc.shutdown_entity, "button", dom, sizeof(dom));
        mj_escape_str(cfg->pc.shutdown_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, dom, strcmp(dom, "button") == 0 ? "press" : "turn_off", body);
        usleep(300000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_MEDIA_PLAY_PAUSE: {
        if (!cfg->vol_slider_entity[0]) break;
        mj_escape_str(cfg->vol_slider_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, "media_player", "media_play_pause", body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_MEDIA_PREV: {
        if (!cfg->vol_slider_entity[0]) break;
        mj_escape_str(cfg->vol_slider_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, "media_player", "media_previous_track", body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_MEDIA_NEXT: {
        if (!cfg->vol_slider_entity[0]) break;
        mj_escape_str(cfg->vol_slider_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", esc);
        ha_call_service(cfg, "media_player", "media_next_track", body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    case HACMD_MEDIA_TOGGLE_MUTE: {
        if (!cfg->vol_slider_entity[0]) break;
        pthread_mutex_lock(&g_mtx);
        bool next_mute = !g_snap.media.muted;
        pthread_mutex_unlock(&g_mtx);
        mj_escape_str(cfg->vol_slider_entity, esc, sizeof(esc));
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"is_volume_muted\":%s}",
                 esc, next_mute ? "true" : "false");
        ha_call_service(cfg, "media_player", "volume_mute", body);
        usleep(250000);
        poll_ha_states(cfg);
        break;
    }
    default:
        break;
    }
}

static void *ha_worker(void *arg)
{
    (void)arg;
    bochix_config_t cfg;
    bochix_cfg_load(&cfg);

    pthread_mutex_lock(&g_mtx);
    g_snap.cfg = cfg;
    g_snap.cfg_version = 1;
    snprintf(g_snap.weather.location, sizeof(g_snap.weather.location), "%s", cfg.weather_name);
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    sleep(2);
    if (!g_stop) {
        fetch_weather(&cfg);
        poll_ha_states(&cfg);
    }

    time_t last_ha = time(NULL);
    time_t last_weather = time(NULL);

    while (!g_stop) {
        ha_cmd_t cmd = { HACMD_NONE, 0 };

        pthread_mutex_lock(&g_mtx);
        if (g_q_cnt == 0) {
            struct timespec wt;
            clock_gettime(CLOCK_REALTIME, &wt);
            wt.tv_sec += 1;
            pthread_cond_timedwait(&g_cv, &g_mtx, &wt);
        }
        if (g_q_cnt > 0) {
            cmd = g_q[g_q_head];
            g_q_head = (g_q_head + 1) % MAX_CMD_QUEUE;
            g_q_cnt--;
        }
        pthread_mutex_unlock(&g_mtx);

        if (g_stop) break;

        if (cmd.type != HACMD_NONE) {
            handle_cmd(&cmd, &cfg, &last_weather);
            last_ha = time(NULL);
            continue;
        }

        time_t now = time(NULL);
        if (now - last_ha >= cfg.poll_interval_sec) {
            poll_ha_states(&cfg);
            last_ha = now;
        }
        if (now - last_weather >= (g_snap.weather.valid ? 900 : 30)) {
            fetch_weather(&cfg);
            last_weather = now;
        }
    }
    return NULL;
}

static void push_cmd(ha_cmd_type_t type, int arg)
{
    pthread_mutex_lock(&g_mtx);
    if (g_q_cnt < MAX_CMD_QUEUE) {
        g_q[g_q_tail] = (ha_cmd_t){ type, arg };
        g_q_tail = (g_q_tail + 1) % MAX_CMD_QUEUE;
        g_q_cnt++;
        pthread_cond_signal(&g_cv);
    }
    pthread_mutex_unlock(&g_mtx);
}

void ha_client_init(void)
{
    memset(&g_snap, 0, sizeof(g_snap));
    bochix_cfg_load(&g_snap.cfg);
    g_snap.cfg_version = 1;
    g_snap.ha_state = (g_snap.cfg.ha_url[0] && g_snap.cfg.ha_token[0])
                      ? HA_STATE_CONNECTING : HA_STATE_UNCONFIGURED;
    snprintf(g_snap.weather.location, sizeof(g_snap.weather.location), "%s", g_snap.cfg.weather_name);
    g_stop = false;
    if (pthread_create(&g_thr, NULL, ha_worker, NULL) == 0) {
        g_started = true;
    }
}

void ha_client_shutdown(void)
{
    if (!g_started) return;
    pthread_mutex_lock(&g_mtx);
    g_stop = true;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
    pthread_join(g_thr, NULL);
    g_started = false;
}

void ha_client_get_snapshot(ha_snapshot_t *out)
{
    if (!out) return;
    pthread_mutex_lock(&g_mtx);
    *out = g_snap;
    pthread_mutex_unlock(&g_mtx);
}

void ha_client_reload_config(void)          { push_cmd(HACMD_RELOAD_CFG, 0); }
void ha_client_refresh_weather(void)        { push_cmd(HACMD_REFRESH_WEATHER, 0); }
void ha_client_toggle_device(int idx)       { push_cmd(HACMD_TOGGLE_DEV, idx); }
void ha_client_set_light_brightness(int p)  { push_cmd(HACMD_SET_LIGHT, p); }
void ha_client_set_volume(int p)            { push_cmd(HACMD_SET_VOL, p); }
void ha_client_trigger_scene(int idx)       { push_cmd(HACMD_SCENE, idx); }
void ha_client_toggle_auto(int idx)         { push_cmd(HACMD_TOGGLE_AUTO, idx); }
void ha_client_trigger_auto(int idx)        { push_cmd(HACMD_TRIGGER_AUTO, idx); }
void ha_client_master_all_off(void)         { push_cmd(HACMD_MASTER_OFF, 0); }
void ha_client_pc_wake(void)                { push_cmd(HACMD_PC_WAKE, 0); }
void ha_client_pc_sleep(void)               { push_cmd(HACMD_PC_SLEEP, 0); }
void ha_client_pc_shutdown(void)            { push_cmd(HACMD_PC_SHUTDOWN, 0); }
void ha_client_media_play_pause(void)       { push_cmd(HACMD_MEDIA_PLAY_PAUSE, 0); }
void ha_client_media_prev(void)             { push_cmd(HACMD_MEDIA_PREV, 0); }
void ha_client_media_next(void)             { push_cmd(HACMD_MEDIA_NEXT, 0); }
void ha_client_media_toggle_mute(void)      { push_cmd(HACMD_MEDIA_TOGGLE_MUTE, 0); }
