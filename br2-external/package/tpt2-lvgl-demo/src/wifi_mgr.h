#ifndef WIFI_MGR_H
#define WIFI_MGR_H

#include <stdbool.h>
#include <stdint.h>

#define WIFI_MAX_NETS 16

typedef enum {
    WIFI_STATE_NO_ADAPTER = 0,
    WIFI_STATE_DISCONNECTED,
    WIFI_STATE_SCANNING,
    WIFI_STATE_CONNECTING,
    WIFI_STATE_CONNECTED,
    WIFI_STATE_ERROR,
} wifi_state_t;

typedef struct {
    char ssid[65];
    char bssid[20];
    int  rssi;       /* dBm, e.g. -54 */
    int  freq;       /* MHz, e.g. 2437 */
    bool secured;    /* WPA / WPA2 / WPA3 / WEP */
    bool saved;      /* Already stored in wpa_supplicant.conf */
    int  saved_id;   /* wpa_supplicant network id if saved, else -1 */
    char sec_label[20];
} wifi_net_t;

typedef struct {
    wifi_state_t state;
    char iface[24];
    char active_ssid[65];
    char ip_addr[32];
    int  active_rssi;
    char status_msg[128];
    char error_msg[160];
    char diag_msg[200];
    bool scanning;
    bool connecting;
    int  net_count;
    wifi_net_t nets[WIFI_MAX_NETS];
    uint32_t generation;
} wifi_snapshot_t;

void wifi_mgr_init(void);
void wifi_mgr_shutdown(void);

void wifi_mgr_request_refresh(void);
void wifi_mgr_request_scan(void);
void wifi_mgr_request_connect(const char *ssid, const char *psk, bool secured);
void wifi_mgr_request_connect_saved(int net_id, const char *ssid);
void wifi_mgr_request_forget(const char *ssid);
void wifi_mgr_request_disconnect(void);
void wifi_mgr_request_reprobe(void);

void wifi_mgr_get_snapshot(wifi_snapshot_t *out);

#endif /* WIFI_MGR_H */
