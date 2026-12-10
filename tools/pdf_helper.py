#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
QuickSurvey PDF 前處理輔助工具（Python 輔助層，C 核心負責知識圖譜／內化／摘要）。

職責（僅「輸入前處理」，不做任何圖譜智慧）：
  1. 用 pypdf 從 PDF 抽取各頁文字（保留文字層）。
  2. 中文以 jieba 斷詞；英文以小寫＋去停用詞＋輕量詞幹正規化。
  3. 切分句子（供 C 的抽取式摘要使用）。
  4. 以 JSONL 輸出，每行一份文件，讓 C 組態知識圖譜。

用法：
  python pdf_helper.py extract --manifest <manifest.txt> --out <out.jsonl>
  python pdf_helper.py selftest

manifest.txt 格式（每行一份文件，以 TAB 分隔）：
  <docid>\t<pdf 絕對路徑>

輸出 JSONL（每行一份文件）：
  {"id":"doc1","path":"...","n_pages":2,
   "pages":[{"p":1,"tokens":["知識","圖譜"],"sentences":["知識圖譜。"]}, ...]}
  失敗時：{"id":"doc1","path":"...","error":"...","pages":[]}
"""
import sys
import os
import json
import re
import argparse

# 確保 stdout／檔案皆為 UTF-8（Windows 主控台預設可能是 cp950/cp936）
try:
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
except Exception:
    pass

# ---- 英文停用詞（精簡版，可自行擴充）----
EN_STOPWORDS = {
    "the", "a", "an", "and", "or", "but", "if", "of", "to", "in", "on", "for",
    "with", "at", "by", "from", "as", "is", "are", "was", "were", "be", "been",
    "being", "this", "that", "these", "those", "it", "its", "we", "our", "you",
    "your", "they", "their", "he", "she", "his", "her", "i", "my", "not", "no",
    "can", "could", "should", "would", "will", "shall", "may", "might", "must",
    "have", "has", "had", "do", "does", "did", "so", "such", "than", "then",
    "there", "here", "when", "where", "why", "how", "all", "any", "each", "some",
    "more", "most", "other", "which", "who", "whom", "what", "also", "into",
    "about", "over", "under", "between", "among", "up", "down", "out", "off",
    "while", "during", "after", "before", "above", "below", "because", "while",
}

# 中文停用詞（極精簡，只濾最高頻虛詞）
ZH_STOPWORDS = {
    "的", "了", "和", "與", "或", "是", "在", "有", "這", "那", "也", "都",
    "就", "而", "及", "等", "各", "個", "之", "其", "一", "不", "人", "被",
    "把", "他", "她", "它", "們", "於", "對", "從", "到", "為", "以", "且",
    "但", "因", "果", "已", "經", "會", "能", "可", "讓", "使", "更", "最",
}

# CJK 統一漢字範圍（含扩展 A）
CJK_RE = re.compile(
    r"[\u4e00-\u9fff\u3400-\u4dbf\uf900-\ufaff]"
)
# 英文詞（含數字、連字號）
EN_WORD_RE = re.compile(r"[A-Za-z][A-Za-z'\-]+|\d+")
# 句子切分（中英標點）
SENT_SPLIT_RE = re.compile(r"(?<=[。！？；\.!\?;])\s*")


def is_cjk(ch):
    return bool(CJK_RE.match(ch))


def light_stem(word):
    """極簡英文詞幹：去掉常見屈折後綴。僅作正規化，不追求 Porter 精確度。"""
    w = word
    for suf in ("ization", "isation"):
        if w.endswith(suf) and len(w) > len(suf) + 2:
            return w[: -len(suf)] + "ize"
    if w.endswith("ies") and len(w) > 4:
        return w[:-3] + "y"
    if w.endswith("ses") or w.endswith("xes") or w.endswith("zes"):
        return w[:-2]
    if w.endswith("ing") and len(w) > 5:
        base = w[:-3]
        # 雙寫尾音還原（running -> run）
        if len(base) >= 3 and base[-1] == base[-2]:
            base = base[:-1]
        return base
    if w.endswith("ed") and len(w) > 4:
        base = w[:-2]
        if base and base[-1] == base[-2]:
            base = base[:-1]
        return base
    if w.endswith("s") and not w.endswith("ss") and len(w) > 3:
        return w[:-1]
    return w


def tokenize_mixed(text, jieba_mod=None):
    """混合中英斷詞：CJK 連續字用 jieba，其餘用英文正規化。回傳 token 字串清單。"""
    tokens = []
    n = len(text)
    i = 0
    while i < n:
        ch = text[i]
        if is_cjk(ch):
            # 收集一段連續 CJK（含中文標點以外的漢字）
            j = i
            run = []
            while j < n and is_cjk(text[j]):
                run.append(text[j])
                j += 1
            run_str = "".join(run)
            if jieba_mod is not None:
                for tok in jieba_mod.cut(run_str):
                    tok = tok.strip()
                    if tok and tok not in ZH_STOPWORDS and not is_cjk_stop(tok):
                        tokens.append(tok)
            else:
                # fallback：unigram/bigram，避免完全失去中文
                for k in range(len(run_str)):
                    tokens.append(run_str[k])
                for k in range(len(run_str) - 1):
                    tokens.append(run_str[k:k + 2])
            i = j
        else:
            # 非 CJK：嘗試匹配英文詞／數字
            m = EN_WORD_RE.match(text, i)
            if m:
                word = m.group(0)
                lw = word.lower()
                if lw not in EN_STOPWORDS and len(lw) >= 2:
                    tokens.append(light_stem(lw))
                i = m.end()
            else:
                i += 1
    return tokens


def is_cjk_stop(tok):
    # 過濩純標點／空白
    return all((not is_cjk(c)) for c in tok) if tok else True


def split_sentences(page_text):
    """切分句子，回傳非空句子清單（保留原始標點）。"""
    parts = SENT_SPLIT_RE.split(page_text)
    out = []
    for p in parts:
        s = p.strip()
        # 去掉僅由標點／空白組成的「句子」
        if s and re.search(r"[\w\u4e00-\u9fff]", s):
            out.append(s)
    return out


def extract_document(pdf_path):
    """抽取單一 PDF，回傳文件 dict。失敗時回傳含 error 的 dict。"""
    from pypdf import PdfReader
    try:
        jieba_mod = None
        try:
            import jieba
            jieba.setLogLevel(60)  # 關閉 jieba 的初始化日誌
            jieba_mod = jieba
        except Exception:
            jieba_mod = None

        reader = PdfReader(pdf_path)
        n_pages = len(reader.pages)
        pages = []
        for idx, page in enumerate(reader.pages):
            try:
                text = page.extract_text() or ""
            except Exception as e:
                text = ""
            text = text.strip()
            tokens = tokenize_mixed(text, jieba_mod) if text else []
            sentences = split_sentences(text) if text else []
            pages.append({"p": idx + 1, "tokens": tokens, "sentences": sentences})
        return {
            "id": os.path.basename(pdf_path),
            "path": pdf_path,
            "n_pages": n_pages,
            "pages": pages,
        }
    except Exception as e:
        return {
            "id": os.path.basename(pdf_path),
            "path": pdf_path,
            "error": "%s: %s" % (type(e).__name__, e),
            "n_pages": 0,
            "pages": [],
        }


def cmd_extract(args):
    # 讀 manifest（utf-8-sig 可容錯 PowerShell 寫入的 BOM）
    docs = []
    with open(args.manifest, "r", encoding="utf-8-sig") as f:
        for line in f:
            line = line.rstrip("\n").rstrip("\r")
            if not line.strip():
                continue
            if "\t" in line:
                docid, path = line.split("\t", 1)
            else:
                parts = line.split(None, 1)
                if len(parts) != 2:
                    continue
                docid, path = parts
            docs.append((docid.strip(), path.strip()))

    # jieba 只需初始化一次（常駐於本次批次）
    jieba_mod = None
    try:
        import jieba
        jieba.setLogLevel(60)
        jieba_mod = jieba
    except Exception:
        sys.stderr.write("[pdf_helper] 警告：jieba 不可用，中文將退化為 n-gram。\n")

    out_f = open(args.out, "w", encoding="utf-8")
    for docid, path in docs:
        rec = extract_document(path)
        rec["id"] = docid  # 以 manifest 的 docid 為準
        # 若 jieba 未在 extract 內部生效，此處保證一致性（已在 extract 內處理）
        out_f.write(json.dumps(rec, ensure_ascii=False) + "\n")
    out_f.close()
    sys.stderr.write("[pdf_helper] 完成 %d 份文件 -> %s\n" % (len(docs), args.out))


def cmd_selftest(args):
    print("python:", sys.version.split()[0])
    try:
        import pypdf
        print("pypdf:", pypdf.__version__)
    except Exception as e:
        print("pypdf: MISSING (%s)" % e)
    try:
        import jieba
        toks = list(jieba.cut("知識圖譜與內化學習"))
        print("jieba: OK ->", "/".join(toks))
    except Exception as e:
        print("jieba: MISSING (%s)" % e)
    # 混合斷詞 smoke
    sample = "知識圖譜 Knowledge Graph 與內化 learning algorithm"
    print("mixed tokens:", tokenize_mixed(sample))
    print("sentences:", split_sentences("這是第一句。This is sentence two. 第三句！"))


def main():
    ap = argparse.ArgumentParser(description="QuickSurvey PDF 前處理輔助工具")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_ext = sub.add_parser("extract", help="批次抽取 PDF 並斷詞")
    p_ext.add_argument("--manifest", required=True, help="文件清單（docid<TAB>path）")
    p_ext.add_argument("--out", required=True, help="輸出 JSONL 路徑")
    p_ext.set_defaults(func=cmd_extract)

    p_st = sub.add_parser("selftest", help="檢查依賴與斷詞")
    p_st.set_defaults(func=cmd_selftest)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()