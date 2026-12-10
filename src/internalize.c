/* internalize.c - 內化學習：合併近似詞、去重、剪枝低價值節點、權重強化
 *
 * 設計目標：讓圖譜「隨時間改進」——
 *   1. merge   ：把近似重複的概念（單復數、詞形變體、高重疊中文詞）合併，
 *                合併時聯集其證據（出現文件），避免重複計次。
 *   2. recompute：合併後重算 df / TF-IDF。
 *   3. prune   ：標記低價值且孤立的節點為已剪枝（保留軌跡、可復原）。
 *   4. rebuild ：解析被合併節點的邊、丟掉指向死節點或自環的邊。
 *   5. reinforce：以相鄰權重擴散做幾輪強化，讓核心概念更突出。
 */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* 解析 merged_into 鏈，回到存活的代表節點 */
static int follow(Graph *g, int id) {
    int guard = 0;
    while (id >= 0 && id < g->n_nodes && g->nodes[id].merged_into >= 0
           && guard++ < g->n_nodes) {
        id = g->nodes[id].merged_into;
    }
    return id;
}

/* 取 UTF-8 碼點填入數组，回傳碼點個數 */
static int utf8_decode(const char *s, unsigned *cps, int max) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max) {
        unsigned char c = *p;
        unsigned cp;
        int len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 0x6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 0xE) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07; len = 4; }
        else { p++; continue; }
        if (len > 1) {
            for (int i = 1; i < len && p[i]; i++)
                cp = (cp << 6) | (p[i] & 0x3F);
        }
        cps[n++] = cp;
        p += len;
    }
    return n;
}

static int contains_cp(const unsigned *set, int n, unsigned cp) {
    for (int i = 0; i < n; i++) if (set[i] == cp) return 1;
    return 0;
}

/* 字元 Jaccard 相似度 */
static double char_jaccard(const char *a, const char *b) {
    unsigned ca[256], cb[256];
    int na = utf8_decode(a, ca, 256);
    int nb = utf8_decode(b, cb, 256);
    if (na == 0 || nb == 0) return 0;
    int inter = 0;
    for (int i = 0; i < na; i++)
        if (contains_cp(cb, nb, ca[i])) inter++;
    int uni = na + nb - inter;
    return uni > 0 ? (double)inter / (double)uni : 0;
}

/* b 是否為 a 的子串（字節级，UTF-8 安全） */
static int is_substring(const char *sub, const char *full) {
    if (!sub || !full) return 0;
    size_t ls = strlen(sub), lf = strlen(full);
    if (ls > lf) return 0;
    for (size_t i = 0; i + ls <= lf; i++)
        if (strncmp(full + i, sub, ls) == 0) return 1;
    return 0;
}

/* 两詞相似度（含子串加成） */
static double term_similarity(const char *a, const char *b, double threshold) {
    if (!a || !b) return 0;
    double j = char_jaccard(a, b);
    if (j >= threshold) return j;
    /* 子串：一個詞完全包含另一個，視為高相似（需外層再用 df 把關） */
    if (is_substring(a, b) || is_substring(b, a)) {
        double s = 0.85;
        return s > j ? s : j;
    }
    return j;
}

/* 把 s 的證據（文檔）聯集进 canonical，回傳 0 成功 */
static void merge_node(Graph *g, int s, int c) {
    Node *ns = &g->nodes[s];
    Node *nc = &g->nodes[c];
    nc->tf += ns->tf;
    for (int i = 0; i < ns->n_docs; i++) {
        int d = ns->docs[i];
        int found = 0;
        for (int k = 0; k < nc->n_docs; k++)
            if (nc->docs[k] == d) { found = 1; break; }
        if (!found) {
            if (nc->n_docs == nc->cap_docs) {
                nc->cap_docs = nc->cap_docs ? nc->cap_docs * 2 : 8;
                nc->docs = (int *)realloc(nc->docs, nc->cap_docs * sizeof(int));
                nc->doc_tf = (double *)realloc(nc->doc_tf,
                                               nc->cap_docs * sizeof(double));
            }
            nc->docs[nc->n_docs] = d;
            nc->doc_tf[nc->n_docs] = ns->doc_tf[i];
            nc->n_docs++;
        }
    }
    ns->merged_into = c;
    ns->alive = 0;
}

/* 重算存活節點的 df 與 TF-IDF */
static void recompute_tfidf(Graph *g) {
    double N = (double)(g->n_docs > 0 ? g->n_docs : 1);
    for (int i = 0; i < g->n_nodes; i++) {
        Node *n = &g->nodes[i];
        if (!n->alive) continue;
        n->df = (double)n->n_docs; /* 合併後以唯一文檔數為準 */
        double idf = log(N / (n->df > 0 ? n->df : 1));
        if (idf < 0) idf = 0;
        double acc = 0;
        for (int k = 0; k < n->n_docs; k++)
            acc += (1.0 + log(n->doc_tf[k] > 0 ? n->doc_tf[k] : 1));
        n->tfidf = idf * acc;
        n->weight = n->tfidf;
    }
}

/* 解析邊、丟死節點與自環 */
static void rebuild_edges(Graph *g) {
    Edge *ne = (Edge *)malloc((size_t)(g->n_edges + 1) * sizeof(Edge));
    int cnt = 0;
    HMap *seen = hm_new();
    for (int i = 0; i < g->n_edges; i++) {
        int s = follow(g, g->edges[i].src);
        int t = follow(g, g->edges[i].dst);
        if (s < 0 || t < 0 || s == t) continue;
        if (!g->nodes[s].alive || !g->nodes[t].alive) continue;
        if (s > t) { int x = s; s = t; t = x; }
        char key[32];
        snprintf(key, sizeof(key), "%d:%d", s, t);
        if (hm_get(seen, key) >= 0) {
            /* 已存在：累加權重 */
            int eidx = hm_get(seen, key);
            ne[eidx].w += g->edges[i].w;
            continue;
        }
        ne[cnt].src = s;
        ne[cnt].dst = t;
        ne[cnt].w = g->edges[i].w;
        hm_put(seen, key, cnt);
        cnt++;
    }
    hm_free(seen);
    free(g->edges);
    g->edges = ne;
    g->n_edges = cnt;
    g->cap_edges = cnt + 1;
}

void internalize(Graph *g, Doc *docs, int n_docs, InternalizeConfig cfg) {
    (void)docs; (void)n_docs;
    if (g->n_nodes == 0) return;

    int merges = 0;

    /* --- 1. 合併近似詞：按權重降序，低權重併入高權重代表 --- */
    if (cfg.merge_similar) {
        int *order = (int *)malloc((size_t)g->n_nodes * sizeof(int));
        for (int i = 0; i < g->n_nodes; i++) order[i] = i;
        /* 簡單选择排序按 weight 降序（節點數不大） */
        for (int i = 0; i < g->n_nodes; i++) {
            int best = i;
            for (int j = i + 1; j < g->n_nodes; j++)
                if (g->nodes[order[j]].weight > g->nodes[order[best]].weight)
                    best = j;
            int t = order[i]; order[i] = order[best]; order[best] = t;
        }
        for (int i = 0; i < g->n_nodes; i++) {
            int c = order[i];
            if (!g->nodes[c].alive) continue;
            for (int j = i + 1; j < g->n_nodes; j++) {
                int s = order[j];
                if (!g->nodes[s].alive) continue;
                if (g->nodes[s].lang != g->nodes[c].lang) continue;
                double sim = term_similarity(g->nodes[s].label,
                                             g->nodes[c].label,
                                             cfg.merge_threshold);
                if (sim < cfg.merge_threshold) {
                    /* 子串規則：僅當較弱方 df<=2 才合併，避免誤併有意義概念 */
                    int sub = is_substring(g->nodes[s].label, g->nodes[c].label) ||
                              is_substring(g->nodes[c].label, g->nodes[s].label);
                    if (!sub) continue;
                    int min_df = (int)(g->nodes[s].df < g->nodes[c].df
                                       ? g->nodes[s].df : g->nodes[c].df);
                    if (min_df > 2) continue;
                }
                merge_node(g, s, c);
                merges++;
            }
        }
        free(order);
        qs_log(1, "[internalize] 合併近似詞 %d 次\n", merges);
    }

    /* --- 2. 重算 TF-IDF --- */
    recompute_tfidf(g);

    /* --- 3. 剪枝：低權重且孤立（度為 0）的節點 --- */
    int pruned = 0;
    if (cfg.prune) {
        /* 先算每個節點的度 */
        double *deg = (double *)calloc((size_t)g->n_nodes, sizeof(double));
        for (int i = 0; i < g->n_edges; i++) {
            deg[g->edges[i].src] += g->edges[i].w;
            deg[g->edges[i].dst] += g->edges[i].w;
        }
        for (int i = 0; i < g->n_nodes; i++) {
            Node *n = &g->nodes[i];
            if (!n->alive) continue;
            if (n->weight < cfg.prune_threshold && deg[i] <= 0) {
                n->alive = 0;
                pruned++;
            }
        }
        free(deg);
        qs_log(1, "[internalize] 剪枝節點 %d 個\n", pruned);
    }

    /* --- 4. 重建邊（解析合併、去除死節點與自環） --- */
    rebuild_edges(g);

    /* --- 5. 權重強化（扩散） --- */
    if (cfg.reinforce && cfg.rounds > 0) {
        double lambda = 0.3; /* 強化系數 */
        for (int r = 0; r < cfg.rounds; r++) {
            double *deg = (double *)calloc((size_t)g->n_nodes, sizeof(double));
            for (int i = 0; i < g->n_edges; i++) {
                deg[g->edges[i].src] += g->edges[i].w;
                deg[g->edges[i].dst] += g->edges[i].w;
            }
            for (int i = 0; i < g->n_nodes; i++) {
                Node *n = &g->nodes[i];
                if (!n->alive) continue;
                double acc = 0;
                for (int e = 0; e < g->n_edges; e++) {
                    Edge *ed = &g->edges[e];
                    if (ed->src == i) acc += g->nodes[ed->dst].weight * ed->w;
                    else if (ed->dst == i) acc += g->nodes[ed->src].weight * ed->w;
                }
                n->weight = n->tfidf + lambda * acc / (1.0 + deg[i]);
            }
            free(deg);
        }
        qs_log(1, "[internalize] 權重強化 %d 輪\n", cfg.rounds);
    }

    int alive = 0;
    for (int i = 0; i < g->n_nodes; i++)
        if (g->nodes[i].alive) alive++;
    qs_log(1, "[internalize] 完成：存活節點 %d / %d\n",
           alive, g->n_nodes);
}