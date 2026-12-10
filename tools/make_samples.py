#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
產生含中英混合內容的測試 PDF（供 QuickSurvey 端到端測試）。
使用 reportlab 內建 CID 字體 STSong-Light（可被 pypdf 正確抽取文字層）。
輸出到 data/samples/。
"""
import os
import sys

try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

from reportlab.lib.pagesizes import A4
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.cidfonts import UnicodeCIDFont

OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data", "samples")

# 三份主題相關文檔，刻意重複關鍵術語並埋入單複數／詞形變體
DOCS = {
    "sample_kg": {
        "title": "知識圖譜技術綜述",
        "lines": [
            "知識圖譜以圖結構儲存知識，節點代表實體，邊代表關係。",
            "Knowledge Graph stores knowledge as a graph, where nodes represent entities and edges represent relations.",
            "建構知識圖譜需要實體抽認與實體對齊，以解決同名異體與異名同體的問題。",
            "Entity resolution merges duplicate entities and improves the quality of the knowledge graph.",
            "知識圖譜廣泛應用於搜尋引擎、推薦系統與問答系統。",
        ],
    },
    "sample_internalize": {
        "title": "內化學習與去重剪枝",
        "lines": [
            "內化學習強調從經驗中合併重複資訊，並剪枝低價值資料以降低雜訊。",
            "Internalization merges duplicate nodes and prunes low-value nodes over time.",
            "去重與剪枝是知識圖譜維護的核心技術，能提升圖譜的精準度。",
            "Deduplication and pruning reduce noise and improve graph precision.",
            "重複實體會浪費儲存並干擾摘要，因此需要 entity resolution 加以合併。",
        ],
    },
    "summarize": {
        "title": "自動摘要方法",
        "lines": [
            "自動摘要可分為抽取式與生成式兩類。Extractive summarization selects important sentences from the document.",
            "抽取式摘要依賴關鍵詞與句子計分，選出最具代表性的句子組成摘要。",
            "知識圖譜的中心度指標可協助識別摘要所需的關鍵概念。",
            "Centrality measures such as PageRank identify the most important concepts in a graph.",
            "摘要品質評估常使用 ROUGE 等指標衡量與參考摘要的重疊程度。",
        ],
    },
}


def make_pdf(doc_id, meta):
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, doc_id + ".pdf")
    pdfmetrics.registerFont(UnicodeCIDFont("STSong-Light"))
    c = canvas.Canvas(path, pagesize=A4)
    y = 780
    c.setFont("STSong-Light", 18)
    c.drawString(60, y, meta["title"])
    y -= 40
    c.setFont("STSong-Light", 12)
    for line in meta["lines"]:
        # 簡單折行（每行最多約 40 個字符寬度，粗略處理）
        c.drawString(60, y, line)
        y -= 24
        if y < 60:
            c.showPage()
            y = 780
            c.setFont("STSong-Light", 12)
    c.showPage()
    c.save()
    return path


def main():
    for doc_id, meta in DOCS.items():
        p = make_pdf(doc_id, meta)
        print("created:", p)


if __name__ == "__main__":
    main()