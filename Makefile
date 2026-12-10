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
# Downloads llama.cpp (pinned release), a model and the offline cppreference
# archive, then builds chatglad. Nothing here runs unless you ask for it.
#
#   make chat            Qwen2.5 1.5B: 1.1 GB download, about 2 GB of RAM
#   make chat BIG=1      Qwen3 4B Instruct 2507: 2.5 GB download, about 3.5 GB of RAM,
#                        much better answers, and it can use the terminal
#   make chat DOCS=0     skip the cppreference download
#   make chat MAX_RAM=6144   memory limit in MB that chatglad never goes past

LLAMA_TAG   ?= b13122
LLAMA_REPO  ?= https://github.com/ggml-org/llama.cpp
LLAMA_DIR    = third_party/llama.cpp
LLAMA_BUILD  = $(LLAMA_DIR)/build
LLAMA_LIBS   = $(LLAMA_BUILD)/src/libllama.a $(LLAMA_BUILD)/ggml/src/libggml.a \
               $(LLAMA_BUILD)/ggml/src/libggml-cpu.a $(LLAMA_BUILD)/ggml/src/libggml-base.a

BIG     ?= 0
DOCS    ?= 1
MAX_RAM ?= 6144

ifneq ($(filter 1 yes true,$(BIG)),)
  MODEL_URL    ?= https://huggingface.co/bartowski/Qwen_Qwen3-4B-Instruct-2507-GGUF/resolve/main/Qwen_Qwen3-4B-Instruct-2507-Q4_K_M.gguf
  MODEL_SHA256 ?= 2fde00ce69dd4899c70d020845e2638353015bba0fdf161b3eb965f2bca4464e
  MODEL         = models/chatglad-big.gguf
else
  MODEL_URL    ?= https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/main/qwen2.5-1.5b-instruct-q4_k_m.gguf
  MODEL_SHA256 ?= 6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e
  MODEL         = models/chatglad.gguf
endif

# offline cppreference (CC-BY-SA 3.0 / GFDL, https://en.cppreference.com), turned into text by refbuild
REF_URL      ?= https://github.com/PeterFeicht/cppreference-doc/releases/download/v20250209/html-book-20250209.tar.xz
REF_SHA256   ?= ac50671a1f52d7f0ab0911d14450eb35e8c2f812edd0e426b2cd1e3d9db91d6f
REF_ARCHIVE   = third_party/cppreference.tar.xz
REFERENCE     = models/reference.txt
ifneq ($(filter 1 yes true,$(DOCS)),)
  CHAT_DOCS   = $(REFERENCE)
endif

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

chat: aperture chatglad $(MODEL) $(CHAT_DOCS)
	@echo "chatglad is ready: start ./aperture and type chatglad"

chat-big:
	$(MAKE) chat BIG=1

$(LLAMA_DIR)/CMakeLists.txt:
	git clone --depth 1 --branch $(LLAMA_TAG) $(LLAMA_REPO) $(LLAMA_DIR)

# one rule builds all four libraries; libllama.a stands for the set
$(LLAMA_BUILD)/src/libllama.a: $(LLAMA_DIR)/CMakeLists.txt
	cmake -S $(LLAMA_DIR) -B $(LLAMA_BUILD) $(LLAMA_CMAKE)
	cmake --build $(LLAMA_BUILD) --target llama -j

src/chatglad.o: src/chatglad.c src/knowledge.h src/fetch.h src/reference.h src/linuxdoc.h src/games.h src/filetools.h src/webtools.h src/attach.h $(LLAMA_BUILD)/src/libllama.a
	$(CC) $(CFLAGS) -DCHATGLAD_MAX_RAM_MB=$(MAX_RAM) -I$(LLAMA_DIR)/include -I$(LLAMA_DIR)/ggml/include -c -o $@ $<

src/reference.o: src/reference.c src/reference.h src/linuxdoc.h
	$(CC) $(CFLAGS) -c -o $@ $<

src/filetools.o: src/filetools.c src/filetools.h
	$(CC) $(CFLAGS) -c -o $@ $<

src/webtools.o: src/webtools.c src/webtools.h
	$(CC) $(CFLAGS) -c -o $@ $<

src/attach.o: src/attach.c src/attach.h
	$(CC) $(CFLAGS) -c -o $@ $<

# the Linux handbook, compiled in as one C string
src/linuxdoc.inc: data/linux-handbook.txt
	sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $< > $@

src/linuxdoc.o: src/linuxdoc.c src/linuxdoc.h src/linuxdoc.inc
	$(CC) $(CFLAGS) -c -o $@ $<

src/games.o: src/games.c src/games.h
	$(CC) $(CFLAGS) -c -o $@ $<

CHAT_LIBS =
ifeq ($(UNAME),Linux)
  CHAT_LIBS += -lutil
endif
CHAT_OBJ = src/chatglad.o src/reference.o src/linuxdoc.o src/games.o src/filetools.o src/webtools.o src/attach.o src/fetch.o src/art.o

chatglad: $(CHAT_OBJ) $(LLAMA_BUILD)/src/libllama.a
	$(CXX) -o $@ $(CHAT_OBJ) $(LLAMA_LIBS) -lm -lpthread $(CHAT_LIBS) $(LDFLAGS)

refbuild: src/refbuild.c
	$(CC) $(CFLAGS) -o $@ $<

$(REF_ARCHIVE):
	mkdir -p third_party
	curl -L --fail --progress-bar -o $@.part $(REF_URL)
	@echo "$(REF_SHA256)  $@.part" | $(SHA256) -c - || { echo "cppreference download is corrupt, removing it"; rm -f $@.part; exit 1; }
	mv $@.part $@

# unpack (about 350 MB), convert to ~17 MB of text, and delete the unpacked copy
$(REFERENCE): $(REF_ARCHIVE) refbuild
	rm -rf third_party/cppreference && mkdir -p third_party/cppreference models
	tar -xJf $(REF_ARCHIVE) -C third_party/cppreference
	./refbuild third_party/cppreference/reference/en $@
	rm -rf third_party/cppreference

$(MODEL):
	mkdir -p models
	curl -L --fail --progress-bar -o $@.part $(MODEL_URL)
	@echo "$(MODEL_SHA256)  $@.part" | $(SHA256) -c - || { echo "model download is corrupt, removing it"; rm -f $@.part; exit 1; }
	mv $@.part $@

install-chat: chat install
	install -Dm755 chatglad $(DESTDIR)$(PREFIX)/bin/chatglad
	install -Dm644 $(MODEL) $(DESTDIR)$(PREFIX)/share/aperture/$(notdir $(MODEL))
	if [ -f $(REFERENCE) ]; then install -Dm644 $(REFERENCE) $(DESTDIR)$(PREFIX)/share/aperture/reference.txt; fi

clean:
	rm -f aperture chatglad refbuild $(OBJ) src/chatglad.o src/reference.o src/filetools.o src/webtools.o src/attach.o src/linuxdoc.o src/linuxdoc.inc src/games.o

# removes the downloaded llama.cpp and model as well
distclean: clean
	rm -rf third_party models

.PHONY: install chat chat-big install-chat clean distclean
