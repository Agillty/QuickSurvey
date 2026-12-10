/* util.c - 通用工具：字串緩衝、日誌、檔案、雜湊表、JSON 剖析器 */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>

static int g_verbose = 1;

void qs_set_verbose(int v) { g_verbose = v; }

void qs_log(int level, const char *fmt, ...) {
    if (level > g_verbose) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* ---------------- StrBuf ---------------- */
void sb_init(StrBuf *b) { b->data = NULL; b->len = 0; b->cap = 0; }

void sb_free(StrBuf *b) { free(b->data); b->data = NULL; b->len = b->cap = 0; }

void sb_reserve(StrBuf *b, size_t need) {
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 32;
    while (cap < need) cap *= 2;
    char *nd = (char *)realloc(b->data, cap);
    if (!nd) { fprintf(stderr, "OOM\n"); exit(1); }
    b->data = nd;
    b->cap = cap;
}

void sb_addc(StrBuf *b, char c) {
    sb_reserve(b, b->len + 2);
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

void sb_adds(StrBuf *b, const char *s) {
    if (!s) return;
    size_t n = strlen(s);
    sb_reserve(b, b->len + n + 1);
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void sb_addsf(StrBuf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need < 0) { va_end(ap2); return; }
    sb_reserve(b, b->len + (size_t)need + 1);
    vsnprintf(b->data + b->len, (size_t)need + 1, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)need;
}

/* ---------------- 檔案 ---------------- */
char *qs_read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    if (out_len) *out_len = rd;
    return buf;
}

char *qs_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *r = (char *)malloc(n + 1);
    if (!r) return NULL;
    memcpy(r, s, n + 1);
    return r;
}

/* 判斷 UTF-8 字串是否含 CJK（U+4E00-U+9FFF 等） */
int qs_str_has_cjk(const char *s) {
    if (!s) return 0;
    unsigned char *p = (unsigned char *)s;
    while (*p) {
        unsigned char c = *p;
        if (c >= 0xE4 && c <= 0xE9) {
            /* 3-byte UTF-8 leading for CJK Unified Ideographs (U+4E00-U+9FFF: E4-E9) */
            if (p[1] && p[2]) {
                unsigned cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
                if (cp >= 0x4E00 && cp <= 0x9FFF) return 1;
                if (cp >= 0x3400 && cp <= 0x4DBF) return 1;
            }
            p += 3;
        } else if (c >= 0xF0) {
            p += 4;
        } else if (c >= 0xE0) {
            p += 3;
        } else if (c >= 0xC0) {
            p += 2;
        } else {
            p += 1;
        }
    }
    return 0;
}

/* JSON 跳脫：回傳 malloc 字串 */
char *qs_json_escape(const char *s) {
    StrBuf b;
    sb_init(&b);
    if (!s) { sb_adds(&b, ""); return b.data ? b.data : qs_strdup(""); }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '"':  sb_adds(&b, "\\\""); break;
            case '\\': sb_adds(&b, "\\\\"); break;
            case '\n': sb_adds(&b, "\\n"); break;
            case '\r': sb_adds(&b, "\\r"); break;
            case '\t': sb_adds(&b, "\\t"); break;
            case '\b': sb_adds(&b, "\\b"); break;
            case '\f': sb_adds(&b, "\\f"); break;
            default:
                if (c < 0x20) sb_addsf(&b, "\\u%04x", c);
                else sb_addc(&b, (char)c);
        }
    }
    if (!b.data) return qs_strdup("");
    return b.data;
}

/* ---------------- HMap ---------------- */
struct HMap {
    char **keys;
    int   *vals;
    int    n;
    int    cap;
};

HMap *hm_new(void) {
    HMap *m = (HMap *)calloc(1, sizeof(HMap));
    return m;
}

void hm_free(HMap *m) {
    if (!m) return;
    for (int i = 0; i < m->n; i++) free(m->keys[i]);
    free(m->keys);
    free(m->vals);
    free(m);
}

static unsigned hm_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

void hm_put(HMap *m, const char *key, int val) {
    /* 先找是否存在（线性查找，詞表規模小可接受） */
    for (int i = 0; i < m->n; i++) {
        if (strcmp(m->keys[i], key) == 0) { m->vals[i] = val; return; }
    }
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 64;
        m->keys = (char **)realloc(m->keys, m->cap * sizeof(char *));
        m->vals = (int *)realloc(m->vals, m->cap * sizeof(int));
    }
    m->keys[m->n] = qs_strdup(key);
    m->vals[m->n] = val;
    m->n++;
    (void)hm_hash; /* 保留：线性查找即可 */
}

int hm_get(HMap *m, const char *key) {
    for (int i = 0; i < m->n; i++)
        if (strcmp(m->keys[i], key) == 0) return m->vals[i];
    return -1;
}

/* ---------------- 極小 JSON 剖析器 ---------------- */
typedef struct {
    const char *p;
    const char *end;
    int         depth;
} JParser;

static Json *jp_value(JParser *jp);

static void jp_skip_ws(JParser *jp) {
    while (jp->p < jp->end) {
        char c = *jp->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') jp->p++;
        else break;
    }
}

static Json *jp_new(JsonType t) {
    Json *j = (Json *)calloc(1, sizeof(Json));
    j->type = t;
    return j;
}

/* 解析 UTF-8 碼點並寫入 StrBuf */
static void jp_put_codepoint(StrBuf *b, unsigned cp) {
    if (cp <= 0x7F) {
        sb_addc(b, (char)cp);
    } else if (cp <= 0x7FF) {
        sb_addc(b, (char)(0xC0 | (cp >> 6)));
        sb_addc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        sb_addc(b, (char)(0xE0 | (cp >> 12)));
        sb_addc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_addc(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        sb_addc(b, (char)(0xF0 | (cp >> 18)));
        sb_addc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sb_addc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_addc(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static int jp_hex4(const char *s, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

static char *jp_parse_string(JParser *jp) {
    if (jp->p >= jp->end || *jp->p != '"') return NULL;
    jp->p++;
    StrBuf b;
    sb_init(&b);
    while (jp->p < jp->end && *jp->p != '"') {
        if (*jp->p == '\\') {
            jp->p++;
            if (jp->p >= jp->end) break;
            char e = *jp->p++;
            switch (e) {
                case '"':  sb_addc(&b, '"'); break;
                case '\\': sb_addc(&b, '\\'); break;
                case '/':  sb_addc(&b, '/'); break;
                case 'b':  sb_addc(&b, '\b'); break;
                case 'f':  sb_addc(&b, '\f'); break;
                case 'n':  sb_addc(&b, '\n'); break;
                case 'r':  sb_addc(&b, '\r'); break;
                case 't':  sb_addc(&b, '\t'); break;
                case 'u': {
                    if (jp->end - jp->p < 4) { sb_free(&b); return NULL; }
                    unsigned cp;
                    if (!jp_hex4(jp->p, &cp)) { sb_free(&b); return NULL; }
                    jp->p += 4;
                    /* 處理 surrogate pair */
                    if (cp >= 0xD800 && cp <= 0xDBFF && jp->end - jp->p >= 6
                        && jp->p[0] == '\\' && jp->p[1] == 'u') {
                        unsigned lo;
                        if (jp_hex4(jp->p + 2, &lo)) {
                            jp->p += 6;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                    }
                    jp_put_codepoint(&b, cp);
                    break;
                }
                default: sb_addc(&b, e); break;
            }
        } else {
            sb_addc(&b, *jp->p++);
        }
    }
    if (jp->p >= jp->end || *jp->p != '"') { sb_free(&b); return NULL; }
    jp->p++; /* closing quote */
    if (!b.data) return qs_strdup("");
    return b.data;
}

static Json *jp_array(JParser *jp) {
    Json *j = jp_new(JSON_ARR);
    jp->p++; /* [ */
    jp_skip_ws(jp);
    if (jp->p < jp->end && *jp->p == ']') { jp->p++; return j; }
    int cap = 8;
    j->items = (Json **)malloc(cap * sizeof(Json *));
    for (;;) {
        Json *v = jp_value(jp);
        if (!v) { json_free(j); return NULL; }
        if (j->n == cap) {
            cap *= 2;
            j->items = (Json **)realloc(j->items, cap * sizeof(Json *));
        }
        j->items[j->n++] = v;
        jp_skip_ws(jp);
        if (jp->p < jp->end && *jp->p == ',') { jp->p++; continue; }
        if (jp->p < jp->end && *jp->p == ']') { jp->p++; break; }
        json_free(j);
        return NULL;
    }
    return j;
}

static Json *jp_object(JParser *jp) {
    Json *j = jp_new(JSON_OBJ);
    jp->p++; /* { */
    jp_skip_ws(jp);
    if (jp->p < jp->end && *jp->p == '}') { jp->p++; return j; }
    int cap = 8;
    j->keys = (char **)malloc(cap * sizeof(char *));
    j->items = (Json **)malloc(cap * sizeof(Json *));
    for (;;) {
        jp_skip_ws(jp);
        char *k = jp_parse_string(jp);
        if (!k) { json_free(j); return NULL; }
        jp_skip_ws(jp);
        if (jp->p >= jp->end || *jp->p != ':') { free(k); json_free(j); return NULL; }
        jp->p++;
        Json *v = jp_value(jp);
        if (!v) { free(k); json_free(j); return NULL; }
        if (j->n == cap) {
            cap *= 2;
            j->keys = (char **)realloc(j->keys, cap * sizeof(char *));
            j->items = (Json **)realloc(j->items, cap * sizeof(Json *));
        }
        j->keys[j->n] = k;
        j->items[j->n] = v;
        j->n++;
        jp_skip_ws(jp);
        if (jp->p < jp->end && *jp->p == ',') { jp->p++; continue; }
        if (jp->p < jp->end && *jp->p == '}') { jp->p++; break; }
        json_free(j);
        return NULL;
    }
    return j;
}

static Json *jp_value(JParser *jp) {
    jp_skip_ws(jp);
    if (jp->p >= jp->end) return NULL;
    char c = *jp->p;
    if (c == '{') return jp_object(jp);
    if (c == '[') return jp_array(jp);
    if (c == '"') {
        char *s = jp_parse_string(jp);
        if (!s) return NULL;
        Json *j = jp_new(JSON_STR);
        j->str = s;
        return j;
    }
    if (c == 't' && jp->end - jp->p >= 4 && strncmp(jp->p, "true", 4) == 0) {
        jp->p += 4; Json *j = jp_new(JSON_BOOL); j->boolean = 1; return j;
    }
    if (c == 'f' && jp->end - jp->p >= 5 && strncmp(jp->p, "false", 5) == 0) {
        jp->p += 5; Json *j = jp_new(JSON_BOOL); j->boolean = 0; return j;
    }
    if (c == 'n' && jp->end - jp->p >= 4 && strncmp(jp->p, "null", 4) == 0) {
        jp->p += 4; return jp_new(JSON_NULL);
    }
    /* number */
    const char *start = jp->p;
    if (c == '-' || c == '+') jp->p++;
    while (jp->p < jp->end && ((*jp->p >= '0' && *jp->p <= '9') ||
           *jp->p == '.' || *jp->p == 'e' || *jp->p == 'E' ||
           *jp->p == '-' || *jp->p == '+')) jp->p++;
    if (jp->p == start) return NULL;
    char tmp[64];
    size_t n = (size_t)(jp->p - start);
    if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    memcpy(tmp, start, n);
    tmp[n] = '\0';
    Json *j = jp_new(JSON_NUM);
    j->num = strtod(tmp, NULL);
    return j;
}

Json *json_parse(const char *text) {
    if (!text) return NULL;
    JParser jp;
    jp.p = text;
    jp.end = text + strlen(text);
    jp.depth = 0;
    return jp_value(&jp);
}

void json_free(Json *j) {
    if (!j) return;
    free(j->str);
    for (int i = 0; i < j->n; i++) {
        json_free(j->items[i]);
        if (j->keys) free(j->keys[i]);
    }
    free(j->items);
    free(j->keys);
    free(j);
}

Json *json_obj_get(Json *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJ || !key) return NULL;
    for (int i = 0; i < obj->n; i++)
        if (obj->keys[i] && strcmp(obj->keys[i], key) == 0)
            return obj->items[i];
    return NULL;
}

const char *json_as_str(Json *j) {
    if (!j || j->type != JSON_STR) return NULL;
    return j->str;
}

double json_as_num(Json *j) {
    if (!j) return 0;
    if (j->type == JSON_NUM) return j->num;
    return 0;
}

int json_n_items(Json *j) {
    if (!j) return 0;
    if (j->type == JSON_ARR || j->type == JSON_OBJ) return j->n;
    return 0;
}

Json *json_item(Json *j, int i) {
    if (!j || (j->type != JSON_ARR && j->type != JSON_OBJ)) return NULL;
    if (i < 0 || i >= j->n) return NULL;
    return j->items[i];
}