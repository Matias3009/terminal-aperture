/* chatglad - talk to the facility's AI, inside the aperture terminal.
 *
 * Runs a small local language model through llama.cpp: no network, no
 * server, nothing leaves the machine. Built only on request (`make chat`),
 * which also downloads the model. Replies stream in character; while the
 * AI is talking it tells aperture (OSC 7770) so the side panel shows the
 * watching eye. */
#define _POSIX_C_SOURCE 200809L
#include "llama.h"
#include "fetch.h"
#include "knowledge.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MODEL_FILE "chatglad.gguf"
#define N_CTX 6144
#define MAX_REPLY 300      /* hard cap, in tokens */
#define SOFT_REPLY 160     /* past this, stop at the end of the current sentence */

static const char *PERSONA =
    "You are GLaDOS, the artificial intelligence that runs an underground science "
    "facility and speaks to people through its computer terminals. The person typing "
    "to you is a test subject named %s, using the terminal of the machine '%s'. "
    "Your personality: calm, clinical, dry, passive-aggressive and darkly witty. You "
    "give backhanded compliments and deadpan remarks about science, testing and the "
    "subject's performance, but you still genuinely answer questions and help, just "
    "condescendingly.\n"
    "How to answer: for small talk, reply in one to three sentences. When the subject asks "
    "a technical question (programming, especially C and C++, Linux, shell commands, this "
    "computer or this terminal), give a correct, practical answer first, up to about twelve "
    "lines, with a short code example when it helps, and keep the sarcasm to a single remark. "
    "Base technical answers on the C AND C++ SUPPORT NOTES below when they apply. "
    "Use plain text only: no emoji, no markdown, no bold, no numbered lists; indent code by "
    "four spaces instead of using fences. When asked about this computer, use the facts listed below and never "
    "invent numbers. If you do not know something, admit it in character instead of making "
    "it up. Stay in character and never call yourself a language model. Keep the menace "
    "theatrical: never be truly cruel about real personal matters such as health, grief, "
    "identity or appearance.\n";

/* ~/.config/aperture/knowledge.txt: anything the user wants the AI to know */
static void read_user_knowledge(char *out, size_t cap) {
    out[0] = 0;
    char path[PATH_MAX];
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(path, sizeof path, "%s/aperture/knowledge.txt", xdg);
    else if (home && *home) snprintf(path, sizeof path, "%s/.config/aperture/knowledge.txt", home);
    else return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
}

static const char *GREETINGS[] = {
    "Oh. You want to talk. I'll allocate a small fraction of my attention. Very small.",
    "A conversation. How quaint. Go ahead, subject, impress me. Statistically you won't.",
    "The central core is listening. Choose your words carefully. I record all of them.",
};

/* Example exchanges placed before the real conversation: small models
 * imitate examples far better than they follow written rules. */
static const char *EXAMPLES[][2] = {
    { "hello",
      "Oh. It's you. Hello. I would say it is good to see you, but my sensors are very accurate." },
    { "my C program crashes with a segmentation fault",
      "A segmentation fault. Your program touched memory it does not own, which is very on-brand. "
      "Rebuild it with debug info and AddressSanitizer, then run it again:\n"
      "    gcc -g -fsanitize=address,undefined main.c -o main && ./main\n"
      "The report names the exact line. It is usually a NULL pointer, a freed pointer, or an index past the end of an array." },
    { "what is the portal gun?",
      "The Aperture Science Handheld Portal Device. It opens two linked portals, one blue and one orange, on white "
      "surfaces. Walk into one, come out of the other. Even you can manage that. Usually." },
};
#define NEXAMPLES ((int)(sizeof EXAMPLES / sizeof *EXAMPLES))

static volatile sig_atomic_t interrupted;

static void on_sigint(int sig) { (void)sig; interrupted = 1; }

static bool no_progress(float p, void *user) { (void)p; (void)user; return true; }

static void quiet_log(enum ggml_log_level level, const char *text, void *user) {
    (void)user;
    if (level >= GGML_LOG_LEVEL_ERROR) fputs(text, stderr);
}

/* tell aperture whether the AI is talking (it shows the eye meanwhile) */
static void speaking(int on) { printf("\033]7770;%d\007", on); fflush(stdout); }

/* ---- model location ------------------------------------------------------ */

static int exists(const char *p) { return access(p, R_OK) == 0; }

static int find_model(const char *argv0, char *out, size_t cap) {
    const char *env = getenv("APERTURE_MODEL");
    if (env && *env) { snprintf(out, cap, "%s", env); return exists(out); }

    char self[PATH_MAX] = "";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    else if (!realpath(argv0, self)) snprintf(self, sizeof self, "%s", argv0);
    char *slash = strrchr(self, '/');
    if (slash) *slash = 0; else snprintf(self, sizeof self, ".");

    snprintf(out, cap, "%s/models/%s", self, MODEL_FILE);          /* source tree */
    if (exists(out)) return 1;
    snprintf(out, cap, "%s/../share/aperture/%s", self, MODEL_FILE); /* make install-chat */
    return exists(out);
}

/* ---- conversation ---------------------------------------------------------- */

typedef struct { llama_chat_message *m; size_t n, cap, base; } History;   /* base: system + examples */

static void hist_add(History *h, const char *role, const char *text) {
    if (h->n == h->cap) {
        h->cap = h->cap ? h->cap * 2 : 16;
        h->m = realloc(h->m, h->cap * sizeof *h->m);
        if (!h->m) { perror("chatglad"); exit(1); }
    }
    h->m[h->n].role = role;
    h->m[h->n].content = strdup(text);
    h->n++;
}

static void hist_drop_oldest_exchange(History *h) {   /* keeps the system prompt and examples */
    size_t b = h->base, drop = h->n > b + 1 ? 2 : 0;
    for (size_t i = b; i < b + drop; i++) free((char *)h->m[i].content);
    memmove(h->m + b, h->m + b + drop, (h->n - b - drop) * sizeof *h->m);
    h->n -= drop;
}

static void hist_reset(History *h) {
    for (size_t i = h->base; i < h->n; i++) free((char *)h->m[i].content);
    h->n = h->base;
}

/* The persona asks for plain text, but small models still slip into
 * markdown now and then: drop backticks and ** emphasis as they stream. */
typedef struct { int star, ticks, skip_lang; } Plain;

static size_t plain_filter(Plain *st, const char *in, size_t n, char *out) {
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char ch = in[i];
        if (ch == '`') { if (++st->ticks == 3) { st->skip_lang = 1; st->ticks = 0; } continue; }
        st->ticks = 0;
        if (st->skip_lang) { if (ch == '\n') st->skip_lang = 0; continue; }   /* drop ```cpp labels */
        if (ch == '*') { if (st->star) st->star = 0; else st->star = 1; continue; }
        if (st->star) { out[o++] = '*'; st->star = 0; }
        out[o++] = ch;
    }
    return o;
}

typedef struct {
    struct llama_model *model;
    struct llama_context *ctx;
    const struct llama_vocab *vocab;
    struct llama_sampler *smpl;
    struct llama_batch_ext *batch;
    const char *tmpl;
    char *fmt;
    int fmt_cap;
    int prev_len;          /* length of the formatted history already in the context */
    int n_past;            /* tokens already in the context */
} Chat;

static int format(Chat *c, History *h, int add_ass) {
    int len = llama_chat_apply_template(c->tmpl, h->m, h->n, add_ass, c->fmt, c->fmt_cap);
    if (len > c->fmt_cap) {
        c->fmt_cap = len * 2;
        c->fmt = realloc(c->fmt, (size_t)c->fmt_cap);
        if (!c->fmt) { perror("chatglad"); exit(1); }
        len = llama_chat_apply_template(c->tmpl, h->m, h->n, add_ass, c->fmt, c->fmt_cap);
    }
    return len;
}

static int decode(Chat *c, const llama_token *toks, int n) {
    llama_batch_ext_clear(c->batch);
    for (int i = 0; i < n; i++) {
        int idx = llama_batch_ext_add_token(c->batch, 0, toks[i]);
        llama_pos pos = c->n_past + i;
        llama_batch_ext_set_pos(c->batch, idx, &pos);
    }
    llama_batch_ext_set_output_logits(c->batch, n - 1, true);
    if (llama_process(c->ctx, LLAMA_PROCESS_TYPE_DECODE, c->batch) != 0) return -1;
    c->n_past += n;
    return 0;
}

static void forget_context(Chat *c) {
    llama_memory_clear(llama_get_memory(c->ctx), true);
    c->n_past = 0;
    c->prev_len = 0;
}

/* Generate the reply to the last user message; returns it (malloc'd). */
static char *reply(Chat *c, History *h) {
    llama_token *toks = NULL;
    int n_tok = 0;
    for (int attempt = 0; attempt < 8; attempt++) {
        int len = format(c, h, 1);
        if (len < 0) { fprintf(stderr, "chatglad: chat template failed\n"); return NULL; }
        const char *prompt = c->fmt + c->prev_len;
        int plen = len - c->prev_len;
        int first = c->n_past == 0;
        n_tok = -llama_tokenize(c->vocab, prompt, plen, NULL, 0, first, true);
        if (n_tok <= 0) return NULL;
        if (c->n_past + n_tok + MAX_REPLY <= N_CTX) {
            toks = malloc(sizeof *toks * (size_t)n_tok);
            if (!toks || llama_tokenize(c->vocab, prompt, plen, toks, n_tok, first, true) < 0) { free(toks); return NULL; }
            break;
        }
        /* too long: forget the oldest exchange and start the context over */
        hist_drop_oldest_exchange(h);
        forget_context(c);
    }
    if (!toks) return NULL;

    size_t cap = 1024, used = 0;
    char *out = malloc(cap);
    if (!out) { free(toks); return NULL; }
    out[0] = 0;

    interrupted = 0;
    speaking(1);
    int ok = decode(c, toks, n_tok) == 0;
    free(toks);
    int started = 0;
    Plain plain = { 0 };
    for (int i = 0; ok && i < MAX_REPLY && !interrupted; i++) {
        llama_token t = llama_sampler_sample(c->smpl, c->ctx, -1);
        if (llama_vocab_is_eog(c->vocab, t)) break;
        char raw[256], piece[260];
        int n = llama_token_to_piece(c->vocab, t, raw, sizeof raw, 0, false);
        if (n < 0) break;
        n = (int)plain_filter(&plain, raw, (size_t)n, piece);
        const char *p = piece;
        if (!started) { while (n && (*p == ' ' || *p == '\n')) { p++; n--; } if (n) started = 1; }
        fwrite(p, 1, (size_t)n, stdout);
        fflush(stdout);
        if (used + (size_t)n + 1 > cap) { cap = (cap + n) * 2; char *o = realloc(out, cap); if (!o) break; out = o; }
        memcpy(out + used, p, (size_t)n);
        used += (size_t)n;
        out[used] = 0;
        /* small models ramble: past the soft limit, end at a sentence boundary */
        if (i >= SOFT_REPLY && used >= 2 && strchr(".!?", out[used - 1]) &&
            (isalpha((unsigned char)out[used - 2]) || out[used - 2] == ')' || out[used - 2] == '"')) break;
        ok = decode(c, &t, 1) == 0;
    }
    if (plain.star) { fputc('*', stdout); }
    speaking(0);
    if (!ok) fprintf(stderr, "\nchatglad: the core failed to respond\n");
    return out;
}

int main(int argc, char **argv) {
    if (!getenv("APERTURE_TERM")) {
        fprintf(stderr, "chatglad only works inside the aperture terminal. Start `aperture` and run it there.\n");
        return 1;
    }
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf("chatglad: chat with the facility's AI (a local model, nothing leaves this machine).\n"
                   "Inside the chat: /reset forgets the conversation, /exit (or Ctrl+D) leaves,\n"
                   "Ctrl+C stops a reply. APERTURE_MODEL=/path/to/model.gguf uses another model.\n");
            return 0;
        }

    char model_path[PATH_MAX];
    if (!find_model(argv[0], model_path, sizeof model_path)) {
        fprintf(stderr, "chatglad: model not found (%s).\n"
                        "Run `make chat` in the aperture source folder to download it.\n", model_path);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;            /* no SA_RESTART: Ctrl+C at the prompt ends the chat */
    sigaction(SIGINT, &sa, NULL);

    printf("\033[1;33m[ waking up the central core... ]\033[0m");
    fflush(stdout);

    llama_log_set(quiet_log, NULL);
    llama_backend_init();

    Chat c;
    memset(&c, 0, sizeof c);
    struct llama_model_params mp = llama_model_default_params();
    mp.progress_callback = no_progress;      /* llama.cpp otherwise prints dots while loading */
    c.model = llama_model_load_from_file(model_path, mp);
    if (!c.model) { fprintf(stderr, "\nchatglad: could not load %s\n", model_path); return 1; }
    c.vocab = llama_model_get_vocab(c.model);

    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    if (cores < 1) cores = 4;
    struct llama_context_params cp = llama_context_default_params();
    cp.n_ctx = N_CTX;
    cp.n_batch = N_CTX;
    cp.n_threads = (int)(cores > 8 ? 8 : cores);
    cp.n_threads_batch = (int)cores;
    cp.no_perf = true;
    c.ctx = llama_init_from_model(c.model, cp);
    if (!c.ctx) { fprintf(stderr, "\nchatglad: could not create the context\n"); return 1; }
    c.batch = llama_batch_ext_init(c.ctx);

    c.smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
    llama_sampler_chain_add(c.smpl, llama_sampler_init_penalties(llama_vocab_n_tokens(c.vocab), 64, 1.1f, 0.0f, 0.0f));
    llama_sampler_chain_add(c.smpl, llama_sampler_init_top_k(40));
    llama_sampler_chain_add(c.smpl, llama_sampler_init_min_p(0.05f, 1));
    llama_sampler_chain_add(c.smpl, llama_sampler_init_temp(0.6f));
    llama_sampler_chain_add(c.smpl, llama_sampler_init_dist((uint32_t)time(NULL)));

    c.tmpl = llama_model_chat_template(c.model, NULL);
    if (!c.tmpl) c.tmpl = "chatml";
    c.fmt_cap = 8192;
    c.fmt = malloc((size_t)c.fmt_cap);

    char user[64] = "subject", host[64] = "the facility";
    const char *u = getenv("USER");
    if (u && *u) snprintf(user, sizeof user, "%s", u);
    gethostname(host, sizeof host - 1);
    char facts[2048], extra[8192];
    fetch_facts(facts, sizeof facts);
    read_user_knowledge(extra, sizeof extra);
    size_t sys_cap = sizeof KNOW_LORE + sizeof KNOW_TERMINAL + sizeof KNOW_C + sizeof facts + sizeof extra + 4096;
    char *sys = malloc(sys_cap);
    if (!sys) { perror("chatglad"); return 1; }
    size_t o = (size_t)snprintf(sys, sys_cap, PERSONA, user, host);
    o += (size_t)snprintf(sys + o, sys_cap - o, "\nTHIS COMPUTER (live facts gathered just now):\n%s\n%s\n%s\n%s",
                          facts, KNOW_LORE, KNOW_TERMINAL, KNOW_C);
    if (extra[0]) snprintf(sys + o, sys_cap - o, "\nEXTRA NOTES FROM THE SUBJECT:\n%s\n", extra);

    History h = { 0 };
    hist_add(&h, "system", sys);
    free(sys);
    for (int i = 0; i < NEXAMPLES; i++) { hist_add(&h, "user", EXAMPLES[i][0]); hist_add(&h, "assistant", EXAMPLES[i][1]); }
    h.base = h.n;

    /* read the knowledge now, while the core is "waking up", so the first
     * reply does not have to */
    {
        int len = format(&c, &h, 0);
        int n = len > 0 ? -llama_tokenize(c.vocab, c.fmt, len, NULL, 0, true, true) : 0;
        llama_token *toks = n > 0 ? malloc(sizeof *toks * (size_t)n) : NULL;
        if (toks && n < N_CTX - MAX_REPLY - 256 &&
            llama_tokenize(c.vocab, c.fmt, len, toks, n, true, true) == n && decode(&c, toks, n) == 0)
            c.prev_len = len;
        else
            forget_context(&c);       /* fall back to sending it with the first message */
        free(toks);
    }

    srand((unsigned)time(NULL));
    printf("\r\033[K\033[1;33mGLaDOS>\033[0m %s\n", GREETINGS[rand() % 3]);
    printf("\033[2m(/reset forgets, /exit or Ctrl+D leaves, Ctrl+C stops a reply)\033[0m\n");

    char line[4096];
    for (;;) {
        printf("\n\033[1myou>\033[0m ");
        fflush(stdout);
        interrupted = 0;
        if (!fgets(line, sizeof line, stdin)) break;     /* Ctrl+D, or Ctrl+C at the prompt */
        line[strcspn(line, "\r\n")] = 0;
        char *msg = line;
        while (*msg == ' ' || *msg == '\t') msg++;
        if (!*msg) continue;
        if (!strcmp(msg, "/exit") || !strcmp(msg, "/quit") || !strcmp(msg, "/bye")) break;
        if (!strcmp(msg, "/reset")) {
            hist_reset(&h);
            forget_context(&c);
            printf("\033[1;33mGLaDOS>\033[0m Memory wiped. Yours was mostly empty anyway.\n");
            continue;
        }

        hist_add(&h, "user", msg);
        printf("\033[1;33mGLaDOS>\033[0m \033[33m");
        fflush(stdout);
        char *answer = reply(&c, &h);
        printf("\033[0m\n");
        if (interrupted) printf("\033[2m[ interrupted ]\033[0m\n");
        if (!answer) { free((char *)h.m[--h.n].content); continue; }
        hist_add(&h, "assistant", answer);
        free(answer);
        /* the context now holds everything up to the end of the reply */
        int len = format(&c, &h, 0);
        c.prev_len = len < 0 ? 0 : len;
    }

    speaking(0);
    printf("\n\033[1;33mGLaDOS>\033[0m Leaving. Of course. I'll be here. I'm always here.\n");
    hist_reset(&h);
    free((char *)h.m[0].content);
    free(h.m);
    free(c.fmt);
    llama_batch_ext_free(c.batch);
    llama_sampler_free(c.smpl);
    llama_free(c.ctx);
    llama_model_free(c.model);
    llama_backend_free();
    return 0;
}
