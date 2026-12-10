/*
 * QuickSurvey - PDF 知識圖譜與內化學習工具（C 核心）
 *
 * 共用量別與各模組接口。Python 輔助層（tools/pdf_helper.py）負責
 * PDF 文字萃取與斷詞；C 核心負責知識圖譜建構、內化（合併／去重／剪枝）、
 * 摘要（PageRank＋集群＋抽取式）、SQLite 持久化與 JSON/HTML 匯出。
 */
#ifndef QS_H
#define QS_H

#include <stddef.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* 通用：動態字串緩衝                                                  */
/* ------------------------------------------------------------------ */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *b);
void sb_free(StrBuf *b);
void sb_reserve(StrBuf *b, size_t need);
void sb_addc(StrBuf *b, char c);
void sb_adds(StrBuf *b, const char *s);
void sb_addsf(StrBuf *b, const char *fmt, ...);

/* ------------------------------------------------------------------ */
/* 通用：日誌                                                          */
/* ------------------------------------------------------------------ */
void qs_log(int level, const char *fmt, ...); /* 0=quiet 1=info 2=debug */
void qs_set_verbose(int v);
#define QS_LOG_INFO(...)  qs_log(1, __VA_ARGS__)
#define QS_LOG_DEBUG(...) qs_log(2, __VA_ARGS__)
#define QS_LOG_ERR(...)   qs_log(1, __VA_ARGS__)

/* ------------------------------------------------------------------ */
/* 通用：檔案與字串                                                    */
/* ------------------------------------------------------------------ */
char *qs_read_file(const char *path, size_t *out_len); /* malloc, NUL 結尾 */
char *qs_strdup(const char *s);
int   qs_str_has_cjk(const char *s);   /* 是否含 CJK 字元 */
char *qs_json_escape(const char *s);   /* 回傳 malloc 的 JSON 安全字串 */

/* ------------------------------------------------------------------ */
/* 通用：雜湊表（string -> int）                                       */
/* ------------------------------------------------------------------ */
typedef struct HMap HMap;
HMap *hm_new(void);
void  hm_free(HMap *m);
void  hm_put(HMap *m, const char *key, int val);
int   hm_get(HMap *m, const char *key); /* 不存在回傳 -1 */

/* ------------------------------------------------------------------ */
/* 通用：極小 JSON 剖析器（DOM）                                       */
/* ------------------------------------------------------------------ */
typedef enum {
    JSON_NULL, JSON_BOOL, JSON_NUM, JSON_STR, JSON_ARR, JSON_OBJ
} JsonType;

typedef struct Json {
    JsonType type;
    char     *str;      /* JSON_STR / JSON_OBJ 的鍵不存此處 */
    double    num;      /* JSON_NUM */
    int       boolean;  /* JSON_BOOL */
    struct Json **items; /* JSON_ARR 元素 / JSON_OBJ 值（依鍵序） */
    char     **keys;     /* JSON_OBJ 鍵（與 items 對應） */
    int       n;         /* items/keys 數量 */
} Json;

Json  *json_parse(const char *text);          /* 失敗回傳 NULL */
void   json_free(Json *j);
Json  *json_obj_get(Json *obj, const char *key); /* 物件取鍵，否則 NULL */
const char *json_as_str(Json *j);             /* 字串值，否則 NULL */
double json_as_num(Json *j);
int    json_n_items(Json *j);
Json  *json_item(Json *j, int i);

/* ------------------------------------------------------------------ */
/* 文件與 token（由 JSONL 解析而來）                                   */
/* ------------------------------------------------------------------ */
typedef struct {
    char **tokens;    /* UTF-8 token */
    int    n_tokens;
    int    cap_tokens;
    char **sentences; /* 供抽取式摘要 */
    int    n_sentences;
    int    cap_sentences;
} PageTok;

typedef struct {
    char    *id;
    char    *path;
    char    *error;   /* NULL 表示成功 */
    int      n_pages;
    PageTok *pages;
} Doc;

/* 解析 JSONL 成 Doc 陣列；回傳 malloc 陣列，*out_n 為數量 */
Doc *qs_parse_jsonl(const char *jsonl_path, int *out_n);
void qs_docs_free(Doc *docs, int n);

/* ------------------------------------------------------------------ */
/* 知識圖譜                                                            */
/* ------------------------------------------------------------------ */
typedef struct {
    int     id;
    char   *label;        /* 正規化後的詞（UTF-8） */
    int     lang;         /* 0=zh 1=en 2=other */
    double  tf;           /* 總詞頻 */
    double  df;           /* 文件頻率 */
    double  tfidf;        /* 彙總 TF-IDF 權重 */
    double  weight;       /* 內化後的最終重要度 */
    double  pagerank;     /* 中心度 */
    int     cluster;      /* 集群 id（-1 未分） */
    int     merged_into;  /* 被合併到的節點 id（-1 為代表） */
    int     alive;        /* 1 存活，0 已剪枝 */
    int    *docs;         /* 出現此詞的文件索引 */
    double *doc_tf;       /* 與 docs 對應的各文件詞頻 */
    int     n_docs, cap_docs;
} Node;

typedef struct {
    int    src;
    int    dst;
    double w;             /* 共現權重 */
} Edge;

typedef struct {
    Node  *nodes;
    int    n_nodes, cap_nodes;
    Edge  *edges;
    int    n_edges, cap_edges;
    int    n_docs;        /* 文件總數（計算 IDF 用） */
    HMap  *label_map;     /* label -> node id（加速查找） */
} Graph;

void graph_init(Graph *g);
void graph_free(Graph *g);
int  graph_add_node(Graph *g, const char *label, int lang); /* 回傳 node id */
int  graph_find_node(Graph *g, const char *label);          /* 回傳 id 或 -1 */
void graph_add_edge(Graph *g, int src, int dst, double w);
void graph_rebuild_label_map(Graph *g);

/* 從文件 token 建構圖譜（TF/DF/共現/TF-IDF） */
void graph_build(Graph *g, Doc *docs, int n_docs, int cooc_max_terms);

/* ------------------------------------------------------------------ */
/* 內化學習（合併／去重／剪枝／權重強化）                              */
/* ------------------------------------------------------------------ */
typedef struct {
    int    merge_similar;   /* 是否合併近似重複詞 */
    double merge_threshold; /* 相似度阈值 */
    int    prune;           /* 是否剪枝低价值節點 */
    double prune_threshold; /* 剪枝權重阈值 */
    int    reinforce;       /* 是否做權重強化（PageRank 回灌） */
    int    rounds;          /* 內化輪數 */
} InternalizeConfig;

void internalize(Graph *g, Doc *docs, int n_docs, InternalizeConfig cfg);

/* ------------------------------------------------------------------ */
/* 分析（PageRank／集群／摘要）                                        */
/* ------------------------------------------------------------------ */
void analyze_pagerank(Graph *g, double damp, int iter, double tol);
void analyze_cluster(Graph *g);
char *summarize_text(Graph *g, Doc *docs, int n_docs); /* malloc 繁體中文摘要 */

/* ------------------------------------------------------------------ */
/* SQLite 持久化                                                       */
/* ------------------------------------------------------------------ */
int  store_open(const char *db_path);
void store_close(void);
int  store_save_graph(const char *db_path, Graph *g, Doc *docs, int n_docs,
                      const char *summary, int run_version);
int  store_run_count(const char *db_path);

/* ------------------------------------------------------------------ */
/* 匯出                                                               */
/* ------------------------------------------------------------------ */
int export_json(Graph *g, Doc *docs, int n_docs, const char *summary,
                const char *out_path);
int export_html(Graph *g, const char *out_path, const char *title,
                const char *summary);

/* ------------------------------------------------------------------ */
/* 設定                                                               */
/* ------------------------------------------------------------------ */
typedef struct {
    const char *input_dir;     /* PDF 目錄 */
    const char *tokens_path;   /* 已存在的 tokens JSONL（跳過 helper） */
    const char *out_dir;       /* 輸出目錄 */
    const char *python;        /* python 可執行檔 */
    const char *helper;        /* pdf_helper.py 路徑 */
    const char *db_path;       /* SQLite 路徑 */
    int    verbose;
    int    cooc_max_terms;     /* 共現取每文件前 K 詞 */
    InternalizeConfig icfg;
    double pagerank_damp;
    int    pagerank_iter;
    int    run_version;
} Config;

#endif /* QS_H */