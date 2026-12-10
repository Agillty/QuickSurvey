/* graph.c - 從文件 token 建構知識圖譜（節點＝概念詞，邊＝共現） */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void graph_init(Graph *g) {
    memset(g, 0, sizeof(*g));
    g->label_map = hm_new();
}

static void node_free(Node *n) {
    free(n->label);
    free(n->docs);
    free(n->doc_tf);
}

void graph_free(Graph *g) {
    for (int i = 0; i < g->n_nodes; i++) node_free(&g->nodes[i]);
    free(g->nodes);
    free(g->edges);
    hm_free(g->label_map);
    g->label_map = NULL;
    g->nodes = NULL; g->n_nodes = g->cap_nodes = 0;
    g->edges = NULL; g->n_edges = g->cap_edges = 0;
}

void graph_rebuild_label_map(Graph *g) {
    hm_free(g->label_map);
    g->label_map = hm_new();
    for (int i = 0; i < g->n_nodes; i++) {
        if (g->nodes[i].label)
            hm_put(g->label_map, g->nodes[i].label, i);
    }
}

int graph_find_node(Graph *g, const char *label) {
    if (!label || !g->label_map) return -1;
    return hm_get(g->label_map, label);
}

int graph_add_node(Graph *g, const char *label, int lang) {
    int id = graph_find_node(g, label);
    if (id >= 0) return id;
    if (g->n_nodes == g->cap_nodes) {
        g->cap_nodes = g->cap_nodes ? g->cap_nodes * 2 : 64;
        g->nodes = (Node *)realloc(g->nodes, g->cap_nodes * sizeof(Node));
        memset(g->nodes + g->n_nodes, 0,
               (g->cap_nodes - g->n_nodes) * sizeof(Node));
    }
    Node *n = &g->nodes[g->n_nodes];
    n->id = g->n_nodes;
    n->label = qs_strdup(label);
    n->lang = lang;
    n->tf = n->df = n->tfidf = n->weight = n->pagerank = 0;
    n->cluster = -1;
    n->merged_into = -1;
    n->alive = 1;
    n->docs = NULL; n->doc_tf = NULL; n->n_docs = n->cap_docs = 0;
    id = g->n_nodes;
    g->n_nodes++;
    if (g->label_map) hm_put(g->label_map, label, id);
    return id;
}

static void node_add_doc(Node *n, int doc_idx, double tf) {
    if (n->n_docs == n->cap_docs) {
        n->cap_docs = n->cap_docs ? n->cap_docs * 2 : 8;
        n->docs = (int *)realloc(n->docs, n->cap_docs * sizeof(int));
        n->doc_tf = (double *)realloc(n->doc_tf, n->cap_docs * sizeof(double));
    }
    n->docs[n->n_docs] = doc_idx;
    n->doc_tf[n->n_docs] = tf;
    n->n_docs++;
}

void graph_add_edge(Graph *g, int src, int dst, double w) {
    if (src == dst) return;
    if (src > dst) { int t = src; src = dst; dst = t; }
    if (g->n_edges == g->cap_edges) {
        g->cap_edges = g->cap_edges ? g->cap_edges * 2 : 64;
        g->edges = (Edge *)realloc(g->edges, g->cap_edges * sizeof(Edge));
    }
    g->edges[g->n_edges].src = src;
    g->edges[g->n_edges].dst = dst;
    g->edges[g->n_edges].w = w;
    g->n_edges++;
}

/* 文件內唯一詞 + 詞频 */
typedef struct { char **terms; int *counts; int n, cap; } TermList;

static void tl_add(TermList *tl, const char *tok) {
    for (int i = 0; i < tl->n; i++) {
        if (strcmp(tl->terms[i], tok) == 0) { tl->counts[i]++; return; }
    }
    if (tl->n == tl->cap) {
        tl->cap = tl->cap ? tl->cap * 2 : 32;
        tl->terms = (char **)realloc(tl->terms, tl->cap * sizeof(char *));
        tl->counts = (int *)realloc(tl->counts, tl->cap * sizeof(int));
    }
    tl->terms[tl->n] = qs_strdup(tok);
    tl->counts[tl->n] = 1;
    tl->n++;
}

static void tl_free(TermList *tl) {
    for (int i = 0; i < tl->n; i++) free(tl->terms[i]);
    free(tl->terms); free(tl->counts);
    tl->terms = NULL; tl->counts = NULL; tl->n = tl->cap = 0;
}

typedef struct { int idx; int count; } TermCount;
static int cmp_termcount(const void *a, const void *b) {
    const TermCount *x = (const TermCount *)a;
    const TermCount *y = (const TermCount *)b;
    return y->count - x->count; /* 降幂 */
}

void graph_build(Graph *g, Doc *docs, int n_docs_total, int cooc_max_terms) {
    if (cooc_max_terms <= 0) cooc_max_terms = 40;
    g->n_docs = n_docs_total;

    /* 邊去重累加用映射："src:dst" -> edge index */
    HMap *emap = hm_new();

    TermList tl;
    memset(&tl, 0, sizeof(tl));

    /* 第一遍：統計每個節點的 tf/df 與文檔归屬 */
    for (int d = 0; d < n_docs_total; d++) {
        Doc *doc = &docs[d];
        if (doc->error) continue; /* 跳過失敗文件 */
        tl.n = 0; /* 重用缓冲 */
        for (int p = 0; p < doc->n_pages; p++) {
            PageTok *pg = &doc->pages[p];
            for (int t = 0; t < pg->n_tokens; t++)
                tl_add(&tl, pg->tokens[t]);
        }
        for (int i = 0; i < tl.n; i++) {
            int lang = qs_str_has_cjk(tl.terms[i]) ? 0 : 1;
            int nid = graph_add_node(g, tl.terms[i], lang);
            Node *n = &g->nodes[nid];
            n->tf += tl.counts[i];
            n->df += 1;
            node_add_doc(n, d, (double)tl.counts[i]);
        }
        tl_free(&tl);
    }

    /* 第二遍：共现邊（取每文件前 K 高频詞做两两共现） */
    for (int d = 0; d < n_docs_total; d++) {
        Doc *doc = &docs[d];
        if (doc->error) continue;
        TermList tmp;
        memset(&tmp, 0, sizeof(tmp));
        for (int p = 0; p < doc->n_pages; p++) {
            PageTok *pg = &doc->pages[p];
            for (int t = 0; t < pg->n_tokens; t++)
                tl_add(&tmp, pg->tokens[t]);
        }
        int K = tmp.n < cooc_max_terms ? tmp.n : cooc_max_terms;
        TermCount *tc = (TermCount *)malloc((size_t)tmp.n * sizeof(TermCount));
        for (int i = 0; i < tmp.n; i++) { tc[i].idx = i; tc[i].count = tmp.counts[i]; }
        qsort(tc, (size_t)tmp.n, sizeof(TermCount), cmp_termcount);

        /* 前 K 詞映射到 node id */
        int *nids = (int *)malloc((size_t)K * sizeof(int));
        int kn = 0;
        for (int i = 0; i < K; i++) {
            int nid = graph_find_node(g, tmp.terms[tc[i].idx]);
            if (nid >= 0) nids[kn++] = nid;
        }
        for (int a = 0; a < kn; a++) {
            for (int b = a + 1; b < kn; b++) {
                int s = nids[a] < nids[b] ? nids[a] : nids[b];
                int t = nids[a] < nids[b] ? nids[b] : nids[a];
                char key[32];
                snprintf(key, sizeof(key), "%d:%d", s, t);
                int eidx = hm_get(emap, key);
                if (eidx >= 0) {
                    g->edges[eidx].w += 1.0;
                } else {
                    graph_add_edge(g, s, t, 1.0);
                    hm_put(emap, key, g->n_edges - 1);
                }
            }
        }
        free(nids);
        free(tc);
        tl_free(&tmp);
    }
    hm_free(emap);

    /* 第三遍：計算 TF-IDF 與初始權重 */
    double N = (double)(g->n_docs > 0 ? g->n_docs : 1);
    for (int i = 0; i < g->n_nodes; i++) {
        Node *n = &g->nodes[i];
        if (n->df <= 0) continue;
        double idf = log(N / n->df);
        if (idf < 0) idf = 0; /* df==N 時 idf=0，避免负權 */
        double acc = 0;
        for (int k = 0; k < n->n_docs; k++)
            acc += (1.0 + log(n->doc_tf[k]));
        n->tfidf = idf * acc;
        n->weight = n->tfidf;
        n->pagerank = n->weight;
    }

    qs_log(1, "[graph] 節點 %d，邊 %d\n", g->n_nodes, g->n_edges);
}