CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c11 -Wall -Wextra -Wno-unused-parameter
PREFIX  ?= /usr/local

UNAME := $(shell uname -s)
NCURSES_CFLAGS := $(shell pkg-config --cflags ncursesw 2>/dev/null)
NCURSES_LIBS   := $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw)

LIBS = $(NCURSES_LIBS) -lm
ifeq ($(UNAME),Linux)
  LIBS += -lutil
endif

SRC = src/main.c src/vt.c src/art.c src/glados.c src/fetch.c
OBJ = $(SRC:.c=.o)

aperture: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LIBS) $(LDFLAGS)

src/%.o: src/%.c src/vt.h src/art.h src/glados.h src/fetch.h
	$(CC) $(CFLAGS) $(NCURSES_CFLAGS) -c -o $@ $<

install: aperture
	install -Dm755 aperture $(DESTDIR)$(PREFIX)/bin/aperture

# ---- optional: chatglad, a local AI to talk to (make chat) --------------------
# Downloads llama.cpp (pinned release) and a ~1.1 GB model, then builds
# chatglad. Nothing here runs unless you ask for it.

LLAMA_TAG   ?= b13122
LLAMA_REPO  ?= https://github.com/ggml-org/llama.cpp
LLAMA_DIR    = third_party/llama.cpp
LLAMA_BUILD  = $(LLAMA_DIR)/build
LLAMA_LIBS   = $(LLAMA_BUILD)/src/libllama.a $(LLAMA_BUILD)/ggml/src/libggml.a \
               $(LLAMA_BUILD)/ggml/src/libggml-cpu.a $(LLAMA_BUILD)/ggml/src/libggml-base.a

MODEL_URL    ?= https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/qwen2.5-1.5b-instruct-q4_k_m.gguf
MODEL_SHA256 ?= 6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e
MODEL        = models/chatglad.gguf

CXX         ?= c++
SHA256      := $(shell command -v sha256sum 2>/dev/null || echo "shasum -a 256")
LLAMA_CMAKE  = -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
               -DLLAMA_BUILD_COMMON=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_TOOLS=OFF \
               -DLLAMA_BUILD_EXAMPLES=OFF -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_APP=OFF \
               -DLLAMA_BUILD_UI=OFF -DLLAMA_BUILD_HTML=OFF -DLLAMA_OPENSSL=OFF \
               -DGGML_OPENMP=OFF -DGGML_NATIVE=ON
ifeq ($(UNAME),Darwin)
  LLAMA_CMAKE += -DGGML_METAL=OFF -DGGML_BLAS=OFF -DGGML_ACCELERATE=OFF
endif

chat: aperture chatglad $(MODEL)
	@echo "chatglad is ready: start ./aperture and type chatglad"

$(LLAMA_DIR)/CMakeLists.txt:
	git clone --depth 1 --branch $(LLAMA_TAG) $(LLAMA_REPO) $(LLAMA_DIR)

# one rule builds all four libraries; libllama.a stands for the set
$(LLAMA_BUILD)/src/libllama.a: $(LLAMA_DIR)/CMakeLists.txt
	cmake -S $(LLAMA_DIR) -B $(LLAMA_BUILD) $(LLAMA_CMAKE)
	cmake --build $(LLAMA_BUILD) --target llama -j

src/chatglad.o: src/chatglad.c src/knowledge.h src/fetch.h $(LLAMA_BUILD)/src/libllama.a
	$(CC) $(CFLAGS) -I$(LLAMA_DIR)/include -I$(LLAMA_DIR)/ggml/include -c -o $@ $<

chatglad: src/chatglad.o src/fetch.o src/art.o $(LLAMA_BUILD)/src/libllama.a
	$(CXX) -o $@ src/chatglad.o src/fetch.o src/art.o $(LLAMA_LIBS) -lm -lpthread $(LDFLAGS)

$(MODEL):
	mkdir -p models
	curl -L --fail --progress-bar -o $@.part $(MODEL_URL)
	@echo "$(MODEL_SHA256)  $@.part" | $(SHA256) -c - || { echo "model download is corrupt, removing it"; rm -f $@.part; exit 1; }
	mv $@.part $@

install-chat: chat install
	install -Dm755 chatglad $(DESTDIR)$(PREFIX)/bin/chatglad
	install -Dm644 $(MODEL) $(DESTDIR)$(PREFIX)/share/aperture/chatglad.gguf

clean:
	rm -f aperture chatglad $(OBJ) src/chatglad.o

# removes the downloaded llama.cpp and model as well
distclean: clean
	rm -rf third_party models

.PHONY: install chat install-chat clean distclean
