#define _GNU_SOURCE
#include "ntp_sync.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define NTP_TIMESTAMP_DELTA 2208988800ULL

static const char *const NTP_SERVERS[] = {
    "time.cloudflare.com",
    "time.google.com",
    "id.pool.ntp.org",
    "pool.ntp.org",
};

static pthread_t g_thr;
static bool g_thr_started = false;
static bool g_stop = false;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cv  = PTHREAD_COND_INITIALIZER;
static bool g_req_sync = false;
static ntp_snapshot_t g_snap;

static bool query_sntp_host(const char *host)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, "123", &hints, &res) != 0 || !res) {
        return false;
    }

    bool ok = false;
    for (struct addrinfo *ai = res; ai && !ok; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;

        struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        uint8_t pkt[48];
        memset(pkt, 0, sizeof(pkt));
        pkt[0] = 0x23; /* LI=0, VN=4, Mode=3 (Client) */

        if (sendto(fd, pkt, sizeof(pkt), 0, ai->ai_addr, ai->ai_addrlen) == (ssize_t)sizeof(pkt)) {
            uint8_t rsp[48];
            ssize_t n = recv(fd, rsp, sizeof(rsp), 0);
            if (n >= 48) {
                uint32_t sec_be = 0, frac_be = 0;
                memcpy(&sec_be, rsp + 40, 4);
                memcpy(&frac_be, rsp + 44, 4);
                uint64_t ntp_sec = (uint64_t)ntohl(sec_be);
                uint64_t ntp_frac = (uint64_t)ntohl(frac_be);

                if (ntp_sec > NTP_TIMESTAMP_DELTA + 1700000000ULL) {
                    struct timespec ts;
                    ts.tv_sec = (time_t)(ntp_sec - NTP_TIMESTAMP_DELTA);
                    ts.tv_nsec = (long)((ntp_frac * 1000000000ULL) >> 32);
                    if (clock_settime(CLOCK_REALTIME, &ts) == 0) {
                        ok = true;
                    }
                }
            }
        }
        close(fd);
    }

    freeaddrinfo(res);
    return ok;
}

static void do_sync_once(void)
{
    pthread_mutex_lock(&g_mtx);
    g_snap.state = NTP_STATE_SYNCING;
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Menyinkronkan jam (NTP)...");
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);

    for (size_t i = 0; i < sizeof(NTP_SERVERS) / sizeof(NTP_SERVERS[0]) && !g_stop; i++) {
        if (query_sntp_host(NTP_SERVERS[i])) {
            pthread_mutex_lock(&g_mtx);
            g_snap.state = NTP_STATE_SYNCED;
            g_snap.synced_once = true;
            snprintf(g_snap.server, sizeof(g_snap.server), "%s", NTP_SERVERS[i]);
            snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Tersinkron (%s)", NTP_SERVERS[i]);
            g_snap.generation++;
            pthread_mutex_unlock(&g_mtx);
            return;
        }
    }

    pthread_mutex_lock(&g_mtx);
    g_snap.state = NTP_STATE_ERROR;
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Gagal sync NTP (cek koneksi internet)");
    g_snap.generation++;
    pthread_mutex_unlock(&g_mtx);
}

static void *ntp_worker(void *arg)
{
    (void)arg;
    /* Try initial sync shortly after launch (network may already be up via eth0/wlan0) */
    sleep(2);
    if (!g_stop) do_sync_once();

    while (!g_stop) {
        pthread_mutex_lock(&g_mtx);
        if (!g_req_sync) {
            /* Periodic retry/resync: 30s if not yet synced, 1800s once synced */
            struct timespec wt;
            clock_gettime(CLOCK_REALTIME, &wt);
            wt.tv_sec += g_snap.synced_once ? 1800 : 30;
            pthread_cond_timedwait(&g_cv, &g_mtx, &wt);
        }
        bool run = !g_stop;
        g_req_sync = false;
        pthread_mutex_unlock(&g_mtx);

        if (run) do_sync_once();
    }
    return NULL;
}

void ntp_sync_init(void)
{
    setenv("TZ", "WIB-7", 1);
    tzset();

    memset(&g_snap, 0, sizeof(g_snap));
    g_snap.state = NTP_STATE_IDLE;
    snprintf(g_snap.status_msg, sizeof(g_snap.status_msg), "Menunggu sinkronisasi NTP...");
    g_stop = false;
    if (pthread_create(&g_thr, NULL, ntp_worker, NULL) == 0) {
        g_thr_started = true;
    }
}

void ntp_sync_shutdown(void)
{
    if (!g_thr_started) return;
    pthread_mutex_lock(&g_mtx);
    g_stop = true;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
    pthread_join(g_thr, NULL);
    g_thr_started = false;
}

void ntp_sync_request_now(void)
{
    pthread_mutex_lock(&g_mtx);
    g_req_sync = true;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mtx);
}

void ntp_sync_get_snapshot(ntp_snapshot_t *out)
{
    if (!out) return;
    pthread_mutex_lock(&g_mtx);
    *out = g_snap;
    pthread_mutex_unlock(&g_mtx);
}
