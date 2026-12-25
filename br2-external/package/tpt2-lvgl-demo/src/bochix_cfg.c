#define _GNU_SOURCE
#include "bochix_cfg.h"
#include "mini_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const SHAPE_KEYS[M3_SHAPE_COUNT] = {
    "circle", "square", "slanted", "arch", "oval", "pill",
    "triangle", "diamond", "clover4", "cookie9", "soft_burst", "sunny12"
};

m3_shape_t bochix_shape_from_name(const char *s, m3_shape_t fallback)
{
    if (!s || !*s) return fallback;
    for (int i = 0; i < M3_SHAPE_COUNT; i++) {
        if (strcasecmp(s, SHAPE_KEYS[i]) == 0) return (m3_shape_t)i;
    }
    return fallback;
}

const char *bochix_shape_key(m3_shape_t s)
{
    if ((int)s < 0 || (int)s >= M3_SHAPE_COUNT) return "circle";
    return SHAPE_KEYS[s];
}

void bochix_cfg_defaults(bochix_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->poll_interval_sec = 3;
    cfg->idle_oled_min = 10;
    snprintf(cfg->weather_name, sizeof(cfg->weather_name), "Haurpanggung, Garut");
    cfg->weather_lat = -7.2167;
    cfg->weather_lon = 107.9000;
    snprintf(cfg->light_slider_name, sizeof(cfg->light_slider_name), "Lampu Bardi");
    snprintf(cfg->vol_slider_name, sizeof(cfg->vol_slider_name), "Volume PC");

    cfg->sensor_count = 4;
    cfg->sensors[0] = (bx_sensor_cfg_t){ "Daya",     "", "W",   M3_SHAPE_SUNNY12 };
    cfg->sensors[1] = (bx_sensor_cfg_t){ "Tegangan", "", "V",   M3_SHAPE_CLOVER4 };
    cfg->sensors[2] = (bx_sensor_cfg_t){ "Arus",     "", "A",   M3_SHAPE_ARCH    };
    cfg->sensors[3] = (bx_sensor_cfg_t){ "Energi",   "", "kWh", M3_SHAPE_CIRCLE  };
    snprintf(cfg->pc.name, sizeof(cfg->pc.name), "PC Utama");
}

static char *read_file_all(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || sz > 256 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t nr = fread(buf, 1, (size_t)sz, f);
    buf[nr] = '\0';
    fclose(f);
    return buf;
}

static bool parse_config_into(const mj_val_t *root, bochix_config_t *cfg)
{
    if (!root || root->type != MJ_OBJ) return false;
    bochix_cfg_defaults(cfg);

    snprintf(cfg->ha_url, sizeof(cfg->ha_url), "%s", mj_str(root, "ha_url", ""));
    /* Trim trailing slash from ha_url */
    size_t ulen = strlen(cfg->ha_url);
    while (ulen > 0 && cfg->ha_url[ulen - 1] == '/') cfg->ha_url[--ulen] = '\0';

    snprintf(cfg->ha_token, sizeof(cfg->ha_token), "%s", mj_str(root, "ha_token", ""));
    cfg->poll_interval_sec = (int)mj_num(root, "poll_interval_sec", 3);
    if (cfg->poll_interval_sec < 1) cfg->poll_interval_sec = 1;
    if (cfg->poll_interval_sec > 60) cfg->poll_interval_sec = 60;

    cfg->idle_oled_min = (int)mj_num(root, "idle_oled_min", 10);
    if (cfg->idle_oled_min < 0) cfg->idle_oled_min = 0;

    const mj_val_t *w = mj_get(root, "weather");
    if (w && w->type == MJ_OBJ) {
        snprintf(cfg->weather_name, sizeof(cfg->weather_name), "%s",
                 mj_str(w, "name", "Haurpanggung, Garut"));
        cfg->weather_lat = mj_num(w, "lat", -7.2167);
        cfg->weather_lon = mj_num(w, "lon", 107.9000);
    }

    const mj_val_t *ls = mj_get(root, "light_slider");
    if (ls && ls->type == MJ_OBJ) {
        snprintf(cfg->light_slider_name, sizeof(cfg->light_slider_name), "%s",
                 mj_str(ls, "name", "Lampu Bardi"));
        snprintf(cfg->light_slider_entity, sizeof(cfg->light_slider_entity), "%s",
                 mj_str(ls, "entity_id", ""));
    }

    const mj_val_t *vs = mj_get(root, "volume_slider");
    if (vs && vs->type == MJ_OBJ) {
        snprintf(cfg->vol_slider_name, sizeof(cfg->vol_slider_name), "%s",
                 mj_str(vs, "name", "Volume PC"));
        snprintf(cfg->vol_slider_entity, sizeof(cfg->vol_slider_entity), "%s",
                 mj_str(vs, "entity_id", ""));
    }

    const mj_val_t *ps = mj_get(root, "power_sensor");
    if (ps && ps->type == MJ_OBJ) {
        snprintf(cfg->pzem_power_entity, sizeof(cfg->pzem_power_entity), "%s",
                 mj_str(ps, "power_entity", ""));
        snprintf(cfg->pzem_voltage_entity, sizeof(cfg->pzem_voltage_entity), "%s",
                 mj_str(ps, "voltage_entity", ""));
        snprintf(cfg->pzem_current_entity, sizeof(cfg->pzem_current_entity), "%s",
                 mj_str(ps, "current_entity", ""));
        snprintf(cfg->pzem_energy_entity, sizeof(cfg->pzem_energy_entity), "%s",
                 mj_str(ps, "energy_entity", ""));
    }

    const mj_val_t *devs = mj_get(root, "devices");
    if (devs && devs->type == MJ_ARR) {
        size_t n = mj_arr_len(devs);
        if (n > BX_MAX_DEVICES) n = BX_MAX_DEVICES;
        cfg->dev_count = 0;
        for (size_t i = 0; i < n; i++) {
            const mj_val_t *it = mj_arr_at(devs, i);
            if (!it || it->type != MJ_OBJ) continue;
            bx_dev_cfg_t *d = &cfg->devices[cfg->dev_count++];
            snprintf(d->name, sizeof(d->name), "%s", mj_str(it, "name", "Perangkat"));
            snprintf(d->room, sizeof(d->room), "%s", mj_str(it, "room", "Utama"));
            snprintf(d->entity_id, sizeof(d->entity_id), "%s", mj_str(it, "entity_id", ""));
            snprintf(d->type, sizeof(d->type), "%s", mj_str(it, "type", "switch"));
            d->shape_off = bochix_shape_from_name(mj_str(it, "shape_off", "circle"), M3_SHAPE_CIRCLE);
            d->shape_on  = bochix_shape_from_name(mj_str(it, "shape_on", "soft_burst"), M3_SHAPE_SOFT_BURST);
        }
    }

    const mj_val_t *scs = mj_get(root, "scenes");
    if (scs && scs->type == MJ_ARR) {
        size_t n = mj_arr_len(scs);
        if (n > BX_MAX_SCENES) n = BX_MAX_SCENES;
        cfg->scene_count = 0;
        for (size_t i = 0; i < n; i++) {
            const mj_val_t *it = mj_arr_at(scs, i);
            if (!it || it->type != MJ_OBJ) continue;
            bx_scene_cfg_t *s = &cfg->scenes[cfg->scene_count++];
            snprintf(s->name, sizeof(s->name), "%s", mj_str(it, "name", "Adegan"));
            snprintf(s->entity_id, sizeof(s->entity_id), "%s", mj_str(it, "entity_id", ""));
        }
    }

    const mj_val_t *aus = mj_get(root, "automations");
    if (aus && aus->type == MJ_ARR) {
        size_t n = mj_arr_len(aus);
        if (n > BX_MAX_AUTOS) n = BX_MAX_AUTOS;
        cfg->auto_count = 0;
        for (size_t i = 0; i < n; i++) {
            const mj_val_t *it = mj_arr_at(aus, i);
            if (!it || it->type != MJ_OBJ) continue;
            bx_auto_cfg_t *a = &cfg->autos[cfg->auto_count++];
            snprintf(a->name, sizeof(a->name), "%s", mj_str(it, "name", "Otomasi"));
            snprintf(a->desc, sizeof(a->desc), "%s", mj_str(it, "desc", ""));
            snprintf(a->entity_id, sizeof(a->entity_id), "%s", mj_str(it, "entity_id", ""));
            a->shape = bochix_shape_from_name(mj_str(it, "shape", "sunny12"), M3_SHAPE_SUNNY12);
        }
    }

    const mj_val_t *sns = mj_get(root, "sensors");
    if (sns && sns->type == MJ_ARR) {
        size_t n = mj_arr_len(sns);
        if (n > BX_MAX_SENSORS) n = BX_MAX_SENSORS;
        if (n > 0) {
            cfg->sensor_count = 0;
            for (size_t i = 0; i < n; i++) {
                const mj_val_t *it = mj_arr_at(sns, i);
                if (!it || it->type != MJ_OBJ) continue;
                bx_sensor_cfg_t *s = &cfg->sensors[cfg->sensor_count++];
                snprintf(s->name, sizeof(s->name), "%s", mj_str(it, "name", "Sensor"));
                snprintf(s->entity_id, sizeof(s->entity_id), "%s", mj_str(it, "entity_id", ""));
                snprintf(s->unit, sizeof(s->unit), "%s", mj_str(it, "unit", ""));
                s->shape = bochix_shape_from_name(mj_str(it, "shape", "circle"), M3_SHAPE_CIRCLE);
            }
        }
    }

    const mj_val_t *pc = mj_get(root, "pc_control");
    if (pc && pc->type == MJ_OBJ) {
        snprintf(cfg->pc.name, sizeof(cfg->pc.name), "%s", mj_str(pc, "name", "PC Utama"));
        snprintf(cfg->pc.wol_entity, sizeof(cfg->pc.wol_entity), "%s", mj_str(pc, "wol_entity", ""));
        snprintf(cfg->pc.shutdown_entity, sizeof(cfg->pc.shutdown_entity), "%s", mj_str(pc, "shutdown_entity", ""));
        snprintf(cfg->pc.sleep_entity, sizeof(cfg->pc.sleep_entity), "%s", mj_str(pc, "sleep_entity", ""));
    }

    const mj_val_t *srvs = mj_get(root, "servers");
    if (srvs && srvs->type == MJ_ARR) {
        size_t n = mj_arr_len(srvs);
        if (n > BX_MAX_SERVERS) n = BX_MAX_SERVERS;
        cfg->server_count = 0;
        for (size_t i = 0; i < n; i++) {
            const mj_val_t *it = mj_arr_at(srvs, i);
            if (!it || it->type != MJ_OBJ) continue;
            bx_server_cfg_t *sv = &cfg->servers[cfg->server_count++];
            snprintf(sv->name, sizeof(sv->name), "%s", mj_str(it, "name", "Server"));
            snprintf(sv->host, sizeof(sv->host), "%s", mj_str(it, "host", ""));
            snprintf(sv->status_entity, sizeof(sv->status_entity), "%s", mj_str(it, "status_entity", ""));
            snprintf(sv->cpu_entity, sizeof(sv->cpu_entity), "%s", mj_str(it, "cpu_entity", ""));
            snprintf(sv->ram_entity, sizeof(sv->ram_entity), "%s", mj_str(it, "ram_entity", ""));
            snprintf(sv->ram_used_entity, sizeof(sv->ram_used_entity), "%s", mj_str(it, "ram_used_entity", ""));
            snprintf(sv->ram_total_entity, sizeof(sv->ram_total_entity), "%s", mj_str(it, "ram_total_entity", ""));
            snprintf(sv->disk_entity, sizeof(sv->disk_entity), "%s", mj_str(it, "disk_entity", ""));
            snprintf(sv->disk_used_entity, sizeof(sv->disk_used_entity), "%s", mj_str(it, "disk_used_entity", ""));
            snprintf(sv->disk_total_entity, sizeof(sv->disk_total_entity), "%s", mj_str(it, "disk_total_entity", ""));
            snprintf(sv->temp_entity, sizeof(sv->temp_entity), "%s", mj_str(it, "temp_entity", ""));
            snprintf(sv->uptime_entity, sizeof(sv->uptime_entity), "%s", mj_str(it, "uptime_entity", ""));
        }
    }
    return true;
}

bool bochix_cfg_load(bochix_config_t *cfg)
{
    bochix_cfg_defaults(cfg);
    char *raw = read_file_all(BOCHIX_CFG_PATH);
    if (!raw) return false;
    mj_val_t *root = mj_parse(raw);
    free(raw);
    if (!root) return false;
    bool ok = parse_config_into(root, cfg);
    mj_free(root);
    return ok;
}

char *bochix_cfg_read_raw(void)
{
    char *raw = read_file_all(BOCHIX_CFG_PATH);
    if (raw) return raw;
    const char *def =
        "{\n"
        "  \"ha_url\": \"\",\n"
        "  \"ha_token\": \"\",\n"
        "  \"poll_interval_sec\": 3,\n"
        "  \"idle_oled_min\": 10,\n"
        "  \"weather\": { \"name\": \"Haurpanggung, Garut\", \"lat\": -7.2167, \"lon\": 107.9000 },\n"
        "  \"light_slider\": { \"name\": \"Lampu Bardi\", \"entity_id\": \"\" },\n"
        "  \"volume_slider\": { \"name\": \"Volume PC\", \"entity_id\": \"\" },\n"
        "  \"power_sensor\": { \"power_entity\": \"\", \"voltage_entity\": \"\", \"current_entity\": \"\", \"energy_entity\": \"\" },\n"
        "  \"devices\": [],\n"
        "  \"scenes\": [],\n"
        "  \"automations\": [],\n"
        "  \"sensors\": [\n"
        "    { \"name\": \"Daya\", \"entity_id\": \"\", \"unit\": \"W\", \"shape\": \"sunny12\" },\n"
        "    { \"name\": \"Tegangan\", \"entity_id\": \"\", \"unit\": \"V\", \"shape\": \"clover4\" },\n"
        "    { \"name\": \"Arus\", \"entity_id\": \"\", \"unit\": \"A\", \"shape\": \"arch\" },\n"
        "    { \"name\": \"Energi\", \"entity_id\": \"\", \"unit\": \"kWh\", \"shape\": \"circle\" }\n"
        "  ]\n"
        "}\n";
    return strdup(def);
}

bool bochix_cfg_save_raw(const char *json_text, char *err_out, size_t err_sz)
{
    if (!json_text || !*json_text) {
        if (err_out) snprintf(err_out, err_sz, "JSON kosong");
        return false;
    }
    mj_val_t *root = mj_parse(json_text);
    if (!root || root->type != MJ_OBJ) {
        mj_free(root);
        if (err_out) snprintf(err_out, err_sz, "Format JSON tidak valid");
        return false;
    }
    mj_free(root);

    mkdir(BOCHIX_CFG_DIR, 0755);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", BOCHIX_CFG_PATH);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        if (err_out) snprintf(err_out, err_sz, "Gagal membuka file konfigurasi");
        return false;
    }
    size_t len = strlen(json_text);
    bool ok = (fwrite(json_text, 1, len, f) == len);
    fclose(f);
    if (!ok) {
        unlink(tmp);
        if (err_out) snprintf(err_out, err_sz, "Gagal menulis konfigurasi");
        return false;
    }
    if (rename(tmp, BOCHIX_CFG_PATH) != 0) {
        unlink(tmp);
        if (err_out) snprintf(err_out, err_sz, "Gagal menyimpan file");
        return false;
    }
    sync();
    return true;
}

void bochix_prefs_load(bochix_prefs_t *prefs)
{
    prefs->theme = THEME_M3_LIGHT;
    prefs->seed_idx = 0; /* Pastel Green (Sage) */
    prefs->motion = MOTION_BOUNCY;
    prefs->screen_bright = 100;
    prefs->use_dimmer = true;

    char *raw = read_file_all(BOCHIX_PREF_PATH);
    if (!raw) return;
    mj_val_t *root = mj_parse(raw);
    free(raw);
    if (!root) return;

    int th = (int)mj_num(root, "theme", 0);
    if (th >= 0 && th < THEME_COUNT) prefs->theme = (bochix_theme_t)th;
    int sd = (int)mj_num(root, "seed_idx", 0);
    if (sd >= 0 && sd < 5) prefs->seed_idx = sd;
    int mo = (int)mj_num(root, "motion", 0);
    if (mo >= 0 && mo < 3) prefs->motion = (m3_motion_t)mo;
    int br = (int)mj_num(root, "screen_bright", 100);
    if (br >= 10 && br <= 100) prefs->screen_bright = br;
    prefs->use_dimmer = mj_bool(root, "use_dimmer", true);
    mj_free(root);
}

void bochix_prefs_save(const bochix_prefs_t *prefs)
{
    mkdir(BOCHIX_CFG_DIR, 0755);
    FILE *f = fopen(BOCHIX_PREF_PATH, "wb");
    if (!f) return;
    fprintf(f,
        "{\n"
        "  \"theme\": %d,\n"
        "  \"seed_idx\": %d,\n"
        "  \"motion\": %d,\n"
        "  \"screen_bright\": %d,\n"
        "  \"use_dimmer\": %s\n"
        "}\n",
        (int)prefs->theme, prefs->seed_idx, (int)prefs->motion,
        (int)prefs->screen_bright, prefs->use_dimmer ? "true" : "false");
    fclose(f);
}
