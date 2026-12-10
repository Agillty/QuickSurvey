/* export.c - 匯出：JSON 結構化資料 + 自包含互動式 HTML（Cytoscape.js） */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* 集群配色盤（最多 16 色循環） */
static const char *PALETTE[] = {
    "#4e79a7", "#f28e2b", "#e15759", "#76b7b2", "#59a14f",
    "#edc948", "#b07aa1", "#ff9da7", "#9c755f", "#bab0ac",
    "#86bcb6", "#d37295", "#fabfd2", "#b6992d", "#499894", "#8cd17d"
};
#define N_PALETTE ((int)(sizeof(PALETTE) / sizeof(PALETTE[0])))

static int node_color(int cluster) {
    if (cluster < 0) return 12; /* 灰色：未集群（死節點） */
    return cluster % N_PALETTE;
}

/* 節點陣列 JSON（export_json 用） */
static void write_nodes_json(FILE *f, Graph *g) {
    fputs("[\n", f);
    for (int i = 0; i < g->n_nodes; i++) {
        Node *n = &g->nodes[i];
        char *lab = qs_json_escape(n->label ? n->label : "");
        fprintf(f, "  {\"id\":%d,\"label\":\"%s\",\"lang\":%d,"
                   "\"tf\":%.4f,\"df\":%.4f,\"tfidf\":%.4f,"
                   "\"weight\":%.4f,\"pagerank\":%.6f,"
                   "\"cluster\":%d,\"alive\":%d,\"merged_into\":%d,"
                   "\"n_docs\":%d}%s\n",
                n->id, lab, n->lang, n->tf, n->df, n->tfidf,
                n->weight, n->pagerank, n->cluster, n->alive,
                n->merged_into, n->n_docs,
                (i + 1 < g->n_nodes) ? "," : "");
        free(lab);
    }
    fputs("],\n", f);
}

static void write_edges_json(FILE *f, Graph *g) {
    fputs("[\n", f);
    for (int i = 0; i < g->n_edges; i++) {
        fprintf(f, "  {\"src\":%d,\"dst\":%d,\"w\":%.4f}%s\n",
                g->edges[i].src, g->edges[i].dst, g->edges[i].w,
                (i + 1 < g->n_edges) ? "," : "");
    }
    fputs("]\n", f);
}

int export_json(Graph *g, Doc *docs, int n_docs, const char *summary,
                const char *out_path) {
    FILE *f = fopen(out_path, "wb");
    if (!f) { qs_log(1, "[export] 無法寫入 %s\n", out_path); return -1; }

    int alive = 0;
    for (int i = 0; i < g->n_nodes; i++)
        if (g->nodes[i].alive) alive++;

    time_t now = time(NULL);
    char tbuf[64];
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));

    char *esc_sum = qs_json_escape(summary ? summary : "");
    fputs("{\n", f);
    fprintf(f, "  \"meta\":{\"generated_at\":\"%s\",\"n_docs\":%d,"
               "\"n_nodes\":%d,\"n_edges\":%d,\"n_alive\":%d},\n",
            tbuf, n_docs, g->n_nodes, g->n_edges, alive);
    fprintf(f, "  \"summary\":\"%s\",\n", esc_sum);
    free(esc_sum);

    /* documents */
    fputs("  \"documents\":[\n", f);
    for (int i = 0; i < n_docs; i++) {
        char *id = qs_json_escape(docs[i].id);
        char *path = qs_json_escape(docs[i].path);
        if (docs[i].error) {
            char *err = qs_json_escape(docs[i].error);
            fprintf(f, "    {\"id\":\"%s\",\"path\":\"%s\",\"n_pages\":%d,"
                       "\"error\":\"%s\"}%s\n",
                    id, path, docs[i].n_pages, err,
                    (i + 1 < n_docs) ? "," : "");
            free(err);
        } else {
            fprintf(f, "    {\"id\":\"%s\",\"path\":\"%s\",\"n_pages\":%d,"
                       "\"error\":null}%s\n",
                    id, path, docs[i].n_pages,
                    (i + 1 < n_docs) ? "," : "");
        }
        free(id); free(path);
    }
    fputs("  ],\n", f);

    fputs("  \"nodes\":", f);
    write_nodes_json(f, g);
    fputs("  \"edges\":", f);
    write_edges_json(f, g);
    fputs("}\n", f);
    fclose(f);
    qs_log(1, "[export] JSON 已輸出：%s\n", out_path);
    return 0;
}

/* ------------------------------------------------------------------ */
/* HTML：Cytoscape.js（CDN，MIT 授權）互動式視覺化                      */
/* ------------------------------------------------------------------ */
int export_html(Graph *g, const char *out_path, const char *title) {
    FILE *f = fopen(out_path, "wb");
    if (!f) { qs_log(1, "[export] 無法寫入 %s\n", out_path); return -1; }

    int alive = 0;
    for (int i = 0; i < g->n_nodes; i++)
        if (g->nodes[i].alive) alive++;

    char *esc_title = qs_json_escape(title && *title ? title : "知識圖譜");

    fputs("<!DOCTYPE html>\n<html lang=\"zh-Hant-Hant\">\n<head>\n"
          "<meta charset=\"utf-8\">\n"
          "<meta name=\"viewport\" content=\"width=device-width,"
          " initial-scale=1\">\n<title>", f);
    fprintf(f, "%s</title>\n", title && *title ? title : "知識圖譜");
    fputs("<script src=\"https://unpkg.com/cytoscape@3.28.1/"
          "dist/cytoscape.min.js\"></script>\n<style>\n"
          "html,body{margin:0;height:100%%;font-family:'Microsoft JhengHei',"
          "sans-serif;}\n"
          "#wrap{display:flex;height:100%%;}\n"
          "#side{width:320px;padding:16px;overflow-y:auto;"
          "background:#f7f8fa;border-right:1px solid #ddd;}\n"
          "#side h1{font-size:18px;margin:0 0 8px;}\n"
          "#side .stat{color:#666;font-size:13px;margin:4px 0 12px;}\n"
          "#info{background:#fff;border:1px solid #e94;padding:10px;"
          "border-radius:6px;font-size:13px;min-height:60px;}\n"
          "#top{margin-top:14px;font-size:13px;}\n"
          "#top li{cursor:pointer;}\n"
          "#cy{flex:1;}\n"
          "#err{display:none;padding:40px;text-align:center;color:#c00;}\n"
          "</style>\n</head>\n<body>\n"
          "<div id=\"wrap\">\n<div id=\"side\">\n", f);
    fprintf(f, "<h1>%s</h1>\n", esc_title);
    free(esc_title);
    fprintf(f, "<p class=\"stat\">節點 %d（存活 %d）｜邊 %d</p>\n",
            g->n_nodes, alive, g->n_edges);
    fputs("<div id=\"info\">點擊節點檢視細節；滾輪縮放、拖曳平移。</div>\n"
          "<div id=\"top\"><b>核心概念</b><ol id=\"toplist\"></ol></div>\n"
          "</div>\n<div id=\"cy\"></div>\n</div>\n<div id=\"err\">"
          "無法載入 Cytoscape.js（需要網路連線）。</div>\n<script>\n", f);

    /* 嵌入元素資料：只輸出存活節點 */
    fputs("var ELEMENTS={nodes:[\n", f);
    for (int i = 0; i < g->n_nodes; i++) {
        Node *n = &g->nodes[i];
        if (!n->alive) continue;
        char *lab = qs_json_escape(n->label ? n->label : "");
        fprintf(f, "{\"data\":{\"id\":\"n%d\",\"label\":\"%s\","
                   "\"weight\":%.4f,\"pagerank\":%.6f,"
                   "\"cluster\":%d,\"lang\":%d,\"ndocs\":%d,"
                   "\"color\":\"%s\"}}%s\n",
                n->id, lab, n->weight, n->pagerank, n->cluster, n->lang,
                n->n_docs, PALETTE[node_color(n->cluster)],
                (i + 1 < g->n_nodes) ? "," : "");
        free(lab);
    }
    fputs("],edges:[\n", f);
    for (int i = 0; i < g->n_edges; i++) {
        int s = g->edges[i].src, t = g->edges[i].dst;
        if (s >= g->n_nodes || t >= g->n_nodes) continue;
        if (!g->nodes[s].alive || !g->nodes[t].alive) continue;
        fprintf(f, "{\"data\":{\"source\":\"n%d\",\"target\":\"n%d\","
                   "\"weight\":%.4f}}%s\n",
                s, t, g->edges[i].w,
                (i + 1 < g->n_edges) ? "," : "");
    }
    fputs("]};\n", f);

    fputs(
        "if(typeof cytoscape==='undefined'){"
        "document.getElementById('err').style.display='block';"
        "document.getElementById('cy').style.display='none';}\n"
        "else{\n"
        "var cy=cytoscape({container:document.getElementById('cy'),"
        "elements:ELEMENTS,style:[\n"
        "{selector:'node',style:{'label':'data(label)',"
        "'width':'mapData(weight,0,50,18,70)',"
        "'height':'mapData(weight,0,50,18,70)',"
        "'background-color':'data(color)',"
        "'font-size':'11px','text-valign':'bottom',"
        "'text-margin-y':4,color:'#333'}},\n"
        "{selector:'edge',style:{'width':'mapData(weight,0,10,1,6)',"
        "'line-color':'#999','opacity':0.7,"
        "'curve-style':'bezier'}},\n"
        "{selector:':selected',style:{'border-width':3,"
        "'border-color':'#222'}}],\n"
        "layout:{name:'cose',animate:false,"
        "'nodeRepulsion':12000,'idealEdgeLength':90},"
        "userZoomingEnabled:true,userPanningEnabled:true});\n"
        "cy.on('tap','node',function(e){var d=e.data();"
        "document.getElementById('info').innerHTML="
        "'<b>'+d.label+'</b><br>weight: '+d.weight.toFixed(3)+"
        "<br>PageRank: '+d.pagerank.toFixed(5)+"
        "<br>集群: '+d.cluster+'<br>出現文件數: '+d.ndocs+"
        "<br>語言: '+(d.lang===0?'中文':'英文');});\n"
        "cy.on('tap',function(e){if(e.target===cy){"
        "document.getElementById('info').innerHTML="
        "'點擊節點檢視細節；滚輪縮放、拖曳平移。';}});\n"
        "var nodes=ELEMENTS.nodes.slice().sort(function(a,b){"
        "return b.data.weight-a.data.weight;}).slice(0,10);\n"
        "var ol=document.getElementById('toplist');\n"
        "nodes.forEach(function(n){var li=document.createElement('li');"
        "li.textContent=n.data.label+'（'+n.data.weight.toFixed(2)+'）';\n"
        "li.onclick=function(){var nd=cy.getElementById(n.data.id);"
        "cy.elements().unselectify();nd.selectify();"
        "cy.animate({center:{nodes:nd},zoom:1.4},{duration:300});};"
        "ol.appendChild(li);});\n}\n</script>\n</body>\n</html>\n", f);

    fclose(f);
    qs_log(1, "[export] HTML 已輸出：%s\n", out_path);
    return 0;
}