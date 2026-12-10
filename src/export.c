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

    fputs("<!DOCTYPE html>\n<html lang=\"zh-Hant\">\n<head>\n"
          "<meta charset=\"utf-8\">\n"
          "<meta name=\"viewport\" content=\"width=device-width,"
          " initial-scale=1\">\n<title>", f);
    fprintf(f, "%s</title>\n", title && *title ? title : "知識圖譜");
    fputs("<script src=\"https://unpkg.com/cytoscape@3.28.1/"
          "dist/cytoscape.min.js\"></script>\n<style>\n"
          "html,body{margin:0;height:100%;font-family:'Microsoft JhengHei',"
          "sans-serif;}\n"
          "#wrap{display:flex;height:100%;}\n"
          "#side{width:320px;padding:16px;overflow-y:auto;"
          "background:#f7f8fa;border-right:1px solid #ddd;}\n"
          "#side h1{font-size:18px;margin:0 0 8px;}\n"
          "#side .stat{color:#666;font-size:13px;margin:4px 0 12px;}\n"
          "#info{background:#fff;border:1px solid #e94;padding:10px;"
          "border-radius:6px;font-size:13px;min-height:60px;}\n"
          "#top{margin-top:14px;font-size:13px;}\n"
          "#top li{cursor:pointer;}\n"
          "#ctl{margin:12px 0;font-size:13px;}\n"
          "#ctl .row{margin:8px 0;}\n"
          "#ctl select{width:100%;padding:4px;margin-top:4px;}\n"
          "#ctl button{padding:6px 10px;margin-right:6px;cursor:pointer;}\n"
          "#ctl input[type=range]{width:150px;vertical-align:middle;}\n"
          "#cy{flex:1;}\n"
          "#err{display:none;padding:40px;text-align:center;color:#c00;}\n"
          "</style>\n</head>\n<body>\n"
          "<div id=\"wrap\">\n<div id=\"side\">\n", f);
    fprintf(f, "<h1>%s</h1>\n", esc_title);
    free(esc_title);
    fprintf(f, "<p class=\"stat\">節點 %d（存活 %d）｜邊 %d</p>\n",
            g->n_nodes, alive, g->n_edges);
    fputs("<div id=\"info\">點擊節點檢視細節；滾輪縮放，拖曳節點可調整位置。</div>\n"
          "<div id=\"ctl\">"
          "<div class=\"row\"><label for=\"lay\">佈局算法</label>"
          "<select id=\"lay\">"
          "<option value=\"cose\" selected>力引導（自動推開）</option>"
          "<option value=\"concentric\">同心圓（樞紐居中）</option>"
          "<option value=\"grid\">網格排列</option>"
          "<option value=\"circle\">環形排列</option>"
          "<option value=\"breadthfirst\">樹狀輻射</option>"
          "</select></div>"
          "<div class=\"row\"><button id=\"relayout\">重新排版</button>"
          "<button id=\"fitbtn\">檢視全圖</button></div>"
          "<div class=\"row\"><label for=\"ew\">邊權重下限</label> "
          "<input type=\"range\" id=\"ew\" min=\"0\" max=\"1\" step=\"0.05\" value=\"0\">"
          "<span id=\"ewv\">0.00</span></div>"
          "</div>"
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
        "'width':'mapData(weight,0,50,16,56)',"
        "'height':'mapData(weight,0,50,16,56)',"
        "'background-color':'data(color)',"
        "'font-size':'11px','text-valign':'bottom',"
        "'text-margin-y':4,color:'#333'}},\n"
        "{selector:'edge',style:{'width':'mapData(weight,0,10,1,5)',"
        "'line-color':'#9aa4b2','opacity':0.55,"
        "'curve-style':'bezier'}},\n"
        "{selector:':selected',style:{'border-width':3,"
        "'border-color':'#222'}}],\n"
        "userZoomingEnabled:true,userPanningEnabled:true});\n"
        "function runLayout(name){\n"
        "var o;\n"
        "if(name==='cose'){o={name:'cose',animate:false,"
        "randomize:true,'nodeRepulsion':1000000,"
        "'idealEdgeLength':150,'nodeOverlap':100,'padding':50,"
        "'gravity':5};}\n"
        "else if(name==='concentric'){o={name:'concentric',animate:false,"
        "padding:60,startAngle:1.5,"
        "clockwise:false,minNodeDegree:0};}\n"
        "else if(name==='grid'){o={name:'grid',animate:false,padding:50};}\n"
        "else if(name==='circle'){o={name:'circle',animate:false,padding:50};}\n"
        "else{o={name:'breadthfirst',animate:false,padding:50};}\n"
        "cy.layout(o).run();\n"
        "}\n"
        "function relax(){\n"
        "var ns=cy.nodes(),p=[],i,j,it;\n"
        "for(i=0;i<ns.length;i++){p.push({n:ns[i],\n"
        "x:ns[i].position('x'),y:ns[i].position('y'),\n"
        "r:ns[i].width()/2+10});}\n"
        "for(it=0;it<150;it++){\n"
        "var moved=false;\n"
        "for(i=0;i<p.length;i++)for(j=i+1;j<p.length;j++){\n"
        "var dx=p[j].x-p[i].x,dy=p[j].y-p[i].y;\n"
        "var d=Math.sqrt(dx*dx+dy*dy);\n"
        "if(d<0.01){dx=0.1;dy=0;d=0.14;}\n"
        "var min=p[i].r+p[j].r;\n"
        "if(d<min){var k=(min-d)/2/d;\n"
        "p[i].x-=dx*k;p[i].y-=dy*k;\n"
        "p[j].x+=dx*k;p[j].y+=dy*k;moved=true;}\n"
        "}\n"
        "if(!moved)break;}\n"
        "for(i=0;i<p.length;i++){p[i].n.position('x',p[i].x);\n"
        "p[i].n.position('y',p[i].y);}\n"
        "}\n"
        "cy.on('layoutstop',function(){relax();cy.fit(cy.elements(),40);});\n"
        "runLayout('cose');\n"
        "document.getElementById('lay').onchange=function(){"
        "runLayout(this.value);};\n"
        "document.getElementById('relayout').onclick=function(){"
        "runLayout(document.getElementById('lay').value);};\n"
        "document.getElementById('fitbtn').onclick=function(){"
        "cy.fit(cy.elements(),40);};\n"
        "var ew=document.getElementById('ew');\n"
        "function applyEW(){\n"
        "var t=parseFloat(ew.value);\n"
        "document.getElementById('ewv').textContent=t.toFixed(2);\n"
        "cy.startBatch();\n"
        "cy.edges().forEach(function(e){e.style('display',"
        "e.data('weight')>=t?'element':'none');});\n"
        "cy.endBatch();\n"
        "}\n"
        "ew.oninput=applyEW;\n"
        "cy.on('tap','node',function(e){var d=e.data();"
        "document.getElementById('info').innerHTML="
        "'<b>'+d.label+'</b><br>weight: '+d.weight.toFixed(3)+"
        "'<br>PageRank: '+d.pagerank.toFixed(5)+"
        "'<br>集群: '+d.cluster+'<br>出現文件數: '+d.ndocs+"
        "'<br>語言: '+(d.lang===0?'中文':'英文');});\n"
        "cy.on('tap',function(e){if(e.target===cy){"
        "document.getElementById('info').innerHTML="
        "'點擊節點檢視細節；滾輪縮放、拖曳平移。';}});\n"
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