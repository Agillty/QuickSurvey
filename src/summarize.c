/* summarize.c - PageRank、集群（連通分量）、抽取式摘要 */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <time.h>

/* ---------------- PageRank（無向加權圖，冪迭代） ---------------- */
void analyze_pagerank(Graph *g, double damp, int iter, double tol) {
    int n = g->n_nodes;
    if (n == 0) return;
    if (damp <= 0.0) damp = 0.85;
    if (iter <= 0) iter = 30;
    if (tol <= 0.0) tol = 1e-6;

    double *pr  = (double *)calloc((size_t)n, sizeof(double));
    double *npr = (double *)calloc((size_t)n, sizeof(double));
    double *outw = (double *)calloc((size_t)n, sizeof(double));
    double base = (1.0 - damp) / (double)n;

    for (int i = 0; i < n; i++)
        pr[i] = g->nodes[i].alive ? 1.0 / (double)n : 0.0;
    for (int e = 0; e < g->n_edges; e++) {
        outw[g->edges[e].src] += g->edges[e].w;
        outw[g->edges[e].dst] += g->edges[e].w; /* 無向：兩端都計 */
    }

    for (int it = 0; it < iter; it++) {
        for (int i = 0; i < n; i++) npr[i] = base;
        for (int e = 0; e < g->n_edges; e++) {
            Edge *ed = &g->edges[e];
            if (!g->nodes[ed->src].alive || !g->nodes[ed->dst].alive) continue;
            double ws = outw[ed->src] > 0 ? ed->w / outw[ed->src] : 0.0;
            double wd = outw[ed->dst] > 0 ? ed->w / outw[ed->dst] : 0.0;
            npr[ed->dst] += damp * pr[ed->src] * ws;
            npr[ed->src] += damp * pr[ed->dst] * wd;
        }
        double delta = 0.0;
        for (int i = 0; i < n; i++) {
            if (!g->nodes[i].alive) { npr[i] = 0.0; continue; }
            delta += fabs(npr[i] - pr[i]);
            pr[i] = npr[i];
        }
        if (delta < tol) break;
    }
    for (int i = 0; i < n; i++) g->nodes[i].pagerank = pr[i];
    free(pr); free(npr); free(outw);
    qs_log(2, "[summarize] PageRank 完成\n");
}

/* ---------------- 集群：連通分量（並查集） ---------------- */
static int uf_find(int *p, int x) {
    while (p[x] != x) { p[x] = p[p[x]]; x = p[x]; }
    return x;
}

void analyze_cluster(Graph *g) {
    int n = g->n_nodes;
    if (n == 0) return;
    int *p = (int *)malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) p[i] = i;
    for (int e = 0; e < g->n_edges; e++) {
        int a = g->edges[e].src, b = g->edges[e].dst;
        if (a < 0 || b < 0 || a >= n || b >= n) continue;
        if (!g->nodes[a].alive || !g->nodes[b].alive) continue;
        int ra = uf_find(p, a), rb = uf_find(p, b);
        if (ra != rb) p[ra] = rb;
    }
    int *rc = (int *)calloc((size_t)n, sizeof(int)); /* root -> cluster id */
    for (int i = 0; i < n; i++) rc[i] = -1;
    int next = 0;
    for (int i = 0; i < n; i++) {
        if (!g->nodes[i].alive) { g->nodes[i].cluster = -1; continue; }
        int r = uf_find(p, i);
        if (rc[r] < 0) rc[r] = next++;
        g->nodes[i].cluster = rc[r];
    }
    free(p); free(rc);
    qs_log(1, "[summarize] 集群數：%d\n", next);
}

/* ---------------- 抽取式摘要 ---------------- */

/* 詞是否出現在句子中：CJK 用子字串、英文用整詞比對 */
static int term_occurs(const char *term, const char *text) {
    if (!term || !text || !*term) return 0;
    if (qs_str_has_cjk(term))
        return strstr(text, term) != NULL;
    size_t lt = strlen(term);
    const char *p = text;
    while ((p = strstr(p, term)) != NULL) {
        int left_ok  = (p == text) || !isalpha((unsigned char)p[-1]);
        char after = p[lt];
        int right_ok = (after == '\0') || !isalpha((unsigned char)after);
        if (left_ok && right_ok) return 1;
        p += lt;
    }
    return 0;
}

typedef struct {
    int    doc, page, idx;
    double score;
    char  *text;
} SentScore;

typedef struct { SentScore *item; int n, cap; } SentList;

static void ss_free(SentList *sl) {
    for (int i = 0; i < sl->n; i++) free(sl->item[i].text);
    free(sl->item);
    sl->item = NULL; sl->n = sl->cap = 0;
}

static void ss_add(SentList *sl, int doc, int page, int idx,
                   const char *text, double score) {
    if (sl->n == sl->cap) {
        sl->cap = sl->cap ? sl->cap * 2 : 32;
        sl->item = (SentScore *)realloc(sl->item,
                                        (size_t)sl->cap * sizeof(SentScore));
    }
    SentScore *s = &sl->item[sl->n++];
    s->doc = doc; s->page = page; s->idx = idx;
    s->text = qs_strdup(text);
    s->score = score;
}

/* 取前 n_top 個存活且 weight>0 的節點索引（依 weight 降冪），回傳實際數量 */
static int top_nodes(Graph *g, int n_top, int **out) {
    int *idx = (int *)malloc((size_t)(g->n_nodes > 0 ? g->n_nodes : 1)
                             * sizeof(int));
    int m = 0;
    for (int i = 0; i < g->n_nodes; i++)
        if (g->nodes[i].alive && g->nodes[i].weight > 0) idx[m++] = i;
    for (int i = 0; i < m; i++) {
        int best = i;
        for (int j = i + 1; j < m; j++)
            if (g->nodes[idx[j]].weight > g->nodes[idx[best]].weight) best = j;
        int t = idx[i]; idx[i] = idx[best]; idx[best] = t;
    }
    int take = m < n_top ? m : n_top;
    int *res = (int *)malloc((size_t)take * sizeof(int));
    memcpy(res, idx, (size_t)take * sizeof(int));
    free(idx);
    *out = res;
    return take;
}

static int cmp_ss(const void *a, const void *b) {
    const SentScore *x = (const SentScore *)a, *y = (const SentScore *)b;
    if (y->score != x->score) return (y->score > x->score) - (y->score < x->score);
    return 0;
}
static int cmp_doc_order(const void *a, const void *b) {
    const SentScore *x = (const SentScore *)a, *y = (const SentScore *)b;
    if (x->doc != y->doc) return x->doc - y->doc;
    if (x->page != y->page) return x->page - y->page;
    return x->idx - y->idx;
}

char *summarize_text(Graph *g, Doc *docs, int n_docs) {
    StrBuf b;
    sb_init(&b);

    int alive = 0;
    for (int i = 0; i < g->n_nodes; i++)
        if (g->nodes[i].alive) alive++;

    time_t now = time(NULL);
    char tbuf[64];
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));

    sb_addsf(&b, "【QuickSurvey 知識圖譜摘要】\n");
    sb_addsf(&b, "產生時間：%s\n", tbuf);
    sb_addsf(&b, "文件數：%d｜概念節點：%d（存活 %d）｜邊：%d\n\n",
             n_docs, g->n_nodes, alive, g->n_edges);

    /* --- 核心概念 --- */
    int K = 10;
    int *top = NULL;
    int n_top = top_nodes(g, K, &top);
    sb_adds(&b, "▍核心概念（內化後重要度排序）\n");
    int shown = 0;
    for (int i = 0; i < n_top; i++) {
        Node *nd = &g->nodes[top[i]];
        sb_addsf(&b, " %2d. %s（weight=%.3f, 文件頻次=%d, 集群=%d）\n",
                 i + 1, nd->label, nd->weight, nd->n_docs, nd->cluster);
        shown++;
    }
    if (shown == 0) sb_adds(&b, " （無存活概念）\n");
    sb_addc(&b, '\n');
    free(top);

    /* --- 收集所有句子並評分 --- */
    top = NULL;
    n_top = top_nodes(g, 12, &top); /* 評分用前 12 個概念 */
    SentList sl;
    sl.item = NULL; sl.n = sl.cap = 0;
    for (int d = 0; d < n_docs; d++) {
        Doc *doc = &docs[d];
        if (doc->error) continue;
        for (int p = 0; p < doc->n_pages; p++) {
            PageTok *pg = &doc->pages[p];
            for (int s = 0; s < pg->n_sentences; s++) {
                const char *sen = pg->sentences[s];
                double sc = 0.0;
                for (int i = 0; i < n_top; i++) {
                    if (!g->nodes[top[i]].alive) continue;
                    if (term_occurs(g->nodes[top[i]].label, sen))
                        sc += g->nodes[top[i]].weight;
                }
                size_t len = strlen(sen);
                if (len > 0) sc /= sqrt((double)len); /* 抑制長句 */
                if (sc > 0) ss_add(&sl, d, p, s, sen, sc);
            }
        }
    }
    free(top);

    /* --- 選前 10 句，再依文件順序輸出（每文件最多 3 句） --- */
    qsort(sl.item, (size_t)sl.n, sizeof(SentScore), cmp_ss);
    int pick_n = sl.n < 10 ? sl.n : 10;
    SentScore *pick = (SentScore *)malloc((size_t)(pick_n > 0 ? pick_n : 1)
                                          * sizeof(SentScore));
    memcpy(pick, sl.item, (size_t)pick_n * sizeof(SentScore));
    qsort(pick, (size_t)pick_n, sizeof(SentScore), cmp_doc_order);

    sb_adds(&b, "▍文件重點句\n");
    int cur_doc = -1, per_doc = 0;
    for (int i = 0; i < pick_n; i++) {
        if (pick[i].doc != cur_doc) {
            sb_addsf(&b, "◆ %s\n", docs[pick[i].doc].id);
            cur_doc = pick[i].doc;
            per_doc = 0;
        }
        if (per_doc >= 3) continue;
        sb_addsf(&b, "  · %s\n", pick[i].text);
        per_doc++;
    }
    if (pick_n == 0) sb_adds(&b, " （無可摘要的句子）\n");

    ss_free(&sl);
    free(pick);
    return b.data ? b.data : qs_strdup("");
}