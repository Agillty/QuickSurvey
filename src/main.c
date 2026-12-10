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

#ifdef _WIN32
#include <windows.h>
/* 將主控台設為 UTF-8 代碼頁，避免中文輸出被 cp950 解碼成亂碼 */
static void setup_console_utf8(void) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}
#else
static void setup_console_utf8(void) { }
#endif

static void usage(const char *prog) {
    fprintf(stderr,
        "QuickSurvey - PDF 知識圖譜與內化學習工具\n"
        "用法：%s [選項] <PDF 目錄>\n"
        "（會遞歸掃描目錄下所有子目錄的 *.pdf）\n"
        "不帶任何參數執行（或雙擊 exe）會進入精靈模式：\n"
        "  互動式輸入目錄 → 掃描建圖 → 顯示摘要 → 開啟圖譜，\n"
        "  並可選擇是否更新圖譜（更積極的合併／簡化）。\n"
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

/* 目錄下所有 *.pdf（不區分大小寫，遞歸含子目錄），
 * 傳回相對於 dir 的路徑，依路徑排序 */
#define QS_MAX_DEPTH 32

static int pdf_add(char ***list, int *n, int *cap, const char *rel) {
    if (*n == *cap) {
        *cap *= 2;
        *list = (char **)realloc(*list, (size_t)*cap * sizeof(char *));
    }
    (*list)[(*n)++] = qs_strdup(rel);
    return 0;
}

#ifdef _WIN32
#include <windows.h>
static int pdf_scan_rec(const char *dir, const char *rel,
                        char ***list, int *n, int *cap, int depth) {
    if (depth > QS_MAX_DEPTH) return 0;
    char pattern[1200];
    snprintf(pattern, sizeof(pattern), "%s%c*", dir, QS_SEP);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0; /* 子目錄無法開啟時跳過 */
    do {
        const char *name = fd.cFileName;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        char relbuf[1100], full[1200];
        if (*rel) snprintf(relbuf, sizeof(relbuf), "%s%c%s", rel, QS_SEP, name);
        else      snprintf(relbuf, sizeof(relbuf), "%s", name);
        snprintf(full, sizeof(full), "%s%c%s", dir, QS_SEP, name);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            /* 跳過 junction／符號連結，避免遞歸繞圈 */
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            pdf_scan_rec(full, relbuf, list, n, cap, depth + 1);
        } else {
            size_t len = strlen(name);
            if (len >= 5 && QS_STRICMP(name + len - 4, ".pdf") == 0)
                pdf_add(list, n, cap, relbuf);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 0;
}
static int pdf_dir_exists(const char *dir) {
    DWORD attr = GetFileAttributesA(dir);
    return attr != INVALID_FILE_ATTRIBUTES
        && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}
#else
#include <dirent.h>
static int pdf_scan_rec(const char *dir, const char *rel,
                        char ***list, int *n, int *cap, int depth) {
    if (depth > QS_MAX_DEPTH) return 0;
    DIR *d = opendir(dir);
    if (!d) return 0; /* 子目錄無法開啟時跳過 */
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        char relbuf[1100], full[1200];
        if (*rel) snprintf(relbuf, sizeof(relbuf), "%s%c%s", rel, QS_SEP, name);
        else      snprintf(relbuf, sizeof(relbuf), "%s", name);
        snprintf(full, sizeof(full), "%s%c%s", dir, QS_SEP, name);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            pdf_scan_rec(full, relbuf, list, n, cap, depth + 1);
        } else {
            size_t len = strlen(name);
            if (len >= 5 && QS_STRICMP(name + len - 4, ".pdf") == 0)
                pdf_add(list, n, cap, relbuf);
        }
    }
    closedir(d);
    return 0;
}
static int pdf_dir_exists(const char *dir) {
    struct stat st;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}
#endif

static int scan_pdfs(const char *dir, char ***out, int *out_n) {
    if (!pdf_dir_exists(dir)) {
        qs_log(1, "[main] 無法開啟目錄 %s\n", dir);
        return -1;
    }
    int cap = 16, n = 0;
    char **list = (char **)malloc((size_t)cap * sizeof(char *));
    if (!list) return -1;
    pdf_scan_rec(dir, "", &list, &n, &cap, 0);
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (strcmp(list[i], list[j]) > 0) {
                char *t = list[i]; list[i] = list[j]; list[j] = t;
            }
    *out = list; *out_n = n;
    return 0;
}

static int ensure_dir(const char *path) {
    if (QS_MKDIR(path) == 0 || errno == EEXIST) return 0;
    qs_log(1, "[main] 無法建立目錄 %s（errno=%d）\n", path, errno);
    return -1;
}

/* 由相對路徑產生 docid：分隔符換成 _、去 .pdf 副檔名
 * （例：sub\report.pdf → sub_report，避免子目錄同名檔碰撞） */
static char *docid_from_rel(const char *rel) {
    size_t n = strlen(rel);
    char *r = (char *)malloc(n + 1);
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        char c = rel[i];
        if (c == '\\' || c == '/') c = '_';
        r[k++] = c;
    }
    r[k] = '\0';
    if (k > 4 && QS_STRICMP(r + k - 4, ".pdf") == 0) r[k - 4] = '\0';
    return r;
}

/* docid 去重：若與已用 id 重複，附加序號直到唯一 */
static char *docid_dedup(char *docid, char **used, int n_used) {
    int clash = 0;
    for (int i = 0; i < n_used; i++)
        if (strcmp(used[i], docid) == 0) { clash = 1; break; }
    if (!clash) return docid;
    char *tmp = docid;
    int seq = 2;
    size_t need;
    do {
        need = strlen(tmp) + 16;
        char *next = (char *)malloc(need);
        snprintf(next, need, "%s_%d", tmp, seq++);
        free(tmp);
        tmp = next;
        clash = 0;
        for (int i = 0; i < n_used; i++)
            if (strcmp(used[i], tmp) == 0) { clash = 1; break; }
    } while (clash);
    return tmp;
}

/* ------------------------------------------------------------------ */
/* 精靈模式輔助（無參數執行／雙擊 exe 時使用）                          */
/* ------------------------------------------------------------------ */

/* 讀取一行輸入（去掉行尾換行）；失敗時清空緩衝 */
static void prompt_line(const char *question, char *buf, size_t cap) {
    printf("%s", question);
    fflush(stdout);
    if (!fgets(buf, (int)cap, stdin)) { buf[0] = '\0'; return; }
    buf[strcspn(buf, "\r\n")] = '\0';
}

/* 以系統預設瀏覽器開啟檔案（失敗時不影響主流程） */
#ifdef _WIN32
static void open_in_browser(const char *path) {
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "cmd /c start \"\" \"%s\"", path);
    int rc = system(cmd);
    (void)rc;
}
#else
static void open_in_browser(const char *path) {
    char cmd[1200];
    snprintf(cmd, sizeof(cmd),
             "xdg-open \"%s\" >/dev/null 2>&1 || open \"%s\" >/dev/null 2>&1",
             path, path);
    int rc = system(cmd);
    (void)rc;
}
#endif

/* 精靈「更新圖譜」：在既有圖譜上執行更積極的內化
 * （降低合併閾值、增加強化輪數），重新分析、摘要，
 * 並存為新的 run 版本、重新匯出 */
static int update_graph(Config *cfg, Graph *g, Doc *docs, int n_docs) {
    InternalizeConfig u = cfg->icfg;
    u.merge_similar = 1;
    if (u.merge_threshold > 0.30) u.merge_threshold -= 0.10;
    u.prune = 1;
    u.reinforce = 1;
    u.rounds += 1;
    qs_log(1, "[wizard] 更新圖譜：合併閾值 %.2f、強化輪數 %d\n",
           u.merge_threshold, u.rounds);

    internalize(g, docs, n_docs, u);
    graph_rebuild_label_map(g);
    analyze_pagerank(g, cfg->pagerank_damp, cfg->pagerank_iter, 1e-6);
    analyze_cluster(g);

    char *summary = summarize_text(g, docs, n_docs);
    int prev = store_run_count(cfg->db_path);
    if (store_save_graph(cfg->db_path, g, docs, n_docs, summary,
                         prev + 1) != 0) {
        qs_log(1, "[wizard] 資料庫寫入失敗（仍繼續匯出）\n");
    }
    store_close();

    char json_path[1024], html_path[1024];
    snprintf(json_path, sizeof(json_path), "%s/knowledge_graph.json",
             cfg->out_dir);
    snprintf(html_path, sizeof(html_path), "%s/graph.html", cfg->out_dir);
    export_json(g, docs, n_docs, summary, json_path);
    export_html(g, html_path, "QuickSurvey 知識圖譜", summary);

    printf("\n更新後摘要：\n%s\n", summary);
    printf("圖譜已更新，存為第 %d 次執行（重新整理瀏覽器即可看到新圖）。\n",
           prev + 1);
    free(summary);
    return 0;
}

int main(int argc, char **argv) {
    setup_console_utf8();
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
    int wizard = 0;

    /* 精靈模式：不帶參數（例如雙擊 exe）時互動式引導 */
    static char wiz_dir[1024], wiz_py[1024];
    if (argc == 1) {
        wizard = 1;
        printf("==============================================\n");
        printf("   QuickSurvey PDF 知識圖譜精靈\n");
        printf("==============================================\n");
        strcpy(wiz_dir, ".");
        prompt_line("請輸入要掃描的 PDF 目錄（直接按 Enter 使用目前目錄）：\n> ",
                    wiz_dir, sizeof(wiz_dir));
        if (wiz_dir[0] == '\0') strcpy(wiz_dir, ".");
        prompt_line("請輸入 Python 路徑（直接按 Enter 使用預設 python）：\n> ",
                    wiz_py, sizeof(wiz_py));
        if (wiz_py[0] != '\0') cfg.python = wiz_py;
        input_dir = wiz_dir;
    }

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
        char **used_ids = (char **)calloc((size_t)n_pdfs, sizeof(char *));
        int n_used_ids = 0;
        for (int i = 0; i < n_pdfs; i++) {
            char *docid = docid_from_rel(pdfs[i]);
            docid = docid_dedup(docid, used_ids, n_used_ids);
            used_ids[n_used_ids++] = docid;
            /* 先組出完整路徑再寫入（pdfs[i] 為相對於 input_dir 的路徑） */
            char fullpath[1024];
            snprintf(fullpath, sizeof(fullpath), "%s%c%s",
                     input_dir, QS_SEP, pdfs[i]);
            fprintf(mf, "%s\t%s\n", docid, fullpath);
        }
        fclose(mf);
        for (int i = 0; i < n_used_ids; i++) free(used_ids[i]);
        free(used_ids);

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
                     "pypdf 與 jieba、用 --python 指定完整的 Python 路徑，"
                     "或用 --tokens 指定既有 JSONL。\n", rc);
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
    export_html(&g, html_path, "QuickSurvey 知識圖譜", summary);

    /* 10. 報告 */
    printf("\n%s\n", summary);
    printf("輸出檔案：\n");
    printf("  結構化資料：%s\n", json_path);
    printf("  互動圖譜　：%s\n", html_path);
    printf("  資料庫　　：%s（第 %d 次執行）\n", cfg.db_path, run_version);

    /* 精靈模式：開啟圖譜、提供更新圖譜選項、等待視窗關閉 */
    if (wizard) {
        printf("\n正在以瀏覽器開啟圖譜...\n");
        open_in_browser(html_path);
        char ans[16] = "";
        prompt_line("是否更新圖譜（更積極的融合／簡化）？[y/N]：",
                    ans, sizeof(ans));
        if (ans[0] == 'y' || ans[0] == 'Y')
            update_graph(&cfg, &g, docs, n_docs);
        else
            printf("已跳過圖譜更新。\n");
        printf("\n按 Enter 鍵結束...");
        fflush(stdout);
        getchar();
    }

    free(summary);
    qs_docs_free(docs, n_docs);
    graph_free(&g);
    for (int i = 0; i < n_pdfs; i++) free(pdfs[i]);
    free(pdfs);
    return 0;
}