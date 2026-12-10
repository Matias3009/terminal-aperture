/* fetch.c - `aperture --fetch`: system information beside the aperture iris.
 *
 * Inside aperture this answers to fastfetch and neofetch. Unlike those, it
 * measures the terminal first and always fits: logo beside the info when
 * there is room, logo above it when the terminal is narrow, info alone
 * when it is tiny, and the least important lines are dropped before
 * anything scrolls out of view. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#include "fetch.h"
#include "art.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/sysinfo.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#define MAXLINES 24
#define VALLEN 160

typedef enum { L_HEADER, L_RULE, L_FIELD, L_BLOCKS } Kind;

typedef struct {
    Kind kind;
    int prio;                 /* lower = more important, kept longest */
    char label[16];
    char value[VALLEN];
} Line;

static int color = 1;

/* ---- gathering ----------------------------------------------------------- */

static void trim(char *s) {
    char *p = s;
    while (isspace((unsigned char)*p)) p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

/* first line of `path` that starts with `key`, value after `sep` */
static int read_key(const char *path, const char *key, char sep, char *out, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    size_t kl = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl)) continue;
        char *v = strchr(line + kl, sep);
        if (!v) continue;
        v++;
        trim(v);
        size_t n = strlen(v);
        if (n >= 2 && (v[0] == '"' || v[0] == '\'') && v[n - 1] == v[0]) { v[n - 1] = 0; v++; }
        snprintf(out, cap, "%s", v);
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

static void squeeze(char *s) {          /* collapse runs of spaces */
    char *w = s;
    for (char *r = s; *r; r++)
        if (!(*r == ' ' && (w == s || w[-1] == ' '))) *w++ = *r;
    *w = 0;
    trim(s);
}

static void remove_word(char *s, const char *word) {
    char *p;
    size_t n = strlen(word);
    while ((p = strstr(s, word))) memmove(p, p + n, strlen(p + n) + 1);
}

static void get_os(char *out, size_t cap) {
    if (read_key("/etc/os-release", "PRETTY_NAME", '=', out, cap)) return;
    if (read_key("/usr/lib/os-release", "PRETTY_NAME", '=', out, cap)) return;
#ifdef __APPLE__
    char ver[64];
    size_t len = sizeof ver;
    if (sysctlbyname("kern.osproductversion", ver, &len, NULL, 0) == 0) { snprintf(out, cap, "macOS %s", ver); return; }
#endif
    struct utsname u;
    if (uname(&u) == 0) snprintf(out, cap, "%s", u.sysname);
    else snprintf(out, cap, "unknown");
}

static long uptime_seconds(void) {
#ifdef __linux__
    struct sysinfo si;
    if (sysinfo(&si) == 0) return si.uptime;
#endif
#ifdef __APPLE__
    struct timeval bt;
    size_t len = sizeof bt;
    if (sysctlbyname("kern.boottime", &bt, &len, NULL, 0) == 0) return (long)(time(NULL) - bt.tv_sec);
#endif
    return -1;
}

static void fmt_uptime(long s, char *out, size_t cap) {
    if (s < 0) { snprintf(out, cap, "unknown"); return; }
    long d = s / 86400, h = s / 3600 % 24, m = s / 60 % 60;
    if (d) snprintf(out, cap, "%ldd %ldh %ldm", d, h, m);
    else if (h) snprintf(out, cap, "%ldh %ldm", h, m);
    else snprintf(out, cap, "%ldm", m);
}

static int count_dirs(const char *path, int depth) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (depth > 1) {
            char sub[1024];
            snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
            int k = count_dirs(sub, depth - 1);
            if (k > 0) n += k;
        } else n++;
    }
    closedir(d);
    return n;
}

static int count_lines_prefix(const char *path, const char *prefix) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    int n = 0;
    size_t pl = strlen(prefix);
    while (fgets(line, sizeof line, f)) if (!strncmp(line, prefix, pl)) n++;
    fclose(f);
    return n;
}

static void get_packages(char *out, size_t cap) {
    char buf[VALLEN] = "";
    int n;
    typedef struct { const char *name; int count; } Pkg;
    Pkg found[4];
    int k = 0;
    if ((n = count_dirs("/var/db/pkg", 2)) > 0) found[k++] = (Pkg){ "emerge", n };
    if ((n = count_lines_prefix("/var/lib/dpkg/status", "Status: install ok installed")) > 0) found[k++] = (Pkg){ "dpkg", n };
    if ((n = count_dirs("/var/lib/pacman/local", 1)) > 1) found[k++] = (Pkg){ "pacman", n - 1 };   /* minus ALPM_DB_VERSION */
    if ((n = count_lines_prefix("/lib/apk/db/installed", "P:")) > 0) found[k++] = (Pkg){ "apk", n };
    for (int i = 0; i < k; i++) {
        size_t len = strlen(buf);
        snprintf(buf + len, sizeof buf - len, "%s%d (%s)", i ? ", " : "", found[i].count, found[i].name);
    }
    snprintf(out, cap, "%s", k ? buf : "");
}

static void get_cpu(char *out, size_t cap) {
    char model[VALLEN] = "";
    if (!read_key("/proc/cpuinfo", "model name", ':', model, sizeof model) &&
        !read_key("/proc/cpuinfo", "Hardware", ':', model, sizeof model) &&
        !read_key("/proc/cpuinfo", "cpu model", ':', model, sizeof model)) {
#ifdef __APPLE__
        size_t len = sizeof model;
        if (sysctlbyname("machdep.cpu.brand_string", model, &len, NULL, 0) != 0) model[0] = 0;
#endif
    }
    if (!model[0]) { struct utsname u; if (uname(&u) == 0) snprintf(model, sizeof model, "%s", u.machine); }
    remove_word(model, "(R)"); remove_word(model, "(TM)"); remove_word(model, "(tm)");
    char *at = strstr(model, " @ ");
    if (at) *at = 0;
    remove_word(model, " CPU");
    squeeze(model);
    long threads = sysconf(_SC_NPROCESSORS_ONLN);
    if (threads > 0) snprintf(out, cap, "%.120s (%d)", model, (int)(threads > 9999 ? 9999 : threads));
    else snprintf(out, cap, "%s", model);
}

static void fmt_bytes(double b, char *out, size_t cap) {
    const double gib = 1024.0 * 1024 * 1024;
    if (b >= gib) snprintf(out, cap, "%.1f GiB", b / gib);
    else snprintf(out, cap, "%.0f MiB", b / (1024 * 1024));
}

static void get_memory(char *out, size_t cap) {
    char t[64], a[64];
    double total = -1, avail = -1;
    if (read_key("/proc/meminfo", "MemTotal", ':', t, sizeof t)) total = atof(t) * 1024;
    if (read_key("/proc/meminfo", "MemAvailable", ':', a, sizeof a)) avail = atof(a) * 1024;
#ifdef __APPLE__
    if (total < 0) { unsigned long long m; size_t len = sizeof m;
                     if (sysctlbyname("hw.memsize", &m, &len, NULL, 0) == 0) total = (double)m; }
#endif
    if (total <= 0) { out[0] = 0; return; }
    char ts[32], us[32];
    fmt_bytes(total, ts, sizeof ts);
    if (avail < 0) { snprintf(out, cap, "%s", ts); return; }
    fmt_bytes(total - avail, us, sizeof us);
    snprintf(out, cap, "%s / %s (%d%%)", us, ts, (int)((total - avail) * 100 / total + 0.5));
}

static void get_disk(char *out, size_t cap) {
    struct statvfs v;
    if (statvfs("/", &v) != 0 || v.f_blocks == 0) { out[0] = 0; return; }
    double total = (double)v.f_blocks * v.f_frsize, freeb = (double)v.f_bavail * v.f_frsize;
    double used = total - (double)v.f_bfree * v.f_frsize;
    char ts[32], us[32];
    fmt_bytes(total, ts, sizeof ts);
    fmt_bytes(used, us, sizeof us);
    snprintf(out, cap, "%s / %s (%d%%)", us, ts, (int)(used * 100 / (used + freeb) + 0.5));
}

static const char *STATUS[] = {
    "testing in progress",
    "morality core not found",
    "subject compliance: questionable",
    "science is being done",
    "all systems nominal, unfortunately",
    "monitoring subject. closely.",
};

/* ---- layout ---------------------------------------------------------------- */

static int u8len(const char *s) {
    int n = 0;
    for (; *s; s++) n += ((*s & 0xC0) != 0x80);
    return n;
}

/* copy at most `w` columns of `s`, ending with an ellipsis when cut */
static void fit(const char *s, int w, char *out, size_t cap) {
    if (w <= 0) { out[0] = 0; return; }
    if (u8len(s) <= w) { snprintf(out, cap, "%s", s); return; }
    size_t o = 0;
    int cols = 0;
    for (const char *p = s; *p && o + 4 < cap; p++) {
        if ((*p & 0xC0) != 0x80) { if (cols == w - 1) break; cols++; }
        out[o++] = *p;
    }
    memcpy(out + o, "\xe2\x80\xa6", 3);   /* … */
    out[o + 3] = 0;
}

static void sgr(const char *code) { if (color) printf("\033[%sm", code); }

static int print_info(const Line *l, int labw, int width) {
    char buf[VALLEN * 2];
    int used = 0;
    switch (l->kind) {
    case L_HEADER:
        fit(l->value, width, buf, sizeof buf);
        sgr("1;33"); fputs(buf, stdout); sgr("0");
        return u8len(buf);
    case L_RULE: {
        int n = width < l->prio ? width : l->prio;   /* prio holds the header length here */
        sgr("2");
        for (int i = 0; i < n; i++) putchar('-');
        sgr("0");
        return n;
    }
    case L_BLOCKS: {
        int n = width / 3;
        if (n > 8) n = 8;
        for (int i = 0; i < n; i++) { if (color) printf("\033[4%dm   ", i); else fputs("###", stdout); }
        sgr("0");
        return n * 3;
    }
    case L_FIELD:
        if (width <= labw + 2) {          /* not even room for the label: value only */
            fit(l->value, width, buf, sizeof buf);
            fputs(buf, stdout);
            return u8len(buf);
        }
        sgr("1"); printf("%-*s", labw, l->label); sgr("0");
        fputs("  ", stdout);
        used = labw + 2;
        fit(l->value, width - used, buf, sizeof buf);
        fputs(buf, stdout);
        return used + u8len(buf);
    }
    return 0;
}

static int info_width(const Line *l, int labw) {
    switch (l->kind) {
    case L_HEADER: return u8len(l->value);
    case L_RULE: return l->prio;
    case L_BLOCKS: return 24;
    default: return labw + 2 + u8len(l->value);
    }
}

static void print_logo_row(const char *row, const unsigned char *lvl, int w) {
    int cur = -1;
    for (int c = 0; c < w; c++) {
        int L = row[c] == ' ' ? cur : lvl[c];
        if (color && L != cur) {
            sgr("0");
            sgr(L == 0 ? "2;33" : L == 1 ? "33" : L == 2 ? "1;33" : "1;93");
            cur = L;
        }
        putchar(row[c]);
    }
    sgr("0");
}

/* The system fields shared by the fetch and by chatglad's knowledge. */
static int gather_fields(Line *lines, int n) {
    Line *l;
#define FIELD(P, LABEL, ...) do { l = &lines[n]; *l = (Line){ L_FIELD, P, LABEL, "" }; \
                                  __VA_ARGS__; if (l->value[0]) n++; } while (0)
    struct utsname un;
    int have_un = uname(&un) == 0;
    FIELD(1, "OS", get_os(l->value, VALLEN));
    FIELD(2, "Kernel", if (have_un) snprintf(l->value, VALLEN, "%s %s", un.sysname, un.release));
    FIELD(2, "Uptime", fmt_uptime(uptime_seconds(), l->value, VALLEN));
    FIELD(4, "Packages", get_packages(l->value, VALLEN));
    FIELD(3, "Shell", { const char *s = getenv("SHELL"); if (s) { const char *b = strrchr(s, '/'); snprintf(l->value, VALLEN, "%s", b ? b + 1 : s); } });
    FIELD(5, "Terminal", { const char *a = getenv("APERTURE_TERM");
                           if (a) snprintf(l->value, VALLEN, "aperture %s", a);
                           else if (getenv("TERM")) snprintf(l->value, VALLEN, "%s", getenv("TERM")); });
    FIELD(2, "CPU", get_cpu(l->value, VALLEN));
    FIELD(2, "Memory", get_memory(l->value, VALLEN));
    FIELD(4, "Disk (/)", get_disk(l->value, VALLEN));
#undef FIELD
    return n;
}

/* facts that change from minute to minute: kept out of the cached part of the prompt */
static int volatile_label(const char *l) {
    return !strcmp(l, "Uptime") || !strcmp(l, "Memory") || !strcmp(l, "Disk (/)") || !strcmp(l, "Packages");
}

void fetch_live_facts(char *out, size_t cap) {
    Line lines[MAXLINES];
    int n = gather_fields(lines, 0);
    time_t now = time(NULL);
    char date[64];
    strftime(date, sizeof date, "%A %d %B %Y, %H:%M", localtime(&now));
    size_t o = (size_t)snprintf(out, cap, "Local date and time: %s\n", date);
    for (int i = 0; i < n && o < cap; i++) {
        if (!volatile_label(lines[i].label)) continue;
        char *v = lines[i].value, *slash = strstr(v, " / "), *paren = strstr(v, " (");
        if (slash && paren && paren > slash)
            o += (size_t)snprintf(out + o, cap - o, "%s: %.*s used out of %.*s total,%s\n", lines[i].label,
                                  (int)(slash - v), v, (int)(paren - slash - 3), slash + 3, paren);
        else
            o += (size_t)snprintf(out + o, cap - o, "%s: %s\n", lines[i].label, v);
    }
}

void fetch_facts(char *out, size_t cap) {
    Line lines[MAXLINES];
    int n = gather_fields(lines, 0);
    char host[64] = "unknown";
    gethostname(host, sizeof host - 1);
    const char *u = getenv("USER");
    size_t o = (size_t)snprintf(out, cap, "Hostname: %s\nUser: %s\n", host, u && *u ? u : "unknown");
    for (int i = 0; i < n && o < cap; i++) {
        if (volatile_label(lines[i].label)) continue;
        char *v = lines[i].value, *slash = strstr(v, " / "), *paren = strstr(v, " (");
        if (slash && paren && paren > slash) {        /* "used / total (p%)" spelled out */
            o += (size_t)snprintf(out + o, cap - o, "%s: %.*s used out of %.*s total,%s\n", lines[i].label,
                                  (int)(slash - v), v, (int)(paren - slash - 3), slash + 3, paren);
        } else {
            o += (size_t)snprintf(out + o, cap - o, "%s: %s\n", lines[i].label, v);
        }
    }
    /* how services and packages are handled here */
    struct stat st;
    const char *init = "unknown";
    if (stat("/run/systemd/system", &st) == 0) init = "systemd (systemctl, journalctl)";
    else if (stat("/run/openrc", &st) == 0 || stat("/sbin/openrc-run", &st) == 0) init = "OpenRC (rc-service, rc-update)";
    else if (stat("/run/runit", &st) == 0 || stat("/etc/runit", &st) == 0) init = "runit (sv)";
    else if (stat("/etc/s6", &st) == 0) init = "s6";
    static const struct { const char *path, *name; } PM[] = {
        { "/usr/bin/emerge", "Portage (emerge)" }, { "/usr/bin/pacman", "pacman" }, { "/usr/bin/apt", "apt" },
        { "/usr/bin/dnf", "dnf" }, { "/usr/bin/zypper", "zypper" }, { "/sbin/apk", "apk" },
        { "/usr/bin/xbps-install", "xbps" }, { "/usr/bin/nix-env", "nix" },
    };
    const char *pm = "unknown";
    for (size_t i = 0; i < sizeof PM / sizeof *PM; i++) if (stat(PM[i].path, &st) == 0) { pm = PM[i].name; break; }
    if (o < cap) snprintf(out + o, cap - o, "Init system: %s\nPackage manager: %s\n", init, pm);
}

int fetch_main(int argc, char **argv) {
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf("aperture fetch: system information with the aperture logo, sized to fit the terminal.\n"
                   "Inside aperture, fastfetch and neofetch run this. Their options are ignored.\n");
            return 0;
        }

    color = isatty(1) && !getenv("NO_COLOR");
    int cols = 80, rows = 24;
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) { cols = ws.ws_col; rows = ws.ws_row; }
    else if (getenv("COLUMNS")) cols = atoi(getenv("COLUMNS"));
    if (cols < 10) cols = 10;
    if (rows < 3) rows = 3;
    /* leave the command line and the next prompt visible */
    int H = rows >= 10 ? rows - 2 : rows - 1;
    int W = cols - 1;

    /* ---- gather */
    Line lines[MAXLINES];
    int n = 0;
    char user[64] = "subject", host[64] = "chamber";
    const char *u = getenv("USER");
    if (u && *u) snprintf(user, sizeof user, "%s", u);
    gethostname(host, sizeof host - 1);

    Line *l = &lines[n++];
    *l = (Line){ L_HEADER, 0, "", "" };
    snprintf(l->value, sizeof l->value, "%s@%s", user, host);
    int hlen = u8len(l->value);
    lines[n++] = (Line){ L_RULE, hlen, "", "" };

    n = gather_fields(lines, n);
    srandom((unsigned)time(NULL) ^ (unsigned)getpid());
    l = &lines[n++];
    *l = (Line){ L_FIELD, 6, "Status", "" };
    snprintf(l->value, VALLEN, "%s", STATUS[random() % (sizeof STATUS / sizeof *STATUS)]);
    lines[n++] = (Line){ L_BLOCKS, 7, "", "" };

    /* ---- drop the least important lines until they fit the height */
    while (n > H) {
        int worst = -1;
        for (int i = 0; i < n; i++) if (worst < 0 || lines[i].prio >= lines[worst].prio) worst = i;
        if (lines[worst].kind == L_HEADER) break;
        memmove(&lines[worst], &lines[worst + 1], sizeof(Line) * (size_t)(n - worst - 1));
        n--;
    }
    if (n > H) n = H;

    int labw = 0, infow = 0;
    for (int i = 0; i < n; i++) if (lines[i].kind == L_FIELD && (int)strlen(lines[i].label) > labw) labw = (int)strlen(lines[i].label);
    for (int i = 0; i < n; i++) { int w = info_width(&lines[i], labw); if (w > infow) infow = w; }

    /* ---- choose a layout */
    const int min_info = 26, gap = 3;
    int lh = 0, lw = 0, side = 0;
    int want = n > 12 ? n : 12;
    if (want > 20) want = 20;
    if (want > H) want = H;
    for (int h = want; h >= 7; h--) {
        int w = h * 2 + 1;
        if (W - w - gap >= (infow < min_info ? infow : min_info)) { lh = h; lw = w; side = 1; break; }
    }
    if (!side) {                            /* stacked: logo above the info */
        int h = H - n - 1;
        if (h > 14) h = 14;
        if (h > (W - 1) / 2) h = (W - 1) / 2;
        if (h >= 6) { lh = h; lw = h * 2 + 1; }
    }

    char *art = NULL;
    unsigned char *lvl = NULL;
    if (lh) {
        art = malloc((size_t)lh * lw);
        lvl = malloc((size_t)lh * lw);
        if (!art || !lvl) { free(art); free(lvl); art = NULL; lvl = NULL; lh = 0; side = 0; }
        else {
            Art a;
            art_init(&a);
            art_render(&a, 2.6, lh, lw, art, lvl);   /* a moment where the iris is open */
        }
    }

    if (side) {
        int total = lh > n ? lh : n;
        int loff = (total - lh) / 2, ioff = (total - n) / 2;
        int avail = W - lw - gap;
        for (int r = 0; r < total; r++) {
            int lr = r - loff, ir = r - ioff;
            if (lr >= 0 && lr < lh) print_logo_row(art + lr * lw, lvl + lr * lw, lw);
            else printf("%*s", lw, "");
            if (ir >= 0 && ir < n) { printf("%*s", gap, ""); print_info(&lines[ir], labw, avail); }
            putchar('\n');
        }
    } else {
        if (lh) {
            int pad = (W - lw) / 2 > 0 ? (W - lw) / 2 : 0;
            if (pad > 2) pad = 2;
            for (int r = 0; r < lh; r++) { printf("%*s", pad, ""); print_logo_row(art + r * lw, lvl + r * lw, lw); putchar('\n'); }
            putchar('\n');
        }
        for (int i = 0; i < n; i++) { print_info(&lines[i], labw, W); putchar('\n'); }
    }
    free(art);
    free(lvl);
    fflush(stdout);
    return 0;
}
