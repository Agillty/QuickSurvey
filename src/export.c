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
int export_html(Graph *g, const char *out_path, const char *title,
                const char *summary) {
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
           "#tools{margin:12px 0;font-size:13px;}\n"
           "#tools button{padding:6px 10px;margin:2px 6px 2px 0;cursor:pointer;}\n"
           "#gstatus{color:#0a7;font-size:12px;margin-top:4px;min-height:16px;white-space:pre-wrap;}\n"
           "#chatwrap{margin-top:14px;border-top:1px solid #ddd;padding-top:10px;font-size:13px;}\n"
           "#chatwrap h2{font-size:15px;margin:0 0 6px;}\n"
           "#chatmsg{background:#fff;border:1px solid #ddd;border-radius:6px;padding:8px;max-height:260px;overflow-y:auto;margin:6px 0;}\n"
           "#chatmsg .u{color:#06c;margin:6px 0 2px;font-weight:bold;}\n"
           "#chatmsg .a{color:#222;margin:2px 0 8px;white-space:pre-wrap;word-break:break-word;}\n"
           "#chatmsg .s{color:#888;font-size:12px;margin:2px 0;}\n"
           "#chatrow{display:flex;gap:6px;}\n"
           "#chatq{flex:1;padding:6px;font-family:inherit;font-size:13px;resize:vertical;min-height:34px;}\n"
           "#chatsend{padding:6px 12px;cursor:pointer;}\n"
           "#apisum{cursor:pointer;color:#06c;font-size:12px;margin:6px 0;user-select:none;}\n"
           "#apiconfig{display:none;font-size:12px;}\n"
           "#apiconfig input{width:100%;padding:4px;margin:2px 0 6px;box-sizing:border-box;}\n"
           "#apiconfig .note{color:#888;font-size:11px;}\n"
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
          "<div id=\"tools\">"
"<div class=\"row\">"
"<button id=\"savebtn\">另存圖譜</button>"
"<button id=\"loadbtn\">讀取圖譜</button>"
"<button id=\"mergebtn\">合併圖譜</button>"
"</div>"
"<div id=\"gstatus\"></div>"
"</div>"
"<input type=\"file\" id=\"fileload\" accept=\".json,application/json\" style=\"display:none\">"
"<div id=\"chatwrap\">"
"<h2>Graph RAG 問答</h2>"
"<div id=\"apisum\">▶ LLM 伺服器設定（本機檢索，僅子圖上傳）</div>"
"<div id=\"apiconfig\">"
"<label>API 端點（base URL）</label>"
"<input id=\"apiurl\" type=\"text\" placeholder=\"https://your-server/v1\">"
"<label>API 金鑰</label>"
"<input id=\"apikey\" type=\"password\" placeholder=\"留空則只用本機檢索\">"
"<label>模型名稱</label>"
"<input id=\"apimodel\" type=\"text\" placeholder=\"例如 local-35b\">"
"<div class=\"note\">檢索完全在本機瀏覽器進行；只有問題與子圖會傳送到此端點。API 金鑰只保存在瀏覽器 localStorage，不會寫入任何檔案。請確認伺服器已開啟 CORS。</div>"
"</div>"
"<div id=\"chatmsg\"></div>"
"<div id=\"chatrow\">"
"<textarea id=\"chatq\" placeholder=\"輸入問題，例如：有哪些核心概念？\"></textarea>"
"<button id=\"chatsend\">送出</button>"
"</div>"
"</div>"
"</div>\n<div id=\"cy\"></div>\n</div>\n<div id=\"err\">"
          "無法載入 Cytoscape.js（需要網路連線）。</div>\n<script>\n", f);

    /* 嵌入摘要（Graph RAG 脈絡用） */
    char *esc_sum = qs_json_escape(summary && *summary ? summary : "");
    fprintf(f, "var SUMMARY=\"%s\";\n", esc_sum);
    free(esc_sum);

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
        "ol.appendChild(li);});\n"
        "var pendingMode='replace';\n"
        "function statusMsg(t){document.getElementById('gstatus').textContent=t;}\n"
        "function rebuildTopList(){\n"
        "var ns=cy.nodes().map(function(n){return n.data();});\n"
        "ns.sort(function(a,b){return (b.weight||0)-(a.weight||0);});\n"
        "ns=ns.slice(0,10);var ol=document.getElementById('toplist');\n"
        "ol.innerHTML='';\n"
        "ns.forEach(function(d){var li=document.createElement('li');\n"
        "li.textContent=d.label+'（'+(d.weight||0).toFixed(2)+'）';\n"
        "li.onclick=function(){var nd=cy.getElementById(d.id);\n"
        "cy.elements().unselectify();nd.selectify();\n"
        "cy.animate({center:{nodes:nd},zoom:1.4},{duration:300});};\n"
        "ol.appendChild(li);});}\n"
        "function normNode(nd){return {id:String(nd.id),label:nd.label||'',\n"
        "weight:nd.weight||0,pagerank:nd.pagerank||0,\n"
        "cluster:(nd.cluster==null?-1:nd.cluster),lang:nd.lang||0,\n"
        "ndocs:(nd.ndocs!=null?nd.ndocs:(nd.n_docs!=null?nd.n_docs:0)),\n"
        "color:nd.color||'#4e79a7',x:nd.x,y:nd.y};}\n"
        "function normEdge(ed){\n"
        "var s=(ed.source!=null)?ed.source:((ed.src!=null)?ed.src:null);\n"
        "var t=(ed.target!=null)?ed.target:((ed.dst!=null)?ed.dst:null);\n"
        "var w=(ed.weight!=null)?ed.weight:((ed.w!=null)?ed.w:0);\n"
        "return {source:String(s),target:String(t),weight:w||0};}\n"
        "function serializeGraph(){\n"
        "var nodes=[],edges=[];\n"
        "cy.nodes().forEach(function(n){var d=n.data(),p=n.position();\n"
        "nodes.push({id:d.id,label:d.label,weight:d.weight,\n"
        "pagerank:d.pagerank,cluster:d.cluster,lang:d.lang,\n"
        "ndocs:d.ndocs,color:d.color,x:p.x,y:p.y});});\n"
        "cy.edges().forEach(function(e){var d=e.data();\n"
        "edges.push({source:d.source,target:d.target,weight:d.weight});});\n"
        "return {nodes:nodes,edges:edges};}\n"
        "function downloadGraph(){\n"
        "var obj={format:'quicksurvey-graph',version:1,graph:serializeGraph()};\n"
        "var blob=new Blob([JSON.stringify(obj)],{type:'application/json'});\n"
        "var a=document.createElement('a');\n"
        "a.href=URL.createObjectURL(blob);\n"
        "a.download='graph_saved.json';\n"
        "document.body.appendChild(a);a.click();\n"
        "setTimeout(function(){URL.revokeObjectURL(a.href);a.remove();},0);\n"
        "statusMsg('已下載 graph_saved.json（含節點位置）');}\n"
        "function applyReplace(obj){\n"
        "var g=obj.graph||obj;\n"
        "var ns=(g.nodes||[]).map(normNode);\n"
        "var es=(g.edges||[]).map(normEdge);\n"
        "var els=[];\n"
        "ns.forEach(function(d){els.push({group:'nodes',data:d});});\n"
        "es.forEach(function(d){els.push({group:'edges',data:d});});\n"
        "cy.elements().remove();\n"
        "cy.add(els);\n"
        "cy.nodes().forEach(function(n){\n"
        "var d=n.data();\n"
        "if(d.x==null||isNaN(d.x)){\n"
        "n.position({x:(Math.random()-0.5)*800,\n"
        "y:(Math.random()-0.5)*800});}});\n"
        "rebuildTopList();\n"
        "cy.fit(cy.elements(),40);}\n"
        "function mergeGraph(obj){\n"
        "var g=obj.graph||obj;\n"
        "var ns=(g.nodes||[]).map(normNode);\n"
        "var es=(g.edges||[]).map(normEdge);\n"
        "var curMap={},idMap={},added=0,mergedE=0;\n"
        "cy.nodes().forEach(function(n){curMap[n.data().label]=n.id();});\n"
        "var newNodes=[];\n"
        "ns.forEach(function(d){\n"
        "if(d.label&&curMap.hasOwnProperty(d.label)){\n"
        "var ex=cy.getElementById(curMap[d.label]);\n"
        "ex.data('weight',(ex.data('weight')||0)+d.weight);\n"
        "idMap[d.id]=curMap[d.label];\n"
        "}else{\n"
        "var nid='imp_'+d.id;\n"
        "idMap[d.id]=nid;\n"
        "if(d.label)curMap[d.label]=nid;\n"
        "added++;\n"
        "newNodes.push({group:'nodes',data:{id:nid,label:d.label,\n"
        "weight:d.weight,pagerank:d.pagerank,cluster:d.cluster,\n"
        "lang:d.lang,ndocs:d.ndocs,color:d.color}});}});\n"
        "cy.add(newNodes);\n"
        "newNodes.forEach(function(el){\n"
        "var x=(Math.random()-0.5)*1600,y=(Math.random()-0.5)*1600;\n"
        "cy.getElementById(el.data.id).position({x:x,y:y});});\n"
        "var eMap={},nMap={},newE=[];\n"
        "cy.edges().forEach(function(e){var d=e.data();\n"
        "eMap[(d.source<d.target?d.source+'|'+d.target:\n"
        "d.target+'|'+d.source)]=e;});\n"
        "es.forEach(function(ed){\n"
        "var s=idMap[ed.source],t=idMap[ed.target];\n"
        "if(!s||!t||s===t)return;\n"
        "var k=(s<t?s+'|'+t:t+'|'+s);\n"
        "var ex=eMap[k];\n"
        "if(ex){ex.data('weight',(ex.data('weight')||0)+ed.weight);\n"
        "mergedE++;}\n"
        "else if(nMap[k]){nMap[k].data.weight+=ed.weight;mergedE++;}\n"
        "else{var ne={group:'edges',\n"
        "data:{source:s,target:t,weight:ed.weight}};\n"
        "newE.push(ne);nMap[k]=ne;}});\n"
        "if(newE.length)cy.add(newE);\n"
        "rebuildTopList();\n"
        "cy.fit(cy.elements(),40);\n"
        "return {added:added,merged:mergedE};}\n"
        "function tokenize(q){\n"
        "return q.toLowerCase().match(/[a-z0-9_]+|[\\u4e00-\\u9fff]/g)||[];}\n"
        "function searchSub(q){\n"
        "var ws=tokenize(q),sc={};\n"
        "cy.nodes().forEach(function(n){\n"
        "var lab=(n.data().label||'').toLowerCase(),s=0;\n"
        "ws.forEach(function(w){if(lab.indexOf(w)>=0)\n"
        "s+=(w.length>1?2:1);});\n"
        "sc[n.id()]=s;});\n"
        "var all=cy.nodes().map(function(n){return n;});\n"
        "var hits=all.filter(function(n){return sc[n.id()]>0;});\n"
        "hits.sort(function(a,b){return sc[b.id()]-sc[a.id()]||\n"
        "(b.data().weight||0)-(a.data().weight||0);});\n"
        "var picked={};\n"
        "hits.slice(0,8).forEach(function(n){picked[n.id()]=1;});\n"
        "var extra=0;\n"
        "cy.edges().forEach(function(e){\n"
        "if(extra>=6)return;\n"
        "var s=e.source().id(),t=e.target().id();\n"
        "if(picked[s]&&!picked[t]){picked[t]=1;extra++;}\n"
        "else if(picked[t]&&!picked[s]){picked[s]=1;extra++;}});\n"
        "var out=[];\n"
        "cy.nodes().forEach(function(n){if(picked[n.id()])out.push(n.id());});\n"
        "return out;}\n"
        "function subgraphText(ids){\n"
        "var set={};ids.forEach(function(i){set[i]=1;});\n"
        "var lines=[];\n"
        "cy.nodes().forEach(function(n){\n"
        "if(!set[n.id()])return;\n"
        "var d=n.data();\n"
        "lines.push('節點：'+d.label+'（weight '+d.weight.toFixed(2)+\n"
        "'，出現文件 '+d.ndocs+'）');});\n"
        "cy.edges().forEach(function(e){\n"
        "var s=e.source().id(),t=e.target().id();\n"
        "if(!set[s]||!set[t])return;\n"
        "lines.push('關係：'+e.source().data().label+' --['+\n"
        "e.data().weight.toFixed(2)+']--> '+e.target().data().label);});\n"
        "return lines.join('\\n');}\n"
        "function appendMsg(k,t){\n"
        "var d=document.getElementById('chatmsg');\n"
        "var el=document.createElement('div');\n"
        "el.className=k;el.textContent=t;\n"
        "d.appendChild(el);d.scrollTop=d.scrollHeight;}\n"
        "function getApiCfg(){return {\n"
        "url:localStorage.getItem('qs_api_url')||'',\n"
        "key:localStorage.getItem('qs_api_key')||'',\n"
        "model:localStorage.getItem('qs_api_model')||''};}\n"
        "function saveApiCfg(){\n"
        "localStorage.setItem('qs_api_url',\n"
        "document.getElementById('apiurl').value.trim());\n"
        "localStorage.setItem('qs_api_key',\n"
        "document.getElementById('apikey').value.trim());\n"
        "localStorage.setItem('qs_api_model',\n"
        "document.getElementById('apimodel').value.trim());\n"
        "statusMsg('API 設定已存入瀏覽器 localStorage。');}\n"
        "function ask(){\n"
        "var q=document.getElementById('chatq').value.trim();\n"
        "if(!q)return;\n"
        "appendMsg('u','Q：'+q);\n"
        "document.getElementById('chatq').value='';\n"
        "var ids=searchSub(q);\n"
        "var st=subgraphText(ids);\n"
        "appendMsg('s','本機檢索到 '+ids.length+' 個相關節點。');\n"
        "var cfg=getApiCfg();\n"
        "if(!cfg.url||!cfg.model){\n"
        "appendMsg('a','（未設定 LLM 伺服器，僅本機檢索結果）\\n'+\n"
        "(st||'（無相關節點，請換關鍵字）'));\n"
        "return;}\n"
        "var sys='你是知識圖譜問答助理。以下子圖與摘要來自本機知識圖譜，'\n"
        "'請僅根據它們回答，使用繁體中文。';\n"
        "var user='【子圖】\\n'+(st||'（無）')+'\\n【摘要】\\n'+\n"
        "(SUMMARY||'')+'\\n【問題】'+q;\n"
        "appendMsg('a','（呼叫伺服器中…）');\n"
        "var box=document.getElementById('chatmsg');\n"
        "fetch(cfg.url.replace(/\\/+$/,'')+'/chat/completions',{\n"
        "method:'POST',\n"
        "headers:{'Content-Type':'application/json',\n"
        "'Authorization':'Bearer '+cfg.key},\n"
        "body:JSON.stringify({model:cfg.model,\n"
        "messages:[{role:'system',content:sys},\n"
        "{role:'user',content:user}]})})\n"
        ".then(function(r){return r.json();})\n"
        ".then(function(j){\n"
        "var ans=(j.choices&&j.choices[0]&&j.choices[0].message&&\n"
        "j.choices[0].message.content)||JSON.stringify(j);\n"
        "if(box.lastChild)box.lastChild.remove();\n"
        "appendMsg('a',ans);})\n"
        ".catch(function(e){\n"
        "if(box.lastChild)box.lastChild.remove();\n"
        "appendMsg('a','伺服器呼叫失敗：'+e.message+\n"
        "'。本機檢索子圖：\\n'+(st||'（無）'));});\n"
        "}\n"
        "document.getElementById('savebtn').onclick=downloadGraph;\n"
        "document.getElementById('loadbtn').onclick=function(){\n"
        "pendingMode='replace';document.getElementById('fileload').click();};\n"
        "document.getElementById('mergebtn').onclick=function(){\n"
        "pendingMode='merge';document.getElementById('fileload').click();};\n"
        "document.getElementById('fileload').onchange=function(){\n"
        "var fd=this.files[0];if(!fd)return;\n"
        "var rd=new FileReader();\n"
        "rd.onload=function(){\n"
        "try{var obj=JSON.parse(rd.result);\n"
        "if(pendingMode==='replace'){applyReplace(obj);\n"
        "statusMsg('已讀取並替換圖譜。');}\n"
        "else{var r=mergeGraph(obj);\n"
        "statusMsg('合併完成：新增 '+r.added+' 節點、'+\n"
        "'累加 '+r.merged+' 條邊。');}\n"
        "}catch(e){statusMsg('檔案解析失敗：'+e.message);}};\n"
        "rd.readAsText(fd);this.value='';};\n"
        "document.getElementById('chatsend').onclick=ask;\n"
        "document.getElementById('chatq').onkeydown=function(e){\n"
        "if(e.key==='Enter'&&!e.shiftKey){e.preventDefault();ask();}};\n"
        "document.getElementById('apisum').onclick=function(){\n"
        "var c=document.getElementById('apiconfig');\n"
        "var show=(c.style.display==='none'||!c.style.display);\n"
        "c.style.display=show?'block':'none';\n"
        "this.textContent=(show?'▼':'▶')+\n"
        "' LLM 伺服器設定（本機檢索，僅子圖上傳）';};\n"
        "var _cfg=getApiCfg();\n"
        "document.getElementById('apiurl').value=_cfg.url;\n"
        "document.getElementById('apikey').value=_cfg.key;\n"
        "document.getElementById('apimodel').value=_cfg.model;\n"
        "document.getElementById('apiurl').onchange=saveApiCfg;\n"
        "document.getElementById('apikey').onchange=saveApiCfg;\n"
        "document.getElementById('apimodel').onchange=saveApiCfg;\n"
        "}\n</script>\n</body>\n</html>\n", f);

    fclose(f);
    qs_log(1, "[export] HTML 已輸出：%s\n", out_path);
    return 0;
}