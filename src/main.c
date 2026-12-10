/* main.c - QuickSurvey 入口：掃描 PDF → 前處理 → 建圖 → 內化 →
 *          分析 → 摘要 → 持久化 → 匯出 */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <direct.h>
#define QS_MKDIR(p) _mkdir(p)
#define QS_STRICMP _stricmp
#define QS_SEP '\\'
#else
#include <sys/stat.h>
#include <strings.h>
#define QS_MKDIR(p) mkdir(p, 0755)
#define QS_STRICMP strcasecmp
#define QS_SEP '/'
#endif

static void usage(const char *prog) {
    fprintf(stderr,
        "QuickSurvey - PDF 知識圖譜與內化學習工具\n"
        "用法：%s [選項] <PDF 目錄>\n"
        "選項：\n"
        "  -o, --out DIR            輸出目錄（預設 ./out）\n"
        "  --db PATH                SQLite 路徑（預設 <out>/quick_survey.db）\n"
        "  --tokens PATH            使用既有 tokens JSONL，跳過 Python 前處理\n"
        "  --python PATH            Python 執行檔（預設 python）\n"
        "  --helper PATH            pdf_helper.py 路徑（預設 tools/pdf_helper.py）\n"
        "  --no-merge               關閉近似詞合併\n"
        "  --merge-threshold X      合併相似度閾值（預設 0.75）\n"
        "  --no-prune               關閉剪枝\n"
        "  --prune-threshold X      剪枝權重閾值（預設 1.0）\n"
        "  --no-reinforce           關閉權重強化\n"
        "  --rounds N               內化強化輪數（預設 2）\n"
        "  --cooc K                 共現取每文件前 K 詞（預設 40）\n"
        "  -v, --verbose            詳細日誌\n"
        "  -q, --quiet              靜音\n"
        "  -h, --help               此說明\n",
        prog);
}

/* 目錄下所有 *.pdf（不區分大小寫），依名稱排序 */
#ifdef _WIN32
#include <windows.h>
static int scan_pdfs(const char *dir, char ***out, int *out_n) {
    char pattern[1200];
    snprintf(pattern, sizeof(pattern), "%s%c*.pdf", dir, QS_SEP);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        qs_log(1, "[main] 無法開啟目錄 %s\n", dir);
        return -1;
    }
    int cap = 16, n = 0;
    char **list = (char **)malloc((size_t)cap * sizeof(char *));
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const char *name = fd.cFileName;
        size_t len = strlen(name);
        if (len < 5) continue;
        if (QS_STRICMP(name + len - 4, ".pdf") != 0) continue;
        if (n == cap) {
            cap *= 2;
            list = (char **)realloc(list, (size_t)cap * sizeof(char *));
        }
        list[n++] = qs_strdup(name);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (strcmp(list[i], list[j]) > 0) {
                char *t = list[i]; list[i] = list[j]; list[j] = t;
            }
    *out = list; *out_n = n;
    return 0;
}
#else
#include <dirent.h>
static int scan_pdfs(const char *dir, char ***out, int *out_n) {
    DIR *d = opendir(dir);
    if (!d) { qs_log(1, "[main] 無法開啟目錄 %s\n", dir); return -1; }
    int cap = 16, n = 0;
    char **list = (char **)malloc((size_t)cap * sizeof(char *));
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        size_t len = strlen(name);
        if (len < 5) continue;
        if (QS_STRICMP(name + len - 4, ".pdf") != 0) continue;
        if (n == cap) {
            cap *= 2;
            list = (char **)realloc(list, (size_t)cap * sizeof(char *));
        }
        list[n++] = qs_strdup(name);
    }
    closedir(d);
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (strcmp(list[i], list[j]) > 0) {
                char *t = list[i]; list[i] = list[j]; list[j] = t;
            }
    *out = list; *out_n = n;
    return 0;
}
#endif

static int ensure_dir(const char *path) {
    if (QS_MKDIR(path) == 0 || errno == EEXIST) return 0;
    qs_log(1, "[main] 無法建立目錄 %s（errno=%d）\n", path, errno);
    return -1;
}

/* 由檔案路徑取.basename（去尾、去 .pdf）作為 docid */
static char *basename_noext(const char *path) {
    const char *base = strrchr(path, '\\');
    const char *sep = strchr(path, '/');
    if (sep && (!base || sep > base)) base = sep;
    base = base ? base + 1 : path;
    size_t len = strlen(base);
    if (len > 4 && QS_STRICMP(base + len - 4, ".pdf") == 0) len -= 4;
    char *r = (char *)malloc(len + 1);
    memcpy(r, base, len);
    r[len] = '\0';
    return r;
}

int main(int argc, char **argv) {
    Config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.python = "python";
    cfg.helper = "tools/pdf_helper.py";
    cfg.verbose = 1;
    cfg.cooc_max_terms = 40;
    cfg.icfg.merge_similar = 1;
    cfg.icfg.merge_threshold = 0.75;
    cfg.icfg.prune = 1;
    cfg.icfg.prune_threshold = 1.0;
    cfg.icfg.reinforce = 1;
    cfg.icfg.rounds = 2;
    cfg.pagerank_damp = 0.85;
    cfg.pagerank_iter = 30;

    const char *input_dir = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((!strcmp(a, "-o") || !strcmp(a, "--out")) && i + 1 < argc)
            cfg.out_dir = argv[++i];
        else if (!strcmp(a, "--db") && i + 1 < argc)
            cfg.db_path = argv[++i];
        else if (!strcmp(a, "--tokens") && i + 1 < argc)
            cfg.tokens_path = argv[++i];
        else if (!strcmp(a, "--python") && i + 1 < argc)
            cfg.python = argv[++i];
        else if (!strcmp(a, "--helper") && i + 1 < argc)
            cfg.helper = argv[++i];
        else if (!strcmp(a, "--no-merge"))
            cfg.icfg.merge_similar = 0;
        else if (!strcmp(a, "--merge-threshold") && i + 1 < argc)
            cfg.icfg.merge_threshold = atof(argv[++i]);
        else if (!strcmp(a, "--no-prune"))
            cfg.icfg.prune = 0;
        else if (!strcmp(a, "--prune-threshold") && i + 1 < argc)
            cfg.icfg.prune_threshold = atof(argv[++i]);
        else if (!strcmp(a, "--no-reinforce"))
            cfg.icfg.reinforce = 0;
        else if (!strcmp(a, "--rounds") && i + 1 < argc)
            cfg.icfg.rounds = atoi(argv[++i]);
        else if (!strcmp(a, "--cooc") && i + 1 < argc)
            cfg.cooc_max_terms = atoi(argv[++i]);
        else if (!strcmp(a, "-v") || !strcmp(a, "--verbose"))
            cfg.verbose = 2;
        else if (!strcmp(a, "-q") || !strcmp(a, "--quiet"))
            cfg.verbose = 0;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage(argv[0]);
            return 0;
        } else if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "未知選項：%s\n", a);
            usage(argv[0]);
            return 2;
        } else if (!input_dir) {
            input_dir = a;
        } else {
            fprintf(stderr, "多餘的參數：%s\n", a);
            return 2;
        }
    }
    if (!input_dir && !cfg.tokens_path) { usage(argv[0]); return 2; }
    if (!cfg.out_dir) cfg.out_dir = "out";
    if (!cfg.db_path) {
        static char dbbuf[1024];
        snprintf(dbbuf, sizeof(dbbuf), "%s/quick_survey.db", cfg.out_dir);
        cfg.db_path = dbbuf;
    }

    qs_set_verbose(cfg.verbose);

    /* 1. 掃描 PDF（使用 --tokens 時可省略，文件資訊由 JSONL 提供） */
    char **pdfs = NULL;
    int n_pdfs = 0;
    if (!cfg.tokens_path) {
        if (scan_pdfs(input_dir, &pdfs, &n_pdfs) != 0) return 1;
        if (n_pdfs == 0) {
            qs_log(1, "[main] 目錄中沒有 PDF：%s\n", input_dir);
            return 1;
        }
        qs_log(1, "[main] 找到 %d 份 PDF\n", n_pdfs);
    }

    if (ensure_dir(cfg.out_dir) != 0) return 1;

    /* 2. 前處理：呼叫 Python helper（或直接用既有 tokens） */
    const char *tokens_path = cfg.tokens_path;
    static char tokbuf[1024];
    if (!tokens_path) {
        snprintf(tokbuf, sizeof(tokbuf), "%s/tokens.jsonl", cfg.out_dir);
        tokens_path = tokbuf;

        /* 寫 manifest（docid<TAB>path） */
        static char manbuf[1024];
        snprintf(manbuf, sizeof(manbuf), "%s/manifest.txt", cfg.out_dir);
        FILE *mf = fopen(manbuf, "wb");
        if (!mf) { qs_log(1, "[main] 無法寫入 %s\n", manbuf); return 1; }
        for (int i = 0; i < n_pdfs; i++) {
            char *docid = basename_noext(pdfs[i]);
            /* docid 去重 */
            for (int j = 0; j < i; j++) {
                char *prev = basename_noext(pdfs[j]);
                if (strcmp(prev, docid) == 0) {
                    char *tmp = docid;
                    docid = (char *)malloc(strlen(docid) + 16);
                    sprintf(docid, "%s_%d", tmp, i + 1);
                    free(tmp);
                }
                free(prev);
            }
            /* 先組出完整路徑再寫入 */
            char fullpath[1024];
            snprintf(fullpath, sizeof(fullpath), "%s%c%s",
                     input_dir, QS_SEP, pdfs[i]);
            fprintf(mf, "%s\t%s\n", docid, fullpath);
            free(docid);
        }
        fclose(mf);

        putenv("PYTHONIOENCODING=utf-8");
        char cmd[4096];
        /* 注意：cmd /c 對「開頭即引號且含多組引號」的指令解析有陷阱，
         * 必須以 cmd /c ""<command>"" 形式整體包覆，才能正確執行含空格路徑 */
        snprintf(cmd, sizeof(cmd),
                 "cmd /c \"\"%s\" \"%s\" extract --manifest \"%s\" --out \"%s\"\"",
                 cfg.python, cfg.helper, manbuf, tokens_path);
        qs_log(1, "[main] 執行前處理：%s\n", cmd);
        int rc = system(cmd);
        if (rc != 0) {
            qs_log(1, "[main] 前處理失敗（rc=%d）。請確認已安裝 "
                     "pypdf 與 jieba，或用 --tokens 指定既有 JSONL。\n", rc);
            return 1;
        }
    }

    /* 3. 解析 JSONL */
    int n_docs = 0;
    Doc *docs = qs_parse_jsonl(tokens_path, &n_docs);
    if (!docs || n_docs == 0) {
        qs_log(1, "[main] 沒有可用的文件資料\n");
        if (docs) qs_docs_free(docs, n_docs);
        return 1;
    }

    /* 4. 建圖 */
    Graph g;
    graph_init(&g);
    graph_build(&g, docs, n_docs, cfg.cooc_max_terms);

    /* 5. 內化學習 */
    internalize(&g, docs, n_docs, cfg.icfg);
    graph_rebuild_label_map(&g);

    /* 6. 分析 */
    analyze_pagerank(&g, cfg.pagerank_damp, cfg.pagerank_iter, 1e-6);
    analyze_cluster(&g);

    /* 7. 摘要 */
    char *summary = summarize_text(&g, docs, n_docs);

    /* 8. 持久化 */
    int prev_runs = store_run_count(cfg.db_path);
    int run_version = prev_runs + 1;
    if (store_save_graph(cfg.db_path, &g, docs, n_docs, summary,
                         run_version) != 0) {
        qs_log(1, "[main] 資料庫寫入失敗（仍繼續匯出）\n");
    }
    store_close();

    /* 9. 匯出 */
    char json_path[1024], html_path[1024];
    snprintf(json_path, sizeof(json_path), "%s/knowledge_graph.json",
             cfg.out_dir);
    snprintf(html_path, sizeof(html_path), "%s/graph.html", cfg.out_dir);
    export_json(&g, docs, n_docs, summary, json_path);
    export_html(&g, html_path, "QuickSurvey 知識圖譜");

    /* 10. 報告 */
    printf("\n%s\n", summary);
    printf("輸出檔案：\n");
    printf("  結構化資料：%s\n", json_path);
    printf("  互動圖譜　：%s\n", html_path);
    printf("  資料庫　　：%s（第 %d 次執行）\n", cfg.db_path, run_version);

    free(summary);
    qs_docs_free(docs, n_docs);
    graph_free(&g);
    for (int i = 0; i < n_pdfs; i++) free(pdfs[i]);
    free(pdfs);
    return 0;
}