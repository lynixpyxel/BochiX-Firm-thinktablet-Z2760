#define _GNU_SOURCE
#include "emmc_inst.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thr;
static bool g_thr_active = false;
static emmc_snapshot_t g_snap;

static void read_trimmed(const char *path, char *out, size_t sz)
{
    out[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(out, (int)sz, f)) {
        size_t n = strlen(out);
        while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
            out[--n] = '\0';
        }
    }
    fclose(f);
}

static void detect_storage(emmc_snapshot_t *s)
{
    snprintf(s->root_dev, sizeof(s->root_dev), "USB Live");
    snprintf(s->emmc_dev, sizeof(s->emmc_dev), "/dev/mmcblk0");
    snprintf(s->emmc_model, sizeof(s->emmc_model), "Tidak terdeteksi");
    snprintf(s->emmc_size_str, sizeof(s->emmc_size_str), "-");
    s->booted_from_emmc = false;
    s->emmc_present = false;

    FILE *fm = fopen("/proc/mounts", "r");
    if (fm) {
        char dev[64], mp[64];
        while (fscanf(fm, "%63s %63s %*[^\n]\n", dev, mp) == 2) {
            if (strcmp(mp, "/") == 0 && strcmp(dev, "rootfs") != 0 && strcmp(dev, "/dev/root") != 0) {
                snprintf(s->root_dev, sizeof(s->root_dev), "%s", dev);
            }
        }
        fclose(fm);
    }

    if (strncmp(s->root_dev, "/dev/mmcblk", 11) == 0) {
        s->booted_from_emmc = true;
    }

    if (access("/dev/mmcblk0", F_OK) == 0) {
        s->emmc_present = true;
        char mod[64], szs[64];
        read_trimmed("/sys/block/mmcblk0/device/name", mod, sizeof(mod));
        snprintf(s->emmc_model, sizeof(s->emmc_model), "%s", mod[0] ? mod : "eMMC Internal");

        read_trimmed("/sys/block/mmcblk0/size", szs, sizeof(szs));
        unsigned long long sectors = strtoull(szs, NULL, 10);
        if (sectors > 0) {
            double gib = ((double)sectors * 512.0) / (1024.0 * 1024.0 * 1024.0);
            snprintf(s->emmc_size_str, sizeof(s->emmc_size_str), "%.1f GB", gib);
        }
    }
}

static void append_log_locked(const char *line)
{
    size_t cur = strlen(g_snap.log_text);
    size_t add = strlen(line);
    size_t cap = sizeof(g_snap.log_text) - 2;

    if (cur + add + 1 >= cap) {
        /* Drop oldest lines from top so latest output is always visible */
        size_t drop = (cur + add + 1) - cap + 256;
        if (drop >= cur) {
            g_snap.log_text[0] = '\0';
            cur = 0;
        } else {
            char *nl = strchr(g_snap.log_text + drop, '\n');
            if (nl) {
                size_t rem = strlen(nl + 1);
                memmove(g_snap.log_text, nl + 1, rem + 1);
                cur = rem;
            } else {
                g_snap.log_text[0] = '\0';
                cur = 0;
            }
        }
    }
    if (cur + add + 1 < cap) {
        memcpy(g_snap.log_text + cur, line, add);
        g_snap.log_text[cur + add] = '\0';
    }
}

static void *install_worker(void *arg)
{
    (void)arg;
    FILE *fp = popen("/usr/sbin/bochix-install-emmc --yes 2>&1", "r");
    if (!fp) {
        pthread_mutex_lock(&g_mtx);
        g_snap.state = EMMC_ST_ERROR;
        snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Gagal menjalankan /usr/sbin/bochix-install-emmc");
        append_log_locked("ERROR: popen() gagal menjalankan installer.\n");
        g_snap.generation++;
        g_thr_active = false;
        pthread_mutex_unlock(&g_mtx);
        return NULL;
    }

    char line[256];
    while (fgets(line, sizeof(line), fp) != NULL) {
        pthread_mutex_lock(&g_mtx);
        append_log_locked(line);

        if (strstr(line, "[1/6]")) {
            g_snap.step_num = 1;
            g_snap.progress = 10;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 1/6: Melepas partisi lama di eMMC...");
        } else if (strstr(line, "[2/6]")) {
            g_snap.step_num = 2;
            g_snap.progress = 24;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 2/6: Membuat tabel partisi GPT baru...");
        } else if (strstr(line, "[3/6]")) {
            g_snap.step_num = 3;
            g_snap.progress = 40;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 3/6: Memformat FAT32 ESP & ext4 rootfs...");
        } else if (strstr(line, "[4/6]")) {
            g_snap.step_num = 4;
            g_snap.progress = 56;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 4/6: Memasang kernel & GRUB2 32-bit UEFI...");
        } else if (strstr(line, "[5/6]")) {
            g_snap.step_num = 5;
            g_snap.progress = 68;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 5/6: Menyalin sistem BochiX & pengaturan ke eMMC...");
        } else if (strstr(line, "[6/6]")) {
            g_snap.step_num = 6;
            g_snap.progress = 92;
            snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Langkah 6/6: Sinkronisasi disk & verifikasi ext4...");
        }

        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
    }

    int status = pclose(fp);
    bool ok = (status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0);

    pthread_mutex_lock(&g_mtx);
    if (ok) {
        g_snap.state = EMMC_ST_DONE;
        g_snap.progress = 100;
        snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Instalasi selesai! Matikan tablet, cabut USB, lalu nyalakan.");
    } else {
        g_snap.state = EMMC_ST_ERROR;
        snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Instalasi gagal. Periksa log di sebelah kanan.");
    }
    g_snap.generation++;
    g_thr_active = false;
    pthread_mutex_unlock(&g_mtx);
    return NULL;
}

void emmc_inst_init(void)
{
    pthread_mutex_lock(&g_mtx);
    memset(&g_snap, 0, sizeof(g_snap));
    detect_storage(&g_snap);
    g_snap.state = EMMC_ST_IDLE;
    g_snap.progress = 0;
    snprintf(g_snap.step_text, sizeof(g_snap.step_text),
             g_snap.emmc_present
                 ? "Siap menginstal BochiX ke eMMC internal."
                 : "eMMC internal (/dev/mmcblk0) tidak terdeteksi.");
    snprintf(g_snap.log_text, sizeof(g_snap.log_text),
             "Menunggu perintah instalasi.\n"
             "Log proses partisi, format, bootloader, dan penyalinan sistem akan tampil di sini.\n");
    g_snap.generation = 1;
    pthread_mutex_unlock(&g_mtx);
}

void emmc_inst_shutdown(void)
{
    /* If installer thread is still running, detach cleanly on exit */
    pthread_mutex_lock(&g_mtx);
    bool act = g_thr_active;
    pthread_mutex_unlock(&g_mtx);
    if (act) pthread_detach(g_thr);
}

void emmc_inst_get_snapshot(emmc_snapshot_t *out)
{
    if (!out) return;
    pthread_mutex_lock(&g_mtx);
    *out = g_snap;
    pthread_mutex_unlock(&g_mtx);
}

bool emmc_inst_start(void)
{
    pthread_mutex_lock(&g_mtx);
    if (g_snap.booted_from_emmc || !g_snap.emmc_present || g_snap.state == EMMC_ST_RUNNING) {
        pthread_mutex_unlock(&g_mtx);
        return false;
    }
    g_snap.state = EMMC_ST_RUNNING;
    g_snap.progress = 4;
    g_snap.step_num = 0;
    snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Memulai installer BochiX eMMC...");
    g_snap.log_text[0] = '\0';
    g_snap.generation++;
    g_thr_active = true;

    if (pthread_create(&g_thr, NULL, install_worker, NULL) != 0) {
        g_thr_active = false;
        g_snap.state = EMMC_ST_ERROR;
        snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Gagal membuat thread installer.");
        g_snap.generation++;
        pthread_mutex_unlock(&g_mtx);
        return false;
    }
    pthread_detach(g_thr);
    pthread_mutex_unlock(&g_mtx);
    return true;
}

void emmc_inst_reset_error(void)
{
    pthread_mutex_lock(&g_mtx);
    if (g_snap.state == EMMC_ST_ERROR) {
        g_snap.state = EMMC_ST_IDLE;
        g_snap.progress = 0;
        g_snap.step_num = 0;
        snprintf(g_snap.step_text, sizeof(g_snap.step_text), "Siap mencoba instalasi ulang.");
        g_snap.generation++;
    }
    pthread_mutex_unlock(&g_mtx);
}

void emmc_inst_poweroff_now(bool reboot_instead)
{
    sync();
    pid_t pid = fork();
    if (pid == 0) {
        if (reboot_instead) execl("/sbin/reboot", "reboot", (char *)NULL);
        else execl("/sbin/poweroff", "poweroff", (char *)NULL);
        _exit(127);
    }
}
