# ---- what to build: make PROFILE=N (or profile=N), N from 0 to 5 --------------
#   0  the aperture terminal only (the same as plain make)
#   1  + her voice (Piper, kristin, 86 MB): ^] s reads her remarks aloud; no AI
#   2  + chatglad, the local AI, with the small model (Qwen2.5 1.5B, 1.1 GB) and the
#      offline C/C++ reference she answers from (cppreference)
#   3  the bigger model instead (Qwen3 4B, 2.4 GB): much better answers, uses the terminal
#   4  + the code core (Qwen2.5 Coder 7B and its fast helper, 5 GB) and a 6.5 GB memory limit
#   5  everything: also the small model (chatglad --small)
# It first lists everything it will build and download, and asks; YES=1 skips the question.
# GPU=vulkan|cuda|rocm and the other options below still apply.
# sudo make install PROFILE=N installs what that profile built (and asks the same way).
PROFILE ?= $(profile)
YES     ?= $(yes)
ifneq ($(PROFILE),)
  ifeq ($(filter 0 1 2 3 4 5,$(PROFILE)),)
    $(error PROFILE must be a number from 0 to 5, not "$(PROFILE)")
  endif
  .DEFAULT_GOAL := profile
endif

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

SRC = src/main.c src/vt.c src/art.c src/glados.c src/fetch.c src/voice.c src/quipnet.c src/lisp.c src/mind.c
OBJ = $(SRC:.c=.o)

aperture: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LIBS) $(LDFLAGS)

src/%.o: src/%.c src/vt.h src/art.h src/glados.h src/fetch.h
	$(CC) $(CFLAGS) $(NCURSES_CFLAGS) -c -o $@ $<

src/main.o src/quipnet.o: src/quipnet.h
src/quipnet.o: src/quipnet_weights.h
src/main.o src/mind.o: src/mind.h
src/lisp.o src/mind.o: src/lisp.h
src/mind.o: src/quipnet.h

# the quip network's weights (src/quipnet_weights.h is kept in git; this retrains it, ~15 s)
quipnet: tools/quipnet-train.c src/quipnet.c src/quipnet.h src/glados.c src/glados.h
	$(CC) -O2 -std=c11 -DQN_NO_WEIGHTS -Isrc -o quipnet-train tools/quipnet-train.c src/quipnet.c src/glados.c -lm
	./quipnet-train src/quipnet_weights.h
	rm -f quipnet-train

# plain make install: the terminal. With PROFILE=N: what that profile built, after asking.
ifeq ($(PROFILE),)
install: aperture
	install -Dm755 aperture $(DESTDIR)$(PREFIX)/bin/aperture
else
install: profile-install
endif

# each level is the one below plus more; PROFILE= stops the inner makes from recursing.
# The plan script lists it all and asks: answering no (status 1) ends here quietly.
P_MAKE = $(MAKE) PROFILE= profile=
# profiles 4 and 5 have everything at once: the code core (about 5.1 GB), its helper (0.8 GB)
# and the voice (0.3 GB) need about 6.2 GB, so they get a 6.5 GB limit unless MAX_RAM= is given
P5_RAM = $(if $(filter command line environment,$(origin MAX_RAM)),$(MAX_RAM),6656)
PLAN = YES="$(YES)" sh scripts/profile.sh
ASK = r=0; $(PLAN) $(1) "$(PROFILE)" "$(VOICE)" "$(PREFIX)" "$(GPU)" || r=$$?; \
	if [ $$r = 1 ]; then exit 0; elif [ $$r != 0 ]; then exit $$r; fi
profile:
	@export MAX_RAM_SHOWN=$(if $(filter 4 5,$(PROFILE)),$(P5_RAM),$(MAX_RAM)); $(call ASK,build); \
	case "$(PROFILE)" in \
	0) $(P_MAKE) aperture ;; \
	1) $(P_MAKE) voice ;; \
	2) $(P_MAKE) chat && $(P_MAKE) voice ;; \
	3) $(P_MAKE) chat BIG=1 && $(P_MAKE) voice ;; \
	4) $(P_MAKE) chat BIG=1 CODER=1 MAX_RAM=$(P5_RAM) && $(P_MAKE) voice ;; \
	5) $(P_MAKE) chat MAX_RAM=$(P5_RAM) && $(P_MAKE) chat BIG=1 CODER=1 MAX_RAM=$(P5_RAM) && \
	   $(P_MAKE) voice ;; \
	esac && echo "profile $(PROFILE) is built: $(if $(filter 0,$(PROFILE)),./aperture,$(if $(filter 1,$(PROFILE)),./aperture then ^] s for her voice,start ./aperture and type chatglad))"

# only what the profile has, even when more is downloaded here
NO_EXTRA = I_MODELS=0 I_CODER=0
profile-install:
	@$(call ASK,install); \
	case "$(PROFILE)" in \
	0) $(P_MAKE) install ;; \
	1) $(P_MAKE) install-voice ;; \
	2) $(P_MAKE) install-chat $(NO_EXTRA) ;; \
	3) $(P_MAKE) install-chat BIG=1 $(NO_EXTRA) ;; \
	4) $(P_MAKE) install-chat BIG=1 CODER=1 I_MODELS=0 MAX_RAM=$(P5_RAM) ;; \
	5) $(P_MAKE) install-chat BIG=1 CODER=1 MAX_RAM=$(P5_RAM) ;; \
	esac

# ---- optional: chatglad, a local AI to talk to (make chat) --------------------
# Downloads llama.cpp (pinned release), a model and the offline cppreference
# archive, then builds chatglad. Nothing here runs unless you ask for it.
#
#   make chat            Qwen2.5 1.5B: 1.1 GB download, about 2 GB of RAM
#   make chat BIG=1      Qwen3 4B Instruct 2507: 2.5 GB download, about 3.5 GB of RAM,
#                        much better answers, and it can use the terminal
#   make chat DOCS=0     skip the cppreference download
#   make chat MAX_RAM=6144   memory limit in MB that chatglad never goes past
#   make chat CODER=1    also Qwen2.5 Coder 7B (4.7 GB, Apache-2.0): chatglad switches to it
#                        for code questions and back for talk (make coder fetches it alone),
#                        plus its 0.5B helper (676 MB) that makes its replies about 1.6x faster
#   make chat GPU=vulkan     also build GPU support: vulkan (most cards; needs the Vulkan
#                        headers, glslc and libvulkan), cuda (NVIDIA, CUDA toolkit) or
#                        rocm (AMD, ROCm/HIP). chatglad --device cpu|gpu|both picks at run time.

LLAMA_TAG   ?= b13122
LLAMA_REPO  ?= https://github.com/ggml-org/llama.cpp
LLAMA_DIR    = third_party/llama.cpp
GPU         ?= 0
ifneq ($(filter-out 0 no off none cpu,$(GPU)),)
  LLAMA_BUILD = $(LLAMA_DIR)/build-$(GPU)
else
  LLAMA_BUILD = $(LLAMA_DIR)/build
endif
LLAMA_LIBS   = $(LLAMA_BUILD)/src/libllama.a $(LLAMA_BUILD)/ggml/src/libggml.a \
               $(LLAMA_BUILD)/ggml/src/libggml-cpu.a
GPU_CMAKE    =
GPU_LIBS     =
ifeq ($(GPU),vulkan)
  GPU_CMAKE  = -DGGML_VULKAN=ON
  LLAMA_LIBS += $(LLAMA_BUILD)/ggml/src/ggml-vulkan/libggml-vulkan.a
  GPU_LIBS   = -lvulkan
endif
ifeq ($(GPU),cuda)
  CUDA_PATH ?= /usr/local/cuda
  GPU_CMAKE  = -DGGML_CUDA=ON
  LLAMA_LIBS += $(LLAMA_BUILD)/ggml/src/ggml-cuda/libggml-cuda.a
  GPU_LIBS   = -L$(CUDA_PATH)/lib64 -L$(CUDA_PATH)/lib64/stubs -lcudart -lcublas -lcublasLt -lcuda
endif
ifneq ($(filter rocm hip,$(GPU)),)
  ROCM_PATH ?= /opt/rocm
  GPU_CMAKE  = -DGGML_HIP=ON -DCMAKE_C_COMPILER=$(ROCM_PATH)/llvm/bin/clang -DCMAKE_CXX_COMPILER=$(ROCM_PATH)/llvm/bin/clang++
  LLAMA_LIBS += $(LLAMA_BUILD)/ggml/src/ggml-hip/libggml-hip.a
  GPU_LIBS   = -L$(ROCM_PATH)/lib -lamdhip64 -lhipblas -lrocblas
endif
LLAMA_LIBS  += $(LLAMA_BUILD)/ggml/src/libggml-base.a
# relink chatglad when GPU= changes (each choice has its own llama.cpp build folder)
GPU_STAMP   := $(shell echo '$(GPU)' > .gpu.new; cmp -s .gpu.new .gpu || mv -f .gpu.new .gpu; rm -f .gpu.new; echo .gpu)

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

# the code core (make chat CODER=1, or make coder): chatglad loads it for code tasks
CODER          ?= 0
CODER_URL      ?= https://huggingface.co/bartowski/Qwen2.5-Coder-7B-Instruct-GGUF/resolve/main/Qwen2.5-Coder-7B-Instruct-Q4_K_M.gguf
CODER_SHA256   ?= 1664fccab734674a50763490a8c6931b70e3f2f8ec10031b54806d30e5f956b6
CODER_MODEL     = models/chatglad-coder.gguf
# its helper for speculative decoding: guesses tokens that the code core checks in one pass
DRAFT_URL      ?= https://huggingface.co/Qwen/Qwen2.5-Coder-0.5B-Instruct-GGUF/resolve/main/qwen2.5-coder-0.5b-instruct-q8_0.gguf
DRAFT_SHA256   ?= e1a77721fa97d412f121878223eec81fb4ae6f271e18f922d746711f67b344d1
DRAFT_MODEL     = models/chatglad-draft.gguf
ifneq ($(filter 1 yes true,$(CODER)),)
  CHAT_CODER    = $(CODER_MODEL) $(DRAFT_MODEL)
endif

# offline cppreference (CC-BY-SA 3.0 / GFDL, https://en.cppreference.com), turned into text by refbuild
REF_URL      ?= https://github.com/PeterFeicht/cppreference-doc/releases/download/v20250209/html-book-20250209.tar.xz
REF_SHA256   ?= ac50671a1f52d7f0ab0911d14450eb35e8c2f812edd0e426b2cd1e3d9db91d6f
REF_ARCHIVE   = third_party/cppreference.tar.xz
REFERENCE     = models/reference.txt
ifneq ($(filter 1 yes true,$(DOCS)),)
  CHAT_DOCS   = $(REFERENCE)
endif

# her voice (make voice): Piper (MIT, github.com/rhasspy/piper) and one voice from
# huggingface.co/rhasspy/piper-voices: VOICE=kristin (default) or ljspeech (both public domain).
# (Voices whose configs were remade for newer Piper releases don't load in this one.)
VOICE        ?= kristin
PIPER_REL     = https://github.com/rhasspy/piper/releases/download/2023.11.14-2
ifeq ($(shell uname -m),aarch64)
  PIPER_ARCHIVE = piper_linux_aarch64.tar.gz
  PIPER_SHA256  = fea0fd2d87c54dbc7078d0f878289f404bd4d6eea6e7444a77835d1537ab88eb
else
  PIPER_ARCHIVE = piper_linux_x86_64.tar.gz
  PIPER_SHA256  = a50cb45f355b7af1f6d758c1b360717877ba0a398cc8cbe6d2a7a3a26e225992
endif
VOICES_URL    = https://huggingface.co/rhasspy/piper-voices/resolve/main
ifeq ($(VOICE),ljspeech)
  VOICE_PATH = en/en_US/ljspeech/medium/en_US-ljspeech-medium
  VOICE_SHA256 = 6f52a751e2349abe7a76735eb09dc1875298c77ea2342ffd2fef79ff81b87f22
  VOICE_JSON_SHA256 = 141d612cc0a95ed7efc1ca936b845c2364967f2e9217c5dbfcf69fc4d6c65860
else
  VOICE_PATH = en/en_US/kristin/medium/en_US-kristin-medium
  VOICE_SHA256 = 5849957f929cbf720c258f8458692d6103fff2f0e3d3b19c8259474bb06a18d4
  VOICE_JSON_SHA256 = 5681426d4aead22195de70531eeeeddb46493cfaffc5764b2ea3db73428b651c
endif
VOICE_FILE    = models/voice-$(VOICE).onnx

CXX         ?= c++
SHA256      := $(shell command -v sha256sum 2>/dev/null || echo "shasum -a 256")
LLAMA_CMAKE  = -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
               -DLLAMA_BUILD_COMMON=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_TOOLS=OFF \
               -DLLAMA_BUILD_EXAMPLES=OFF -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_APP=OFF \
               -DLLAMA_BUILD_UI=OFF -DLLAMA_BUILD_HTML=OFF -DLLAMA_OPENSSL=OFF \
               -DGGML_OPENMP=OFF -DGGML_NATIVE=ON $(GPU_CMAKE)
ifeq ($(UNAME),Darwin)
  LLAMA_CMAKE += -DGGML_METAL=OFF -DGGML_BLAS=OFF -DGGML_ACCELERATE=OFF
endif

chat: aperture chatglad $(MODEL) $(CHAT_DOCS) $(CHAT_CODER)
	@echo "chatglad is ready: start ./aperture and type chatglad"

chat-big:
	$(MAKE) chat BIG=1

# her voice needs no AI: aperture reads her remarks aloud with it (^] s), chatglad its replies
voice: aperture models/piper/piper $(VOICE_FILE)
	ln -sf voice-$(VOICE).onnx models/voice.onnx
	ln -sf voice-$(VOICE).onnx.json models/voice.onnx.json
	@echo "GLaDOS has a voice ($(VOICE)): in ./aperture, ^] s reads her remarks aloud (or aperture -V)."

# the terminal and her voice, without chatglad (make install PROFILE=1)
install-voice: voice install
	mkdir -p $(DESTDIR)$(PREFIX)/share/aperture && cp -r models/piper $(DESTDIR)$(PREFIX)/share/aperture/
	install -m644 models/voice.onnx $(DESTDIR)$(PREFIX)/share/aperture/voice.onnx
	install -m644 models/voice.onnx.json $(DESTDIR)$(PREFIX)/share/aperture/voice.onnx.json

models/piper/piper:
	mkdir -p third_party models
	curl -fL --retry 3 -o third_party/$(PIPER_ARCHIVE) $(PIPER_REL)/$(PIPER_ARCHIVE)
	echo "$(PIPER_SHA256)  third_party/$(PIPER_ARCHIVE)" | $(SHA256) -c -
	tar -xzf third_party/$(PIPER_ARCHIVE) -C models
	touch $@

$(VOICE_FILE):
	mkdir -p models
	curl -fL --retry 3 -o $@.part $(VOICES_URL)/$(VOICE_PATH).onnx
	echo "$(VOICE_SHA256)  $@.part" | $(SHA256) -c -
	curl -fL --retry 3 -o $@.json $(VOICES_URL)/$(VOICE_PATH).onnx.json
	echo "$(VOICE_JSON_SHA256)  $@.json" | $(SHA256) -c -
	mv $@.part $@

$(LLAMA_DIR)/CMakeLists.txt:
	git clone --depth 1 --branch $(LLAMA_TAG) $(LLAMA_REPO) $(LLAMA_DIR)

# one rule builds all four libraries; libllama.a stands for the set
$(LLAMA_BUILD)/src/libllama.a: $(LLAMA_DIR)/CMakeLists.txt
	cmake -S $(LLAMA_DIR) -B $(LLAMA_BUILD) $(LLAMA_CMAKE)
	cmake --build $(LLAMA_BUILD) --target llama -j

# recompile chatglad.o when MAX_RAM changes (the limit is compiled in)
RAM_STAMP   := $(shell echo '$(MAX_RAM)' > .maxram.new; cmp -s .maxram.new .maxram || mv -f .maxram.new .maxram; rm -f .maxram.new; echo .maxram)
src/chatglad.o: src/chatglad.c $(RAM_STAMP) src/knowledge.h src/fetch.h src/reference.h src/linuxdoc.h src/games.h src/voice.h src/lineedit.h src/filetools.h src/webtools.h src/attach.h $(LLAMA_BUILD)/src/libllama.a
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

src/games.o: src/games.c src/games.h src/lineedit.h
	$(CC) $(CFLAGS) -c -o $@ $<

src/voice.o: src/voice.c src/voice.h
	$(CC) $(CFLAGS) -c -o $@ $<

src/lineedit.o: src/lineedit.c src/lineedit.h
	$(CC) $(CFLAGS) -c -o $@ $<

CHAT_LIBS =
ifeq ($(UNAME),Linux)
  CHAT_LIBS += -lutil
endif
CHAT_OBJ = src/chatglad.o src/reference.o src/linuxdoc.o src/games.o src/voice.o src/lineedit.o src/filetools.o src/webtools.o src/attach.o src/fetch.o src/art.o

chatglad: $(CHAT_OBJ) $(LLAMA_BUILD)/src/libllama.a $(GPU_STAMP)
	$(CXX) -o $@ $(CHAT_OBJ) $(LLAMA_LIBS) $(GPU_LIBS) -lm -lpthread $(CHAT_LIBS) $(LDFLAGS)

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

coder: chatglad $(CODER_MODEL) $(DRAFT_MODEL)
	@echo "the code core is ready: chatglad switches to it for code questions"

$(DRAFT_MODEL):
	mkdir -p models
	curl -L --fail --progress-bar -o $@.part $(DRAFT_URL)
	@echo "$(DRAFT_SHA256)  $@.part" | $(SHA256) -c - || { echo "model download is corrupt, removing it"; rm -f $@.part; exit 1; }
	mv $@.part $@

$(CODER_MODEL):
	mkdir -p models
	curl -L --fail --progress-bar -o $@.part $(CODER_URL)
	@echo "$(CODER_SHA256)  $@.part" | $(SHA256) -c - || { echo "model download is corrupt, removing it"; rm -f $@.part; exit 1; }
	mv $@.part $@

# what install-chat copies besides chatglad and $(MODEL): auto (if downloaded) or 0
I_MODELS ?= auto
I_CODER  ?= auto
I_DOCS   ?= auto
I_VOICE  ?= auto
install-chat: chat install
	install -Dm755 chatglad $(DESTDIR)$(PREFIX)/bin/chatglad
	install -Dm644 $(MODEL) $(DESTDIR)$(PREFIX)/share/aperture/$(notdir $(MODEL))
	for m in models/chatglad.gguf models/chatglad-big.gguf; do \
	  if [ "$(I_MODELS)" != 0 ] && [ -f $$m ]; then install -Dm644 $$m $(DESTDIR)$(PREFIX)/share/aperture/$$(basename $$m); fi; done
	if [ "$(I_CODER)" != 0 ] && [ -f $(CODER_MODEL) ]; then install -Dm644 $(CODER_MODEL) $(DESTDIR)$(PREFIX)/share/aperture/$(notdir $(CODER_MODEL)); fi
	if [ "$(I_CODER)" != 0 ] && [ -f $(DRAFT_MODEL) ]; then install -Dm644 $(DRAFT_MODEL) $(DESTDIR)$(PREFIX)/share/aperture/$(notdir $(DRAFT_MODEL)); fi
	if [ "$(I_DOCS)" != 0 ] && [ -f $(REFERENCE) ]; then install -Dm644 $(REFERENCE) $(DESTDIR)$(PREFIX)/share/aperture/reference.txt; fi
	if [ "$(I_VOICE)" != 0 ] && [ -x models/piper/piper ] && [ -e models/voice.onnx ]; then \
	  mkdir -p $(DESTDIR)$(PREFIX)/share/aperture && cp -r models/piper $(DESTDIR)$(PREFIX)/share/aperture/ && \
	  install -m644 models/voice.onnx $(DESTDIR)$(PREFIX)/share/aperture/voice.onnx && \
	  install -m644 models/voice.onnx.json $(DESTDIR)$(PREFIX)/share/aperture/voice.onnx.json; fi

clean:
	rm -f aperture chatglad refbuild $(OBJ) src/chatglad.o src/reference.o src/filetools.o src/webtools.o src/attach.o src/linuxdoc.o src/linuxdoc.inc src/games.o src/voice.o src/lineedit.o .gpu .maxram

# removes the downloaded llama.cpp and model as well
distclean: clean
	rm -rf third_party models

.PHONY: quipnet install chat chat-big voice coder install-chat install-voice clean distclean profile profile-install
