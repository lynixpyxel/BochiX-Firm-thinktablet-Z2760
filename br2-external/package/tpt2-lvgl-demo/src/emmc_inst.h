#ifndef EMMC_INST_H
#define EMMC_INST_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    EMMC_ST_IDLE = 0,
    EMMC_ST_RUNNING,
    EMMC_ST_DONE,
    EMMC_ST_ERROR,
} emmc_state_t;

typedef struct {
    bool booted_from_emmc;
    bool emmc_present;
    char root_dev[64];
    char emmc_dev[32];
    char emmc_model[64];
    char emmc_size_str[32];

    emmc_state_t state;
    int          progress;   /* 0..100 */
    int          step_num;   /* 0..6 */
    char         step_text[96];
    char         log_text[3072];
    uint32_t     generation;
} emmc_snapshot_t;

void emmc_inst_init(void);
void emmc_inst_shutdown(void);
void emmc_inst_get_snapshot(emmc_snapshot_t *out);
bool emmc_inst_start(void);
void emmc_inst_reset_error(void);
void emmc_inst_poweroff_now(bool reboot_instead);

#endif /* EMMC_INST_H */
