# QuickSurvey - PDF 知識圖譜與內化學習工具
# 建置：mingw32-make（Windows / TDM-GCC）或 make
#
# 需求：gcc（C11）、Python 3（僅前處理用）、pypdf、jieba（可選）

# GNU make 內建 CC=cc，需在 Windows 上明確指向 gcc
ifeq ($(origin CC),default)
CC := gcc
endif

# Windows（cmd.exe）不支援 mkdir -p，需依平台選擇建立目錄指令
ifeq ($(OS),Windows_NT)
MKDIR := if not exist "$(BUILD)" mkdir "$(BUILD)"
else
MKDIR := mkdir -p "$(BUILD)"
endif
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter \
           -D_WIN32_WINNT=0x0600 -Isrc -Ithird_party/sqlite3
LDFLAGS ?=
LDLIBS  ?= -lm

BUILD   := build
BIN     := quicksurvey.exe

SRC     := src/util.c src/extract.c src/graph.c src/internalize.c \
           src/summarize.c src/store.c src/export.c src/main.c
OBJ     := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC)) $(BUILD)/sqlite3.o

.PHONY: all clean run selftest

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(BUILD)/%.o: src/%.c src/qs.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/sqlite3.o: third_party/sqlite3/sqlite3.c \
        third_party/sqlite3/sqlite3.h | $(BUILD)
	$(CC) $(CFLAGS) -w -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

# 對 data/samples 跑完整管線（需已安裝 pypdf/jieba）
run: $(BIN)
	$(BIN) -o out data/samples

# Python 前處理自我測試
selftest:
	set PYTHONIOENCODING=utf-8 && python tools/pdf_helper.py selftest

clean:
	rm -rf $(BUILD) $(BIN)
