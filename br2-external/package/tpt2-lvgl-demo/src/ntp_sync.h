#ifndef NTP_SYNC_H
#define NTP_SYNC_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    NTP_STATE_IDLE = 0,
    NTP_STATE_SYNCING,
    NTP_STATE_SYNCED,
    NTP_STATE_ERROR,
} ntp_state_t;

typedef struct {
    ntp_state_t state;
    bool synced_once;
    char server[64];
    char status_msg[96];
    uint32_t generation;
} ntp_snapshot_t;

void ntp_sync_init(void);
void ntp_sync_shutdown(void);
void ntp_sync_request_now(void);
void ntp_sync_get_snapshot(ntp_snapshot_t *out);

#endif /* NTP_SYNC_H */
