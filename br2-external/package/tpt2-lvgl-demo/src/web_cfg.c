#define _GNU_SOURCE
#include "web_cfg.h"
#include "bochix_cfg.h"
#include "bochix_net.h"
#include "ha_client.h"
#include "mini_json.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static pthread_t g_thr;
static bool g_started = false;
static volatile bool g_stop = false;
static int g_listen_fd = -1;
static int g_port = 8080;

/* Clean, responsive, mobile-friendly BochiX Web Configurator (served from tablet port 8080) */
static const char WEB_UI_HTML[] =
"<!doctype html><html lang='id'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>BochiX Configurator</title>"
"<style>"
"*{box-sizing:border-box;font-family:system-ui,-apple-system,sans-serif}"
"body{margin:0;background:#F4FAF2;color:#181D17;padding:18px;max-width:960px;margin:auto}"
"h1{margin:0 0 4px;font-size:24px;color:#181D17}h2{margin:0 0 12px;font-size:17px}"
".sub{color:#424E41;font-size:13px;margin:0 0 18px}"
".card{background:#fff;border:1px solid #C9D9C5;border-radius:18px;padding:18px;margin-bottom:16px}"
".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:12px}"
"label{display:block;font-size:12px;font-weight:600;color:#424E41;margin-bottom:4px}"
"input,select,textarea{width:100%;padding:10px 12px;border:1px solid #C9D9C5;border-radius:12px;font-size:14px;background:#F9FCF8;color:#181D17}"
"textarea{font-family:ui-monospace,monospace;min-height:220px}"
".row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-top:10px}"
"button{border:1px solid #C9D9C5;background:#E3EFE0;color:#181D17;padding:10px 16px;border-radius:14px;font-size:14px;font-weight:600;cursor:pointer;min-height:44px}"
"button.pri{background:#2D6A45;color:#fff;border-color:#2D6A45}"
"button.del{background:#FCE8E6;color:#9E1C16;border-color:#F2B8B5;padding:8px 12px}"
".item{display:grid;grid-template-columns:1.2fr 1fr 1.6fr 0.8fr auto;gap:8px;align-items:center;margin-bottom:8px;padding:8px;background:#F4FAF2;border-radius:12px}"
"@media(max-width:680px){.item{grid-template-columns:1fr}}"
"#msg{padding:12px 16px;border-radius:14px;margin-bottom:14px;display:none;font-weight:600}"
".ok{background:#D4F3DC;color:#175C32}.err{background:#FCE8E6;color:#9E1C16}"
"</style></head><body>"
"<h1>BochiX Smart Home Configurator</h1>"
"<p class='sub'>Atur koneksi Home Assistant, Lampu Bardi, Volume PC (HASS.Agent), Sensor PZEM, dan daftar perangkat tanpa compile ulang firmware.</p>"
"<div id='msg'></div>"
"<datalist id='ha_list'></datalist>"
"<div class='card'><h2>1. Koneksi Home Assistant</h2><div class='grid'>"
"<div><label>URL Home Assistant</label><input id='ha_url' placeholder='http://192.168.18.10:8123'></div>"
"<div><label>Long-Lived Access Token</label><input id='ha_token' type='password' placeholder='eyJhbGciOi...'></div>"
"<div><label>Interval Polling (detik)</label><input id='poll_sec' type='number' min='1' max='60' value='3'></div>"
"<div><label>Auto-OLED Siaga (menit, 0=mati)</label><input id='idle_min' type='number' min='0' max='120' value='10'></div>"
"</div><div class='row'>"
"<button onclick='fetchHA()'>Tes & Ambil Daftar Entity HA</button>"
"<span id='ha_cnt' class='sub' style='margin:0'></span>"
"</div></div>"
"<div class='card'><h2>2. Slider Utama & Sensor PZEM-004T</h2><div class='grid'>"
"<div><label>Entity Lampu Bardi (light.*)</label><input id='light_ent' list='ha_list' placeholder='light.lampu_bardi'></div>"
"<div><label>Entity Volume PC (media_player.* / number.*)</label><input id='vol_ent' list='ha_list' placeholder='media_player.pc_windows'></div>"
"<div><label>PZEM Daya / Watt (sensor.*)</label><input id='pzem_w' list='ha_list' placeholder='sensor.pzem_power'></div>"
"<div><label>PZEM Tegangan / Volt</label><input id='pzem_v' list='ha_list' placeholder='sensor.pzem_voltage'></div>"
"<div><label>PZEM Arus / Ampere</label><input id='pzem_a' list='ha_list' placeholder='sensor.pzem_current'></div>"
"<div><label>PZEM Energi / kWh</label><input id='pzem_e' list='ha_list' placeholder='sensor.pzem_energy'></div>"
"</div></div>"
"<div class='card'><h2>3. Daftar Perangkat (Maks 16)</h2><div id='devs'></div>"
"<button onclick='addDev()'>+ Tambah Perangkat</button></div>"
"<div class='card'><h2>4. Adegan Cepat (Maks 4) & Otomasi (Maks 8)</h2>"
"<div id='scenes'></div><button onclick='addScene()'>+ Tambah Adegan</button>"
"<hr style='border:0;border-top:1px solid #E3EFE0;margin:14px 0'>"
"<div id='autos'></div><button onclick='addAuto()'>+ Tambah Otomasi</button></div>"
"<div class='card'><h2>5. Lokasi Cuaca & 4 Sensor Beranda</h2><div class='grid'>"
"<div><label>Nama Lokasi</label><input id='w_name' value='Haurpanggung, Garut'></div>"
"<div><label>Latitude</label><input id='w_lat' type='number' step='0.0001' value='-7.2167'></div>"
"<div><label>Longitude</label><input id='w_lon' type='number' step='0.0001' value='107.9000'></div>"
"</div><div id='sensors' style='margin-top:12px'></div></div>"
"<div class='row' style='margin-bottom:24px'>"
"<button class='pri' onclick='saveAll()'>Simpan & Terapkan ke Tablet</button>"
"<button onclick='loadCfg()'>Muat Ulang</button>"
"</div>"
"<div class='card'><h2>Mode JSON Lanjutan (/etc/bochix/config.json)</h2>"
"<textarea id='raw'></textarea><div class='row'><button onclick='saveRaw()'>Simpan JSON Mentah</button></div></div>"
"<script>"
"let C={};const SHAPES=['circle','square','slanted','arch','oval','pill','triangle','diamond','clover4','cookie9','soft_burst','sunny12'];"
"function toast(t,ok){const m=document.getElementById('msg');m.textContent=t;m.className=ok?'ok':'err';m.style.display='block';window.scrollTo({top:0,behavior:'smooth'});}"
"async function loadCfg(){const r=await fetch('/api/config');C=await r.json();render();}"
"function render(){"
"document.getElementById('ha_url').value=C.ha_url||'';"
"document.getElementById('ha_token').value=C.ha_token||'';"
"document.getElementById('poll_sec').value=C.poll_interval_sec||3;"
"document.getElementById('idle_min').value=C.idle_oled_min??10;"
"document.getElementById('light_ent').value=(C.light_slider||{}).entity_id||'';"
"document.getElementById('vol_ent').value=(C.volume_slider||{}).entity_id||'';"
"const p=C.power_sensor||{};"
"document.getElementById('pzem_w').value=p.power_entity||'';"
"document.getElementById('pzem_v').value=p.voltage_entity||'';"
"document.getElementById('pzem_a').value=p.current_entity||'';"
"document.getElementById('pzem_e').value=p.energy_entity||'';"
"const w=C.weather||{};"
"document.getElementById('w_name').value=w.name||'Haurpanggung, Garut';"
"document.getElementById('w_lat').value=(w.lat!==undefined?w.lat:-7.2167);"
"document.getElementById('w_lon').value=w.lon??107.9;"
"const dd=document.getElementById('devs');dd.innerHTML='';"
"(C.devices||[]).forEach((d,i)=>{const el=document.createElement('div');el.className='item';"
"el.innerHTML=`<input placeholder='Nama' value='${d.name||''}' onchange='C.devices[${i}].name=this.value'>"
"<input placeholder='Ruangan' value='${d.room||''}' onchange='C.devices[${i}].room=this.value'>"
"<input list='ha_list' placeholder='light.xxx / switch.xxx' value='${d.entity_id||''}' onchange='C.devices[${i}].entity_id=this.value'>"
"<select onchange='C.devices[${i}].type=this.value'>${['light','switch','fan','lock'].map(t=>`<option ${d.type===t?'selected':''}>${t}</option>`).join('')}</select>"
"<button class='del' onclick='C.devices.splice(${i},1);render()'>Hapus</button>`;dd.appendChild(el);});"
"const sd=document.getElementById('scenes');sd.innerHTML='';"
"(C.scenes||[]).forEach((s,i)=>{const el=document.createElement('div');el.className='item';"
"el.innerHTML=`<input placeholder='Nama Adegan' value='${s.name||''}' onchange='C.scenes[${i}].name=this.value'>"
"<input list='ha_list' placeholder='scene.xxx / script.xxx' value='${s.entity_id||''}' onchange='C.scenes[${i}].entity_id=this.value'>"
"<span></span><span></span><button class='del' onclick='C.scenes.splice(${i},1);render()'>Hapus</button>`;sd.appendChild(el);});"
"const ad=document.getElementById('autos');ad.innerHTML='';"
"(C.automations||[]).forEach((a,i)=>{const el=document.createElement('div');el.className='item';"
"el.innerHTML=`<input placeholder='Nama Otomasi' value='${a.name||''}' onchange='C.automations[${i}].name=this.value'>"
"<input placeholder='Deskripsi singkat' value='${a.desc||''}' onchange='C.automations[${i}].desc=this.value'>"
"<input list='ha_list' placeholder='automation.xxx' value='${a.entity_id||''}' onchange='C.automations[${i}].entity_id=this.value'>"
"<span></span><button class='del' onclick='C.automations.splice(${i},1);render()'>Hapus</button>`;ad.appendChild(el);});"
"const sn=document.getElementById('sensors');sn.innerHTML='';"
"(C.sensors||[]).forEach((s,i)=>{const el=document.createElement('div');el.className='item';"
"el.innerHTML=`<input placeholder='Label' value='${s.name||''}' onchange='C.sensors[${i}].name=this.value'>"
"<input list='ha_list' placeholder='sensor.xxx' value='${s.entity_id||''}' onchange='C.sensors[${i}].entity_id=this.value'>"
"<input placeholder='Satuan (W/V/C)' value='${s.unit||''}' onchange='C.sensors[${i}].unit=this.value'>"
"<select onchange='C.sensors[${i}].shape=this.value'>${SHAPES.map(k=>`<option ${s.shape===k?'selected':''}>${k}</option>`).join('')}</select><span></span>`;sn.appendChild(el);});"
"document.getElementById('raw').value=JSON.stringify(C,null,2);}"
"function addDev(){C.devices=C.devices||[];if(C.devices.length>=16)return;C.devices.push({name:'Perangkat Baru',room:'Kamar',entity_id:'',type:'switch',shape_off:'circle',shape_on:'soft_burst'});render();}"
"function addScene(){C.scenes=C.scenes||[];if(C.scenes.length>=4)return;C.scenes.push({name:'Adegan',entity_id:''});render();}"
"function addAuto(){C.automations=C.automations||[];if(C.automations.length>=8)return;C.automations.push({name:'Otomasi',desc:'',entity_id:'',shape:'sunny12'});render();}"
"function collect(){"
"C.ha_url=document.getElementById('ha_url').value.trim();"
"C.ha_token=document.getElementById('ha_token').value.trim();"
"C.poll_interval_sec=parseInt(document.getElementById('poll_sec').value)||3;"
"C.idle_oled_min=parseInt(document.getElementById('idle_min').value)||0;"
"C.light_slider={name:(C.light_slider||{}).name||'Lampu Bardi',entity_id:document.getElementById('light_ent').value.trim()};"
"C.volume_slider={name:(C.volume_slider||{}).name||'Volume PC',entity_id:document.getElementById('vol_ent').value.trim()};"
"C.power_sensor={power_entity:document.getElementById('pzem_w').value.trim(),voltage_entity:document.getElementById('pzem_v').value.trim(),current_entity:document.getElementById('pzem_a').value.trim(),energy_entity:document.getElementById('pzem_e').value.trim()};"
"C.weather={name:document.getElementById('w_name').value.trim()||'Haurpanggung, Garut',lat:parseFloat(document.getElementById('w_lat').value)||-7.2167,lon:parseFloat(document.getElementById('w_lon').value)||107.9};"
"return JSON.stringify(C,null,2);}"
"async function saveAll(){const txt=collect();document.getElementById('raw').value=txt;await postCfg(txt);}"
"async function saveRaw(){await postCfg(document.getElementById('raw').value);}"
"async function postCfg(txt){const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:txt});const j=await r.json();if(j.ok){toast('Tersimpan dan langsung diterapkan ke tablet BochiX!',true);loadCfg();}else toast('Gagal: '+(j.error||'error'),false);}"
"async function fetchHA(){const u=document.getElementById('ha_url').value.trim(),t=document.getElementById('ha_token').value.trim();"
"const r=await fetch('/api/ha-entities',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ha_url:u,ha_token:t})});"
"const j=await r.json();if(!j.ok){toast('Gagal konek HA: '+j.error,false);return;}"
"const dl=document.getElementById('ha_list');dl.innerHTML='';"
"(j.entities||[]).forEach(e=>{const o=document.createElement('option');o.value=e;dl.appendChild(o);});"
"document.getElementById('ha_cnt').textContent='Terhubung! '+j.entities.length+' entity tersedia di autocomplete.';toast('Berhasil mengambil '+j.entities.length+' entity dari Home Assistant.',true);}"
"loadCfg();</script></body></html>";

static void send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

static void send_http(int fd, int status, const char *ctype, const char *body, size_t blen)
{
    const char *st_txt = (status == 200) ? "OK" : (status == 400 ? "Bad Request" : "Not Found");
    char hdr[256];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        status, st_txt, ctype, blen);
    send_all(fd, hdr, (size_t)hlen);
    if (body && blen > 0) send_all(fd, body, blen);
}

static void handle_ha_entities(int fd, const char *body)
{
    mj_val_t *req = mj_parse(body);
    if (!req || req->type != MJ_OBJ) {
        mj_free(req);
        const char *e = "{\"ok\":false,\"error\":\"Invalid JSON\"}";
        send_http(fd, 400, "application/json", e, strlen(e));
        return;
    }
    char ha_url[160], ha_tok[280];
    snprintf(ha_url, sizeof(ha_url), "%s", mj_str(req, "ha_url", ""));
    snprintf(ha_tok, sizeof(ha_tok), "%s", mj_str(req, "ha_token", ""));
    mj_free(req);

    size_t ul = strlen(ha_url);
    while (ul > 0 && ha_url[ul - 1] == '/') ha_url[--ul] = '\0';
    if (!ha_url[0] || !ha_tok[0]) {
        const char *e = "{\"ok\":false,\"error\":\"URL dan Token wajib diisi\"}";
        send_http(fd, 200, "application/json", e, strlen(e));
        return;
    }

    char url[256];
    snprintf(url, sizeof(url), "%s/api/states", ha_url);
    char *resp = NULL;
    int st = bochix_http_req("GET", url, ha_tok, NULL, &resp, NULL, 5);
    if (st != 200 || !resp) {
        free(resp);
        char e[128];
        snprintf(e, sizeof(e), "{\"ok\":false,\"error\":\"HTTP %d\"}", st);
        send_http(fd, 200, "application/json", e, strlen(e));
        return;
    }

    mj_val_t *arr = mj_parse(resp);
    free(resp);
    if (!arr || arr->type != MJ_ARR) {
        mj_free(arr);
        const char *e = "{\"ok\":false,\"error\":\"Respon HA tidak valid\"}";
        send_http(fd, 200, "application/json", e, strlen(e));
        return;
    }

    size_t cap = 32768, pos = 0;
    char *out = malloc(cap);
    if (!out) { mj_free(arr); return; }
    pos += (size_t)snprintf(out + pos, cap - pos, "{\"ok\":true,\"entities\":[");
    bool first = true;
    for (const mj_val_t *it = arr->child; it; it = it->next) {
        const char *eid = mj_str(it, "entity_id", "");
        if (!*eid) continue;
        char esc[128];
        mj_escape_str(eid, esc, sizeof(esc));
        if (pos + strlen(esc) + 16 >= cap) break;
        pos += (size_t)snprintf(out + pos, cap - pos, "%s\"%s\"", first ? "" : ",", esc);
        first = false;
    }
    pos += (size_t)snprintf(out + pos, cap - pos, "]}");
    mj_free(arr);
    send_http(fd, 200, "application/json", out, pos);
    free(out);
}

static void handle_client(int cfd)
{
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    size_t cap = 65536, len = 0;
    char *req = malloc(cap);
    if (!req) return;

    char *hdr_end = NULL;
    size_t content_len = 0;
    while (len + 1 < cap) {
        ssize_t n = recv(cfd, req + len, cap - 1 - len, 0);
        if (n <= 0) break;
        len += (size_t)n;
        req[len] = '\0';
        if (!hdr_end) {
            hdr_end = strstr(req, "\r\n\r\n");
            if (hdr_end) {
                const char *cl = strcasestr(req, "Content-Length:");
                if (cl && cl < hdr_end) content_len = (size_t)strtoul(cl + 15, NULL, 10);
            }
        }
        if (hdr_end) {
            size_t body_got = len - (size_t)((hdr_end + 4) - req);
            if (body_got >= content_len) break;
        }
    }

    if (!hdr_end) { free(req); return; }

    char method[12] = {0}, path[128] = {0};
    sscanf(req, "%11s %127s", method, path);
    const char *body = hdr_end + 4;

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)) {
        send_http(cfd, 200, "text/html; charset=utf-8", WEB_UI_HTML, sizeof(WEB_UI_HTML) - 1);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/config") == 0) {
        char *raw = bochix_cfg_read_raw();
        if (raw) {
            send_http(cfd, 200, "application/json", raw, strlen(raw));
            free(raw);
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/config") == 0) {
        char err[96] = {0};
        if (bochix_cfg_save_raw(body, err, sizeof(err))) {
            ha_client_reload_config();
            const char *ok = "{\"ok\":true}";
            send_http(cfd, 200, "application/json", ok, strlen(ok));
        } else {
            char msg[160];
            snprintf(msg, sizeof(msg), "{\"ok\":false,\"error\":\"%s\"}", err);
            send_http(cfd, 400, "application/json", msg, strlen(msg));
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/ha-entities") == 0) {
        handle_ha_entities(cfd, body);
    } else {
        const char *nf = "Not Found";
        send_http(cfd, 404, "text/plain", nf, strlen(nf));
    }
    free(req);
}

static void *web_worker(void *arg)
{
    (void)arg;
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) return NULL;
    int opt = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)g_port);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(sfd, 8) != 0) {
        close(sfd);
        return NULL;
    }
    g_listen_fd = sfd;

    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(sfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    while (!g_stop) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) continue;
        handle_client(cfd);
        close(cfd);
    }

    close(sfd);
    g_listen_fd = -1;
    return NULL;
}

void web_cfg_start(int port)
{
    g_port = port > 0 ? port : 8080;
    g_stop = false;
    if (pthread_create(&g_thr, NULL, web_worker, NULL) == 0) {
        g_started = true;
    }
}

void web_cfg_stop(void)
{
    if (!g_started) return;
    g_stop = true;
    if (g_listen_fd >= 0) shutdown(g_listen_fd, SHUT_RDWR);
    pthread_join(g_thr, NULL);
    g_started = false;
}
