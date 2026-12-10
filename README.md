# QuickSurvey

PDF 知識圖譜與「內化學習」分析工具。核心以 **C（C11）** 撰寫，僅前處理（PDF 文字抽取與斷詞）使用小型 Python 輔助腳本。所有輸出（摘要、JSON、圖譜）皆為**繁體中文**。

## 功能

- 掃描目錄下所有 PDF（**含子目錄，遞歸遍歷**；中英混合內容皆可）
- 建立概念知識圖譜（TF-IDF 權重 + 共現邊）
- **內化學習**：近似詞合併、弱節點剪枝、權重強化，並隨執行次數累積（SQLite 版本化）
- PageRank 與叢集分析
- 抽取式摘要（核心概念 + 每份文件重點）
- 輸出：
  - `knowledge_graph.json`：結構化資料
  - `graph.html`：Cytoscape.js 互動式圖譜（開瀏覽器即可）
  - `quick_survey.db`：SQLite 資料庫（跨執行比對與累積）

## 需求

- GCC（C11）與 GNU make（Windows 上為 `mingw32-make`）
- Python 3 + `pypdf`、`jieba`（僅前處理需要；亦可繞過，見下文）
- SQLite 已內嵌於 `third_party/sqlite3/`（public domain），無需另裝

## 建置

```sh
mingw32-make            # 或 make
mingw32-make selftest   # 驗證 Python 前處理環境
```

## 快速開始（精靈模式）

**直接雙擊 `quicksurvey.exe`**（或下指令時不帶任何參數）即進入精靈模式：

1. 輸入要掃描的 PDF 目錄（直接按 Enter 使用目前目錄）
2. 輸入 Python 路徑（直接按 Enter 使用預設 `python`）
3. 自動完成：遞歸掃描 → 建圖 → 內化 → 摘要 → 輸出檔案
4. 顯示摘要，並自動以瀏覽器開啟互動式圖譜
5. 可選擇**是否更新圖譜**（更積極的近似詞融合與簡化，存為新版本）

範例：

```
quicksurvey.exe          ← 雙擊或無參數執行，依提示操作即可
```

> 若前處理失敗，請確認已安裝 `pypdf` 與 `jieba`，並在精靈中輸入完整的 Python 路徑（例如 `C:\...\anaconda3\python.exe`）。

## 使用（命令列模式）

```sh
# 完整管線（自動呼叫 Python 前處理）
quicksurvey.exe [選項] <PDF 目錄>

# 範例
quicksurvey.exe -o out --python C:\path\to\python.exe data\samples

# 跳過前處理：直接使用既有 tokens JSONL
quicksurvey.exe -o out --tokens out\tokens.jsonl
```

### 常用選項

| 選項 |說明|
|---|---|
| `-o, --out DIR` | 輸出目錄（預設 `./out`） |
| `--db PATH` | SQLite 路徑 |
| `--tokens PATH` | 使用既有 tokens JSONL，跳過 Python 前處理 |
| `--python PATH` | Python 執行檔（預設 `python`） |
| `--no-merge` / `--merge-threshold X` | 近似詞合併開關／閾值（預設 0.75） |
| `--no-prune` / `--prune-threshold X` | 剪枝開關／權重閾值（預設 1.0） |
| `--no-reinforce` / `--rounds N` | 權重強化開關／輪數（預設 2） |
| `-v` / `-q` | 詳細／靜音日誌 |

## 架構

```
PDF 目錄
  │  tools/pdf_helper.py（Python：pypdf 抽文字 + jieba 斷詞 + 句子切分）
  ▼
tokens.jsonl ──► C 核心
                  ├─ graph.c       建圖（TF-IDF、共現邊）
                  ├─ internalize.c 內化學習（合併、剪枝、強化）
                  ├─ graph.c       PageRank、叢集
                  ├─ summarize.c   抽取式摘要
                  ├─ store.c       SQLite 持久化（版本化）
                  └─ export.c      JSON + graph.html 匯出
```

- C 核心負責所有「大腦」運算；Python 僅做輸入前處理，可取代為任何產生相同 JSONL 格式的工具。
- JSONL 文件格式：`{"id","path","n_pages","pages":[{"p","tokens":[...],"sentences":[...]}]}`

## 測試範例

```sh
python tools/make_samples.py   # 產生 3 份含中英文的測試 PDF 至 data/samples
```

## 授權

- 本專案原始碼：GPL-2.0-or-later（與 SQLite 內嵌原始碼不相衝突，SQLite 為 public domain）
- `graph.html` 使用 Cytoscape.js（MIT，CDN 載入）
