#ifndef MINI_JSON_H
#define MINI_JSON_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    MJ_NULL = 0,
    MJ_BOOL,
    MJ_NUM,
    MJ_STR,
    MJ_ARR,
    MJ_OBJ,
} mj_type_t;

typedef struct mj_val mj_val_t;

struct mj_val {
    mj_type_t type;
    char     *key;
    bool      bval;
    double    nval;
    char     *sval;
    mj_val_t *child;
    mj_val_t *next;
};

mj_val_t *mj_parse(const char *src);
void      mj_free(mj_val_t *v);

const mj_val_t *mj_get(const mj_val_t *obj, const char *key);
const char     *mj_str(const mj_val_t *obj, const char *key, const char *def);
double          mj_num(const mj_val_t *obj, const char *key, double def);
bool            mj_bool(const mj_val_t *obj, const char *key, bool def);
size_t          mj_arr_len(const mj_val_t *arr);
const mj_val_t *mj_arr_at(const mj_val_t *arr, size_t idx);

void mj_escape_str(const char *in, char *out, size_t out_sz);

#endif /* MINI_JSON_H */
