#define _GNU_SOURCE
#include "mini_json.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    int depth;
} parser_t;

static void skip_ws(parser_t *st)
{
    while (*st->p == ' ' || *st->p == '\t' || *st->p == '\r' || *st->p == '\n') st->p++;
}

static mj_val_t *new_val(mj_type_t t)
{
    mj_val_t *v = calloc(1, sizeof(*v));
    if (v) v->type = t;
    return v;
}

static char *parse_string(parser_t *st)
{
    if (*st->p != '"') return NULL;
    st->p++;
    size_t cap = 64, len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;

    while (*st->p && *st->p != '"') {
        unsigned char c = (unsigned char)*st->p++;
        if (c == '\\') {
            char e = *st->p++;
            if (!e) break;
            if (e == '"') c = '"';
            else if (e == '\\') c = '\\';
            else if (e == '/') c = '/';
            else if (e == 'b') c = '\b';
            else if (e == 'f') c = '\f';
            else if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else if (e == 'u') {
                char hx[5] = {0};
                for (int i = 0; i < 4 && st->p[i]; i++) hx[i] = st->p[i];
                if (strlen(hx) == 4) {
                    unsigned int cp = (unsigned int)strtoul(hx, NULL, 16);
                    st->p += 4;
                    c = (cp >= 32 && cp < 127) ? (unsigned char)cp : '?';
                } else {
                    c = '?';
                }
            } else {
                c = (unsigned char)e;
            }
        }
        if (len + 2 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        buf[len++] = (char)c;
    }
    if (*st->p == '"') st->p++;
    buf[len] = '\0';
    return buf;
}

static mj_val_t *parse_value(parser_t *st);

static mj_val_t *parse_array(parser_t *st)
{
    st->p++; /* '[' */
    mj_val_t *arr = new_val(MJ_ARR);
    if (!arr) return NULL;
    skip_ws(st);
    if (*st->p == ']') { st->p++; return arr; }

    mj_val_t *tail = NULL;
    while (*st->p) {
        skip_ws(st);
        mj_val_t *item = parse_value(st);
        if (!item) { mj_free(arr); return NULL; }
        if (!arr->child) arr->child = item;
        else tail->next = item;
        tail = item;

        skip_ws(st);
        if (*st->p == ',') { st->p++; continue; }
        if (*st->p == ']') { st->p++; return arr; }
        mj_free(arr);
        return NULL;
    }
    mj_free(arr);
    return NULL;
}

static mj_val_t *parse_object(parser_t *st)
{
    st->p++; /* '{' */
    mj_val_t *obj = new_val(MJ_OBJ);
    if (!obj) return NULL;
    skip_ws(st);
    if (*st->p == '}') { st->p++; return obj; }

    mj_val_t *tail = NULL;
    while (*st->p) {
        skip_ws(st);
        char *key = parse_string(st);
        if (!key) { mj_free(obj); return NULL; }
        skip_ws(st);
        if (*st->p != ':') { free(key); mj_free(obj); return NULL; }
        st->p++;
        skip_ws(st);
        mj_val_t *val = parse_value(st);
        if (!val) { free(key); mj_free(obj); return NULL; }
        val->key = key;
        if (!obj->child) obj->child = val;
        else tail->next = val;
        tail = val;

        skip_ws(st);
        if (*st->p == ',') { st->p++; continue; }
        if (*st->p == '}') { st->p++; return obj; }
        mj_free(obj);
        return NULL;
    }
    mj_free(obj);
    return NULL;
}

static mj_val_t *parse_value(parser_t *st)
{
    if (++st->depth > 32) return NULL;
    skip_ws(st);
    mj_val_t *res = NULL;

    if (*st->p == '{') {
        res = parse_object(st);
    } else if (*st->p == '[') {
        res = parse_array(st);
    } else if (*st->p == '"') {
        char *s = parse_string(st);
        if (s) {
            res = new_val(MJ_STR);
            if (res) res->sval = s;
            else free(s);
        }
    } else if (strncmp(st->p, "true", 4) == 0) {
        st->p += 4;
        res = new_val(MJ_BOOL);
        if (res) res->bval = true;
    } else if (strncmp(st->p, "false", 5) == 0) {
        st->p += 5;
        res = new_val(MJ_BOOL);
        if (res) res->bval = false;
    } else if (strncmp(st->p, "null", 4) == 0) {
        st->p += 4;
        res = new_val(MJ_NULL);
    } else if (*st->p == '-' || isdigit((unsigned char)*st->p)) {
        char *end = NULL;
        double num = strtod(st->p, &end);
        if (end && end != st->p) {
            st->p = end;
            res = new_val(MJ_NUM);
            if (res) res->nval = num;
        }
    }
    st->depth--;
    return res;
}

mj_val_t *mj_parse(const char *src)
{
    if (!src) return NULL;
    parser_t st = { .p = src, .depth = 0 };
    return parse_value(&st);
}

void mj_free(mj_val_t *v)
{
    while (v) {
        mj_val_t *nxt = v->next;
        free(v->key);
        free(v->sval);
        if (v->child) mj_free(v->child);
        free(v);
        v = nxt;
    }
}

const mj_val_t *mj_get(const mj_val_t *obj, const char *key)
{
    if (!obj || obj->type != MJ_OBJ || !key) return NULL;
    for (const mj_val_t *c = obj->child; c; c = c->next) {
        if (c->key && strcmp(c->key, key) == 0) return c;
    }
    return NULL;
}

const char *mj_str(const mj_val_t *obj, const char *key, const char *def)
{
    const mj_val_t *v = mj_get(obj, key);
    return (v && v->type == MJ_STR && v->sval) ? v->sval : def;
}

double mj_num(const mj_val_t *obj, const char *key, double def)
{
    const mj_val_t *v = mj_get(obj, key);
    if (!v) return def;
    if (v->type == MJ_NUM) return v->nval;
    if (v->type == MJ_STR && v->sval && *v->sval) {
        char *end = NULL;
        double d = strtod(v->sval, &end);
        if (end != v->sval) return d;
    }
    return def;
}

bool mj_bool(const mj_val_t *obj, const char *key, bool def)
{
    const mj_val_t *v = mj_get(obj, key);
    return (v && v->type == MJ_BOOL) ? v->bval : def;
}

size_t mj_arr_len(const mj_val_t *arr)
{
    if (!arr || arr->type != MJ_ARR) return 0;
    size_t n = 0;
    for (const mj_val_t *c = arr->child; c; c = c->next) n++;
    return n;
}

const mj_val_t *mj_arr_at(const mj_val_t *arr, size_t idx)
{
    if (!arr || arr->type != MJ_ARR) return NULL;
    size_t n = 0;
    for (const mj_val_t *c = arr->child; c; c = c->next, n++) {
        if (n == idx) return c;
    }
    return NULL;
}

void mj_escape_str(const char *in, char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    size_t o = 0;
    if (!in) in = "";
    for (size_t i = 0; in[i] && o + 2 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') {
            if (o + 3 >= out_sz) break;
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c == '\n') {
            if (o + 3 >= out_sz) break;
            out[o++] = '\\'; out[o++] = 'n';
        } else if (c == '\r') {
            if (o + 3 >= out_sz) break;
            out[o++] = '\\'; out[o++] = 'r';
        } else if (c == '\t') {
            if (o + 3 >= out_sz) break;
            out[o++] = '\\'; out[o++] = 't';
        } else if (c >= 32) {
            out[o++] = (char)c;
        }
    }
    out[o] = '\0';
}
