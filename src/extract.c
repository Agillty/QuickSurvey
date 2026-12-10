/* extract.c - 解析 pdf_helper.py 輸出的 JSONL 成內存 Doc 阵列 */
#include "qs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void page_add_token(PageTok *pg, const char *tok) {
    if (pg->n_tokens == pg->cap_tokens) {
        pg->cap_tokens = pg->cap_tokens ? pg->cap_tokens * 2 : 32;
        pg->tokens = (char **)realloc(pg->tokens, pg->cap_tokens * sizeof(char *));
    }
    pg->tokens[pg->n_tokens++] = qs_strdup(tok);
}

static void page_add_sentence(PageTok *pg, const char *s) {
    if (pg->n_sentences == pg->cap_sentences) {
        pg->cap_sentences = pg->cap_sentences ? pg->cap_sentences * 2 : 16;
        pg->sentences = (char **)realloc(pg->sentences,
                                         pg->cap_sentences * sizeof(char *));
    }
    pg->sentences[pg->n_sentences++] = qs_strdup(s);
}

static void page_free(PageTok *pg) {
    for (int i = 0; i < pg->n_tokens; i++) free(pg->tokens[i]);
    free(pg->tokens);
    for (int i = 0; i < pg->n_sentences; i++) free(pg->sentences[i]);
    free(pg->sentences);
    pg->tokens = NULL; pg->n_tokens = pg->cap_tokens = 0;
    pg->sentences = NULL; pg->n_sentences = pg->cap_sentences = 0;
}

void qs_docs_free(Doc *docs, int n) {
    if (!docs) return;
    for (int i = 0; i < n; i++) {
        free(docs[i].id);
        free(docs[i].path);
        free(docs[i].error);
        for (int p = 0; p < docs[i].n_pages; p++) page_free(&docs[i].pages[p]);
        free(docs[i].pages);
    }
    free(docs);
}

Doc *qs_parse_jsonl(const char *jsonl_path, int *out_n) {
    *out_n = 0;
    size_t flen = 0;
    char *buf = qs_read_file(jsonl_path, &flen);
    if (!buf) {
        qs_log(1, "[extract] 無法讀取 %s\n", jsonl_path);
        return NULL;
    }

    /* 先數行數（每行一份文件）以預分配 */
    int lines = 1;
    for (size_t i = 0; i < flen; i++)
        if (buf[i] == '\n') lines++;

    Doc *docs = (Doc *)calloc((size_t)lines, sizeof(Doc));
    if (!docs) { free(buf); return NULL; }

    int di = 0;
    char *line = buf;
    while (line && di < lines) {
        /* 取到行尾 */
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        /* 跳過空行 */
        if (*line != '\0') {
            Json *j = json_parse(line);
            if (j) {
                Doc *d = &docs[di];
                const char *id = json_as_str(json_obj_get(j, "id"));
                const char *path = json_as_str(json_obj_get(j, "path"));
                const char *err = json_as_str(json_obj_get(j, "error"));
                d->id = id ? qs_strdup(id) : qs_strdup("");
                d->path = path ? qs_strdup(path) : qs_strdup("");
                d->error = err ? qs_strdup(err) : NULL;

                Json *pages = json_obj_get(j, "pages");
                int np = json_n_items(pages);
                if (np > 0) {
                    d->pages = (PageTok *)calloc((size_t)np, sizeof(PageTok));
                    d->n_pages = np;
                    for (int p = 0; p < np; p++) {
                        Json *pg = json_item(pages, p);
                        Json *toks = json_obj_get(pg, "tokens");
                        int nt = json_n_items(toks);
                        for (int t = 0; t < nt; t++) {
                            const char *tok = json_as_str(json_item(toks, t));
                            if (tok && *tok) page_add_token(&d->pages[p], tok);
                        }
                        Json *sents = json_obj_get(pg, "sentences");
                        int ns = json_n_items(sents);
                        for (int s = 0; s < ns; s++) {
                            const char *sen = json_as_str(json_item(sents, s));
                            if (sen && *sen) page_add_sentence(&d->pages[p], sen);
                        }
                    }
                }
                json_free(j);
                di++;
            }
        }
        if (!nl) break;
        line = nl + 1;
    }

    free(buf);
    *out_n = di;
    qs_log(1, "[extract] 解析 %d 份文件\n", di);
    return docs;
}