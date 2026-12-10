/* store.c - SQLite 持久化：runs / nodes / edges / docs 四張表 */
#include "qs.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static sqlite3 *g_db = NULL;

static const char *SCHEMA =
    "CREATE TABLE IF NOT EXISTS runs("
    "  run_id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  version INTEGER, created_at TEXT,"
    "  n_docs INTEGER, n_nodes INTEGER, n_edges INTEGER, summary TEXT);"
    "CREATE TABLE IF NOT EXISTS nodes("
    "  run_id INTEGER, node_id INTEGER, label TEXT, lang INTEGER,"
    "  weight REAL, pagerank REAL, cluster INTEGER, alive INTEGER,"
    "  PRIMARY KEY(run_id, node_id));"
    "CREATE TABLE IF NOT EXISTS edges("
    "  run_id INTEGER, src INTEGER, dst INTEGER, w REAL);"
    "CREATE TABLE IF NOT EXISTS docs("
    "  run_id INTEGER, doc_idx INTEGER, doc_id TEXT, path TEXT,"
    "  n_pages INTEGER, error TEXT, PRIMARY KEY(run_id, doc_idx));";

int store_open(const char *db_path) {
    if (g_db) return 0;
    int rc = sqlite3_open(db_path, &g_db);
    if (rc != SQLITE_OK) {
        qs_log(1, "[store] 無法開啟資料庫 %s: %s\n",
               db_path, g_db ? sqlite3_errmsg(g_db) : "?");
        if (g_db) { sqlite3_close(g_db); g_db = NULL; }
        return -1;
    }
    char *err = NULL;
    rc = sqlite3_exec(g_db, SCHEMA, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        qs_log(1, "[store] 建表失敗: %s\n", err ? err : "?");
        sqlite3_free(err);
        sqlite3_close(g_db); g_db = NULL;
        return -1;
    }
    return 0;
}

void store_close(void) {
    if (g_db) { sqlite3_close(g_db); g_db = NULL; }
}

int store_save_graph(const char *db_path, Graph *g, Doc *docs, int n_docs,
                     const char *summary, int run_version) {
    int need_open = 0;
    if (!g_db) {
        if (store_open(db_path) != 0) return -1;
        need_open = 1;
    }
    sqlite3 *db = g_db;
    sqlite3_exec(db, "BEGIN TRANSACTION;", NULL, NULL, NULL);

    /* run 元資料 */
    sqlite3_stmt *st = NULL;
    time_t now = time(NULL);
    char tbuf[64];
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", localtime(&now));
    int run_id = 0;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO runs(version,created_at,n_docs,n_nodes,n_edges,summary)"
            " VALUES(?,?,?,?,?,?);", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, run_version);
        sqlite3_bind_text(st, 2, tbuf, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 3, n_docs);
        sqlite3_bind_int(st, 4, g->n_nodes);
        sqlite3_bind_int(st, 5, g->n_edges);
        sqlite3_bind_text(st, 6, summary ? summary : "", -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_DONE) run_id = (int)sqlite3_last_insert_rowid(db);
        else qs_log(1, "[store] 寫入 runs 失敗\n");
        sqlite3_finalize(st);
    }
    if (run_id == 0) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        if (need_open) store_close();
        return -1;
    }

    /* nodes */
    if (sqlite3_prepare_v2(db,
            "INSERT INTO nodes(run_id,node_id,label,lang,weight,pagerank,"
            "cluster,alive) VALUES(?,?,?,?,?,?,?,?);", -1, &st, NULL) == SQLITE_OK) {
        for (int i = 0; i < g->n_nodes; i++) {
            Node *n = &g->nodes[i];
            sqlite3_reset(st);
            sqlite3_bind_int(st, 1, run_id);
            sqlite3_bind_int(st, 2, n->id);
            sqlite3_bind_text(st, 3, n->label ? n->label : "", -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 4, n->lang);
            sqlite3_bind_double(st, 5, n->weight);
            sqlite3_bind_double(st, 6, n->pagerank);
            sqlite3_bind_int(st, 7, n->cluster);
            sqlite3_bind_int(st, 8, n->alive);
            sqlite3_step(st);
        }
        sqlite3_finalize(st);
    }

    /* edges */
    if (sqlite3_prepare_v2(db,
            "INSERT INTO edges(run_id,src,dst,w) VALUES(?,?,?,?);",
            -1, &st, NULL) == SQLITE_OK) {
        for (int i = 0; i < g->n_edges; i++) {
            sqlite3_reset(st);
            sqlite3_bind_int(st, 1, run_id);
            sqlite3_bind_int(st, 2, g->edges[i].src);
            sqlite3_bind_int(st, 3, g->edges[i].dst);
            sqlite3_bind_double(st, 4, g->edges[i].w);
            sqlite3_step(st);
        }
        sqlite3_finalize(st);
    }

    /* docs */
    if (sqlite3_prepare_v2(db,
            "INSERT INTO docs(run_id,doc_idx,doc_id,path,n_pages,error)"
            " VALUES(?,?,?,?,?,?);", -1, &st, NULL) == SQLITE_OK) {
        for (int i = 0; i < n_docs; i++) {
            sqlite3_reset(st);
            sqlite3_bind_int(st, 1, run_id);
            sqlite3_bind_int(st, 2, i);
            sqlite3_bind_text(st, 3, docs[i].id, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 4, docs[i].path, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 5, docs[i].n_pages);
            sqlite3_bind_text(st, 6, docs[i].error ? docs[i].error : "",
                              -1, SQLITE_TRANSIENT);
            sqlite3_step(st);
        }
        sqlite3_finalize(st);
    }

    sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL);
    qs_log(1, "[store] 已寫入 run #%d（version=%d）至 %s\n",
           run_id, run_version, db_path);
    if (need_open) store_close();
    return 0;
}

int store_run_count(const char *db_path) {
    sqlite3 *db = NULL;
    if (sqlite3_open(db_path, &db) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0; /* 資料庫尚不存在視為 0 次 */
    }
    int count = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM runs;", -1, &st, NULL)
        == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) count = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return count;
}