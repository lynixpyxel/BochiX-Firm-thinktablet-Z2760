#define _GNU_SOURCE
#include "wifi_mgr.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define WPA_CONF_PATH "/etc/wpa_supplicant.conf"

typedef enum {
    CMD_NONE = 0,
    CMD_REFRESH,
    CMD_SCAN,
    CMD_CONNECT,
    CMD_CONNECT_SAVED,
    CMD_FORGET,
    CMD_DISCONNECT,
    CMD_REPROBE,
} wifi_cmd_t;

static pthread_t g_thr;
static bool g_thr_started = false;
static bool g_stop = false;

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cv  = PTHREAD_COND_INITIALIZER;

static wifi_cmd_t g_pending_cmd = CMD_NONE;
static char g_req_ssid[65];
static char g_req_psk[129];
static bool g_req_secured = true;
static int  g_req_net_id = -1;

static wifi_snapshot_t g_snap;

/* Run argv directly without a shell so SSID/password special characters stay safe. */
static int run_argv(const char *const argv[], char *out, size_t out_sz)
{
    int pfd[2];
    if (pipe(pfd) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }

    close(pfd[1]);
    size_t pos = 0;
    if (out && out_sz > 0) out[0] = '\0';
    for (;;) {
        char buf[512];
        ssize_t n = read(pfd[0], buf, sizeof(buf));
        if (n <= 0) break;
        if (out && out_sz > 1 && pos < out_sz - 1) {
            size_t avail = out_sz - 1 - pos;
            size_t cp = ((size_t)n < avail) ? (size_t)n : avail;
            memcpy(out + pos, buf, cp);
            pos += cp;
            out[pos] = '\0';
        }
    }
    close(pfd[0]);

    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void trim_line(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

static bool find_wlan_iface(char *out, size_t sz)
{
    DIR *d = opendir("/sys/class/net");
    if (!d) return false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "wlan", 4) == 0 || strncmp(de->d_name, "wl", 2) == 0) {
            snprintf(out, sz, "%.23s", de->d_name);
            closedir(d);
            return true;
        }
    }
    closedir(d);
    out[0] = '\0';
    return false;
}

static bool get_ipv4_addr(const char *iface, char *out, size_t sz)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", iface);
    bool ok = false;
    if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)sz)) {
            ok = true;
        }
    }
    close(fd);
    if (!ok) out[0] = '\0';
    return ok;
}

static bool conf_has_update_config(void)
{
    FILE *f = fopen(WPA_CONF_PATH, "r");
    if (!f) return false;
    char ln[128];
    bool ok = false;
    while (fgets(ln, sizeof(ln), f)) {
        if (strncmp(ln, "update_config=1", 15) == 0) { ok = true; break; }
    }
    fclose(f);
    return ok;
}

static void ensure_wpa_supplicant(const char *iface)
{
    if (!iface || !*iface) return;

    struct stat st;
    if (stat(WPA_CONF_PATH, &st) != 0 || !conf_has_update_config()) {
        FILE *f = fopen(WPA_CONF_PATH, "w");
        if (f) {
            fprintf(f, "ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\ncountry=ID\n");
            fclose(f);
            chmod(WPA_CONF_PATH, 0600);
        }
    }

    char ctrl_sock[96];
    snprintf(ctrl_sock, sizeof(ctrl_sock), "/var/run/wpa_supplicant/%s", iface);
    if (stat(ctrl_sock, &st) == 0) return;

    const char *up_argv[] = { "ip", "link", "set", iface, "up", NULL };
    run_argv(up_argv, NULL, 0);

    mkdir("/var/run/wpa_supplicant", 0755);
    const char *wpa_argv[] = {
        "wpa_supplicant", "-B", "-i", iface, "-c", WPA_CONF_PATH, "-D", "nl80211", NULL
    };
    run_argv(wpa_argv, NULL, 0);
    usleep(400000);
}

static void collect_no_adapter_diag(char *out, size_t sz)
{
    /* Check if any SDIO device appeared on INT33BB */
    int sdio_cnt = 0;
    DIR *d = opendir("/sys/bus/sdio/devices");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] != '.') sdio_cnt++;
        }
        closedir(d);
    }

    char dmsg[8192];
    const char *argv[] = { "dmesg", NULL };
    if (run_argv(argv, dmsg, sizeof(dmsg)) == 0) {
        char last_hit[160] = {0};
        char *save = NULL;
        for (char *ln = strtok_r(dmsg, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
            if (strstr(ln, "brcmfmac") || strstr(ln, "brcm/") || strstr(ln, "INT33BB")) {
                char *p = strchr(ln, ']');
                const char *src = p ? (p + 1) : ln;
                while (*src == ' ') src++;
                snprintf(last_hit, sizeof(last_hit), "%s", src);
            }
        }
        if (last_hit[0]) {
            snprintf(out, sz, "SDIO=%d | %s", sdio_cnt, last_hit);
            return;
        }
    }

    snprintf(out, sz, "SDIO devices=%d | Cek dmesg (brcmfmac/INT33BB) di tty2", sdio_cnt);
}

static void unescape_wpa_ssid(const char *in, char *out, size_t sz)
{
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < sz; i++) {
        if (in[i] == '\\' && in[i + 1] == 'x' &&
            isxdigit((unsigned char)in[i + 2]) && isxdigit((unsigned char)in[i + 3])) {
            char hx[3] = { in[i + 2], in[i + 3], '\0' };
            int v = (int)strtol(hx, NULL, 16);
            out[o++] = (v >= 32 && v < 127) ? (char)v : '?';
            i += 3;
        } else if (in[i] == '\\' && in[i + 1]) {
            out[o++] = in[++i];
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
}

static void ssid_to_hex(const char *ssid, char *hex_out, size_t sz)
{
    size_t pos = 0;
    for (size_t i = 0; ssid[i] && pos + 3 < sz; i++) {
        pos += (size_t)snprintf(hex_out + pos, sz - pos, "%02x", (unsigned char)ssid[i]);
    }
    hex_out[pos] = '\0';
}

typedef struct {
    int  id;
    char ssid[65];
} saved_net_t;

static int get_saved_networks(const char *iface, saved_net_t *out_list, int max_n)
{
    char out[4096];
    const char *argv[] = { "wpa_cli", "-i", iface, "list_networks", NULL };
    if (run_argv(argv, out, sizeof(out)) != 0) return 0;

    int cnt = 0;
    char *save = NULL;
    bool hdr = true;
    for (char *ln = strtok_r(out, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
        trim_line(ln);
        if (hdr) { hdr = false; continue; }
        if (!*ln || cnt >= max_n) continue;
        char *t1 = strchr(ln, '\t');
        if (!t1) continue;
        *t1 = '\0';
        char *t2 = strchr(t1 + 1, '\t');
        if (t2) *t2 = '\0';
        char ssid[65];
        unescape_wpa_ssid(t1 + 1, ssid, sizeof(ssid));
        if (!ssid[0]) continue;
        out_list[cnt].id = atoi(ln);
        snprintf(out_list[cnt].ssid, sizeof(out_list[cnt].ssid), "%s", ssid);
        cnt++;
    }
    return cnt;
}

static int find_saved_id(const saved_net_t *list, int cnt, const char *ssid)
{
    for (int i = 0; i < cnt; i++) {
        if (strcmp(list[i].ssid, ssid) == 0) return list[i].id;
    }
    return -1;
}

static int cmp_net_rssi(const void *a, const void *b)
{
    const wifi_net_t *na = (const wifi_net_t *)a;
    const wifi_net_t *nb = (const wifi_net_t *)b;
    return nb->rssi - na->rssi;
}

static void do_refresh_status(void)
{
    char iface[24] = {0};
    if (!find_wlan_iface(iface, sizeof(iface))) {
        char diag[200];
        collect_no_adapter_diag(diag, sizeof(diag));
        pthread_mutex_lock(&g_mtx);
        g_snap.state = WIFI_STATE_NO_ADAPTER;
        g_snap.iface[0] = '\0';
        g_snap.active_ssid[0] = '\0';
        g_snap.ip_addr[0] = '\0';
        g_snap.active_rssi = 0;
        snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Adapter Wi-Fi belum terdeteksi");
        snprintf(g_snap.diag_msg, sizeof(g_snap.diag_msg), "%s", diag);
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }

    ensure_wpa_supplicant(iface);

    char out[2048];
    const char *st_argv[] = { "wpa_cli", "-i", iface, "status", NULL };
    int rc = run_argv(st_argv, out, sizeof(out));

    char wpa_state[40] = "UNKNOWN";
    char ssid[65] = {0};
    char ip[32] = {0};

    if (rc == 0) {
        char *save = NULL;
        for (char *ln = strtok_r(out, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
            trim_line(ln);
            if (strncmp(ln, "wpa_state=", 10) == 0) {
                snprintf(wpa_state, sizeof(wpa_state), "%s", ln + 10);
            } else if (strncmp(ln, "ssid=", 5) == 0) {
                unescape_wpa_ssid(ln + 5, ssid, sizeof(ssid));
            } else if (strncmp(ln, "ip_address=", 11) == 0) {
                snprintf(ip, sizeof(ip), "%s", ln + 11);
            }
        }
    }

    if (!ip[0]) get_ipv4_addr(iface, ip, sizeof(ip));

    int rssi = 0;
    if (strcmp(wpa_state, "COMPLETED") == 0) {
        char sig[512];
        const char *sig_argv[] = { "wpa_cli", "-i", iface, "signal_poll", NULL };
        if (run_argv(sig_argv, sig, sizeof(sig)) == 0) {
            char *p = strstr(sig, "RSSI=");
            if (p) rssi = atoi(p + 5);
        }
    }

    pthread_mutex_lock(&g_mtx);
    snprintf(g_snap.iface, sizeof(g_snap.iface), "%s", iface);
    snprintf(g_snap.active_ssid, sizeof(g_snap.active_ssid), "%s", ssid);
    snprintf(g_snap.ip_addr, sizeof(g_snap.ip_addr), "%s", ip);
    g_snap.active_rssi = rssi;
    g_snap.diag_msg[0] = '\0';

    if (strcmp(wpa_state, "COMPLETED") == 0) {
        g_snap.state = WIFI_STATE_CONNECTED;
        if (ip[0]) {
            snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Terhubung ke %s (%s)", ssid, ip);
        } else {
            snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Terhubung ke %s (menunggu DHCP)", ssid);
        }
        g_snap.error_msg[0] = '\0';
    } else if (strcmp(wpa_state, "SCANNING") == 0) {
        g_snap.state = WIFI_STATE_SCANNING;
        snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Memindai jaringan...");
    } else if (strcmp(wpa_state, "ASSOCIATING") == 0 ||
               strcmp(wpa_state, "AUTHENTICATING") == 0 ||
               strcmp(wpa_state, "4WAY_HANDSHAKE") == 0 ||
               strcmp(wpa_state, "GROUP_HANDSHAKE") == 0) {
        g_snap.state = WIFI_STATE_CONNECTING;
        snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Menghubungkan (%s)...", wpa_state);
    } else {
        g_snap.state = WIFI_STATE_DISCONNECTED;
        snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Siap memindai (%s)", iface);
    }
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);
}

static void do_scan(void)
{
    char iface[24] = {0};
    if (!find_wlan_iface(iface, sizeof(iface))) {
        do_refresh_status();
        return;
    }

    ensure_wpa_supplicant(iface);

    pthread_mutex_lock(&g_mtx);
    g_snap.scanning = true;
    g_snap.state = WIFI_STATE_SCANNING;
    g_snap.error_msg[0] = '\0';
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Memindai jaringan Wi-Fi...");
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    char out[8192];
    const char *sc_argv[] = { "wpa_cli", "-i", iface, "scan", NULL };
    run_argv(sc_argv, out, sizeof(out));

    /* Allow driver/radio ~2.2 seconds to complete active/passive channel scan */
    usleep(2200000);

    const char *res_argv[] = { "wpa_cli", "-i", iface, "scan_results", NULL };
    int rc = run_argv(res_argv, out, sizeof(out));

    wifi_net_t found[WIFI_MAX_NETS];
    int count = 0;

    if (rc == 0) {
        char *save = NULL;
        bool header = true;
        for (char *ln = strtok_r(out, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
            trim_line(ln);
            if (header) { header = false; continue; }
            if (!*ln) continue;

            /* Format: bssid \t frequency \t signal_level \t flags \t ssid */
            char *t1 = strchr(ln, '\t');
            if (!t1) continue;
            *t1 = '\0';
            char *t2 = strchr(t1 + 1, '\t');
            if (!t2) continue;
            *t2 = '\0';
            char *t3 = strchr(t2 + 1, '\t');
            if (!t3) continue;
            *t3 = '\0';
            char *t4 = strchr(t3 + 1, '\t');
            if (!t4) continue;
            *t4 = '\0';

            const char *bssid = ln;
            int freq = atoi(t1 + 1);
            int rssi = atoi(t2 + 1);
            const char *flags = t3 + 1;
            const char *raw_ssid = t4 + 1;

            char ssid[65];
            unescape_wpa_ssid(raw_ssid, ssid, sizeof(ssid));
            if (!ssid[0]) continue; /* Skip hidden blank SSIDs */

            bool secured = (strstr(flags, "WPA") != NULL || strstr(flags, "WEP") != NULL ||
                            strstr(flags, "SAE") != NULL);
            const char *sec_lbl = "Terbuka";
            if (strstr(flags, "SAE")) sec_lbl = "WPA3";
            else if (strstr(flags, "WPA2")) sec_lbl = "WPA2";
            else if (strstr(flags, "WPA")) sec_lbl = "WPA";
            else if (strstr(flags, "WEP")) sec_lbl = "WEP";

            /* Deduplicate by SSID keeping strongest RSSI */
            int dup = -1;
            for (int i = 0; i < count; i++) {
                if (strcmp(found[i].ssid, ssid) == 0) { dup = i; break; }
            }
            if (dup >= 0) {
                if (rssi > found[dup].rssi) {
                    found[dup].rssi = rssi;
                    found[dup].freq = freq;
                    snprintf(found[dup].bssid, sizeof(found[dup].bssid), "%s", bssid);
                }
                continue;
            }
            if (count >= WIFI_MAX_NETS) continue;

            memset(&found[count], 0, sizeof(found[count]));
            snprintf(found[count].ssid, sizeof(found[count].ssid), "%s", ssid);
            snprintf(found[count].bssid, sizeof(found[count].bssid), "%s", bssid);
            found[count].freq = freq;
            found[count].rssi = rssi;
            found[count].secured = secured;
            snprintf(found[count].sec_label, sizeof(found[count].sec_label), "%s", sec_lbl);
            count++;
        }
    }

    if (count > 1) qsort(found, (size_t)count, sizeof(found[0]), cmp_net_rssi);

    saved_net_t saved[32];
    int scnt = get_saved_networks(iface, saved, 32);
    for (int i = 0; i < count; i++) {
        int sid = find_saved_id(saved, scnt, found[i].ssid);
        found[i].saved = (sid >= 0);
        found[i].saved_id = sid;
    }

    pthread_mutex_lock(&g_mtx);
    g_snap.scanning = false;
    g_snap.net_count = count;
    if (count > 0) memcpy(g_snap.nets, found, (size_t)count * sizeof(found[0]));
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    do_refresh_status();
}

static void finish_wait_and_dhcp(const char *iface, const char *ssid)
{
    char out[512];
    bool associated = false;
    for (int i = 0; i < 30 && !g_stop; i++) {
        usleep(500000);
        char st[2048];
        const char *st_argv[] = { "wpa_cli", "-i", iface, "status", NULL };
        if (run_argv(st_argv, st, sizeof(st)) == 0 && strstr(st, "wpa_state=COMPLETED")) {
            associated = true;
            break;
        }
    }

    if (!associated) {
        pthread_mutex_lock(&g_mtx);
        g_snap.connecting = false;
        g_snap.state = WIFI_STATE_ERROR;
        snprintf(g_snap.error_msg, sizeof(g_snap.error_msg),
                 "Gagal terhubung ke %s. Periksa password atau jarak sinyal.", ssid);
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }

    /* Keep all saved networks enabled so auto-reconnect works across boots */
    const char *en_all[]  = { "wpa_cli", "-i", iface, "enable_network", "all", NULL };
    const char *save_argv[] = { "wpa_cli", "-i", iface, "save_config", NULL };
    run_argv(en_all, out, sizeof(out));
    run_argv(save_argv, out, sizeof(out));

    pthread_mutex_lock(&g_mtx);
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Terhubung ke %s, meminta alamat IP (DHCP)...", ssid);
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    const char *dhcp_argv[] = { "udhcpc", "-i", iface, "-n", "-q", "-t", "5", NULL };
    run_argv(dhcp_argv, out, sizeof(out));

    /* Refresh saved flags on current scan list */
    saved_net_t saved[32];
    int scnt = get_saved_networks(iface, saved, 32);
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < g_snap.net_count; i++) {
        int sid = find_saved_id(saved, scnt, g_snap.nets[i].ssid);
        g_snap.nets[i].saved = (sid >= 0);
        g_snap.nets[i].saved_id = sid;
    }
    g_snap.connecting = false;
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    do_refresh_status();
}

static void do_connect_saved(int net_id, const char *ssid)
{
    char iface[24] = {0};
    if (!find_wlan_iface(iface, sizeof(iface))) {
        do_refresh_status();
        return;
    }
    ensure_wpa_supplicant(iface);

    pthread_mutex_lock(&g_mtx);
    g_snap.connecting = true;
    g_snap.state = WIFI_STATE_CONNECTING;
    g_snap.error_msg[0] = '\0';
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Menghubungkan ke %s (tersimpan)...", ssid);
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    char id_s[16], out[256];
    snprintf(id_s, sizeof(id_s), "%d", net_id);
    const char *en_argv[]  = { "wpa_cli", "-i", iface, "enable_network", id_s, NULL };
    const char *sel_argv[] = { "wpa_cli", "-i", iface, "select_network", id_s, NULL };
    run_argv(en_argv, out, sizeof(out));
    run_argv(sel_argv, out, sizeof(out));

    finish_wait_and_dhcp(iface, ssid);
}

static void do_forget(const char *ssid)
{
    char iface[24] = {0};
    if (!find_wlan_iface(iface, sizeof(iface)) || !ssid || !*ssid) {
        do_refresh_status();
        return;
    }
    ensure_wpa_supplicant(iface);

    saved_net_t saved[32];
    int scnt = get_saved_networks(iface, saved, 32);
    char out[256];
    for (int i = 0; i < scnt; i++) {
        if (strcmp(saved[i].ssid, ssid) == 0) {
            char id_s[16];
            snprintf(id_s, sizeof(id_s), "%d", saved[i].id);
            const char *rm[] = { "wpa_cli", "-i", iface, "remove_network", id_s, NULL };
            run_argv(rm, out, sizeof(out));
        }
    }
    const char *sv[] = { "wpa_cli", "-i", iface, "save_config", NULL };
    run_argv(sv, out, sizeof(out));

    scnt = get_saved_networks(iface, saved, 32);
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < g_snap.net_count; i++) {
        int sid = find_saved_id(saved, scnt, g_snap.nets[i].ssid);
        g_snap.nets[i].saved = (sid >= 0);
        g_snap.nets[i].saved_id = sid;
    }
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    do_refresh_status();
}

static void do_connect(const char *ssid, const char *psk, bool secured)
{
    char iface[24] = {0};
    if (!find_wlan_iface(iface, sizeof(iface))) {
        do_refresh_status();
        return;
    }

    ensure_wpa_supplicant(iface);

    pthread_mutex_lock(&g_mtx);
    g_snap.connecting = true;
    g_snap.state = WIFI_STATE_CONNECTING;
    g_snap.error_msg[0] = '\0';
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Menghubungkan ke %s...", ssid);
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    /* Remove ONLY existing profile with the exact same SSID, keep all other saved Wi-Fi networks */
    char out[512];
    saved_net_t saved[32];
    int scnt = get_saved_networks(iface, saved, 32);
    for (int i = 0; i < scnt; i++) {
        if (strcmp(saved[i].ssid, ssid) == 0) {
            char id_s[16];
            snprintf(id_s, sizeof(id_s), "%d", saved[i].id);
            const char *rm_one[] = { "wpa_cli", "-i", iface, "remove_network", id_s, NULL };
            run_argv(rm_one, out, sizeof(out));
        }
    }

    const char *add_argv[] = { "wpa_cli", "-i", iface, "add_network", NULL };
    if (run_argv(add_argv, out, sizeof(out)) != 0) {
        pthread_mutex_lock(&g_mtx);
        g_snap.connecting = false;
        g_snap.state = WIFI_STATE_ERROR;
        snprintf(g_snap.error_msg, sizeof(g_snap.error_msg), "Gagal menambah profil Wi-Fi di wpa_supplicant.");
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return;
    }
    trim_line(out);
    char net_id[16];
    snprintf(net_id, sizeof(net_id), "%d", atoi(out));

    char ssid_hex[140];
    ssid_to_hex(ssid, ssid_hex, sizeof(ssid_hex));
    const char *set_ssid[] = { "wpa_cli", "-i", iface, "set_network", net_id, "ssid", ssid_hex, NULL };
    run_argv(set_ssid, out, sizeof(out));

    if (secured) {
        const char *set_km[]  = { "wpa_cli", "-i", iface, "set_network", net_id, "key_mgmt", "WPA-PSK", NULL };
        const char *set_pmf[] = { "wpa_cli", "-i", iface, "set_network", net_id, "ieee80211w", "0", NULL };
        run_argv(set_km, out, sizeof(out));
        run_argv(set_pmf, out, sizeof(out));

        char quoted_psk[140];
        snprintf(quoted_psk, sizeof(quoted_psk), "\"%s\"", psk);
        const char *set_psk[] = { "wpa_cli", "-i", iface, "set_network", net_id, "psk", quoted_psk, NULL };
        if (run_argv(set_psk, out, sizeof(out)) != 0 || strstr(out, "FAIL")) {
            const char *rm_bad[] = { "wpa_cli", "-i", iface, "remove_network", net_id, NULL };
            run_argv(rm_bad, out, sizeof(out));
            pthread_mutex_lock(&g_mtx);
            g_snap.connecting = false;
            g_snap.state = WIFI_STATE_ERROR;
            snprintf(g_snap.error_msg, sizeof(g_snap.error_msg),
                     "Password tidak valid (WPA butuh 8-63 karakter).");
            g_snap.generation++;
            pthread_mutex_unlock(&g_mtx);
            return;
        }
    } else {
        const char *set_open[] = { "wpa_cli", "-i", iface, "set_network", net_id, "key_mgmt", "NONE", NULL };
        run_argv(set_open, out, sizeof(out));
    }

    const char *en_argv[]  = { "wpa_cli", "-i", iface, "enable_network", net_id, NULL };
    const char *sel_argv[] = { "wpa_cli", "-i", iface, "select_network", net_id, NULL };
    run_argv(en_argv, out, sizeof(out));
    run_argv(sel_argv, out, sizeof(out));

    finish_wait_and_dhcp(iface, ssid);
}

static void do_disconnect(void)
{
    char iface[24] = {0};
    if (find_wlan_iface(iface, sizeof(iface))) {
        const char *dc_argv[] = { "wpa_cli", "-i", iface, "disconnect", NULL };
        run_argv(dc_argv, NULL, 0);
        const char *fl_argv[] = { "ip", "addr", "flush", "dev", iface, NULL };
        run_argv(fl_argv, NULL, 0);
    }
    do_refresh_status();
}

static void do_reprobe(void)
{
    const char *mp_argv[] = { "modprobe", "brcmfmac", "feature_disable=0x82800", "roamoff=1", NULL };
    run_argv(mp_argv, NULL, 0);
    usleep(800000);
    do_refresh_status();
}

static void *wifi_worker(void *arg)
{
    (void)arg;
    do_refresh_status();

    while (!g_stop) {
        pthread_mutex_lock(&g_mtx);
        while (!g_stop && g_pending_cmd == CMD_NONE) {
            pthread_cond_wait(&g_cv, &g_mtx);
        }
        if (g_stop) {
            pthread_mutex_unlock(&g_mtx);
            break;
        }
        wifi_cmd_t cmd = g_pending_cmd;
        g_pending_cmd = CMD_NONE;
        char ssid[65], psk[129];
        bool sec = g_req_secured;
        int net_id = g_req_net_id;
        snprintf(ssid, sizeof(ssid), "%s", g_req_ssid);
        snprintf(psk, sizeof(psk), "%s", g_req_psk);
        pthread_mutex_unlock(&g_mtx);

        if (cmd == CMD_REFRESH) do_refresh_status();
        else if (cmd == CMD_SCAN) do_scan();
        else if (cmd == CMD_CONNECT) do_connect(ssid, psk, sec);
        else if (cmd == CMD_CONNECT_SAVED) do_connect_saved(net_id, ssid);
        else if (cmd == CMD_FORGET) do_forget(ssid);
        else if (cmd == CMD_DISCONNECT) do_disconnect();
        else if (cmd == CMD_REPROBE) do_reprobe();
    }
    return NULL;
}

void wifi_mgr_init(void)
{
    memset(&g_snap, 0, sizeof(g_snap));
    g_snap.state = WIFI_STATE_DISCONNECTED;
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Memeriksa adapter Wi-Fi...");
    g_stop = false;
    if (pthread_create(&g_thr, NULL, wifi_worker, NULL) == 0) {
        g_thr_started = true;
    }
}

void wifi_mgr_shutdown(void)
{
    if (!g_thr_started) return;
    pthread_mutex_lock(&g_mtx);
    g_stop = true;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
    pthread_join(g_thr, NULL);
    g_thr_started = false;
}

static void queue_cmd(wifi_cmd_t cmd)
{
    pthread_mutex_lock(&g_mtx);
    g_pending_cmd = cmd;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
}

void wifi_mgr_request_refresh(void)    { queue_cmd(CMD_REFRESH); }
void wifi_mgr_request_scan(void)       { queue_cmd(CMD_SCAN); }
void wifi_mgr_request_disconnect(void) { queue_cmd(CMD_DISCONNECT); }
void wifi_mgr_request_reprobe(void)    { queue_cmd(CMD_REPROBE); }

void wifi_mgr_request_connect(const char *ssid, const char *psk, bool secured)
{
    pthread_mutex_lock(&g_mtx);
    snprintf(g_req_ssid, sizeof(g_req_ssid), "%s", ssid ? ssid : "");
    snprintf(g_req_psk, sizeof(g_req_psk), "%s", psk ? psk : "");
    g_req_secured = secured;
    g_pending_cmd = CMD_CONNECT;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
}

void wifi_mgr_request_connect_saved(int net_id, const char *ssid)
{
    pthread_mutex_lock(&g_mtx);
    g_req_net_id = net_id;
    snprintf(g_req_ssid, sizeof(g_req_ssid), "%s", ssid ? ssid : "");
    g_pending_cmd = CMD_CONNECT_SAVED;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
}

void wifi_mgr_request_forget(const char *ssid)
{
    pthread_mutex_lock(&g_mtx);
    snprintf(g_req_ssid, sizeof(g_req_ssid), "%s", ssid ? ssid : "");
    g_pending_cmd = CMD_FORGET;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
}

void wifi_mgr_get_snapshot(wifi_snapshot_t *out)
{
    if (!out) return;
    pthread_mutex_lock(&g_mtx);
    *out = g_snap;
    pthread_mutex_unlock(&g_mtx);
}
