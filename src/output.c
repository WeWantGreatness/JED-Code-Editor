/*
 * output.c - Output pane management for jed editor
 * 
 * Handles build output display, error parsing, and log colorization.
 */

#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>

#include "jed.h"
#include "output.h"

/* External tab variables for error location matching */
extern struct Tab *Tabs;
extern int NumTabs;

void output_clear(void) {
    if (E.output_lines) {
        for (int i = 0; i < E.output_n; i++) free(E.output_lines[i]);
        free(E.output_lines); E.output_lines = NULL;
    }
    if (E.output_raw_lines) {
        for (int i = 0; i < E.output_n; i++) free(E.output_raw_lines[i]);
        free(E.output_raw_lines); E.output_raw_lines = NULL;
    }
    E.output_n = 0; E.output_scroll = 0; E.output_sel = 0;
}

/* Simple colorization for display only (log file remains raw) */
static char *colorize_line_for_display(const char *line) {
    if (!line) return NULL;
    const char *RED = "\x1b[31m"; const char *YEL = "\x1b[33m"; const char *MAG = "\x1b[35m"; const char *CYAN = "\x1b[36m"; const char *RESET = "\x1b[0m";
    /* prefer case-insensitive search if available */
    if (strcasestr(line, "error:")) {
        size_t n = strlen(line) + 32; char *buf = malloc(n); if (!buf) return strdup(line); snprintf(buf, n, "%s%s%s", RED, line, RESET); return buf;
    } else if (strcasestr(line, "warning:")) {
        size_t n = strlen(line) + 32; char *buf = malloc(n); if (!buf) return strdup(line); snprintf(buf, n, "%s%s%s", YEL, line, RESET); return buf;
    } else if (strstr(line, "Run skipped:")) {
        size_t n = strlen(line) + 32; char *buf = malloc(n); if (!buf) return strdup(line); snprintf(buf, n, "%s%s%s", MAG, line, RESET); return buf;
    }
    /* for man pages, color section headers (short all-uppercase lines) */
    if (E.output_mode == 1) {
        size_t len = strlen(line);
        if (len > 0 && len < 20) {
            int all_upper = 1;
            for (size_t i = 0; i < len; i++) {
                if (!isupper((unsigned char)line[i]) && !isspace((unsigned char)line[i])) { all_upper = 0; break; }
            }
            if (all_upper) {
                size_t n = len + 32; char *buf = malloc(n); if (!buf) return strdup(line); snprintf(buf, n, "%s%s%s", CYAN, line, RESET); return buf;
            }
        }
    }
    return strdup(line);
}

void output_append_colored_line(const char *rawline) {
    if (!rawline) return;
    /* trim trailing newline */
    size_t L = strlen(rawline);
    while (L > 0 && (rawline[L-1] == '\n' || rawline[L-1] == '\r')) L--;
    /* store raw */
    char *raw = malloc(L + 1); if (!raw) return; memcpy(raw, rawline, L); raw[L] = '\0';
    char **rn = realloc(E.output_raw_lines, sizeof(char*) * (E.output_n + 1)); if (!rn) { free(raw); return; }
    E.output_raw_lines = rn; E.output_raw_lines[E.output_n] = raw;
    /* store colorized */
    char *c = colorize_line_for_display(raw);
    char *col = c ? c : strdup(raw);
    char **n = realloc(E.output_lines, sizeof(char*) * (E.output_n + 1)); if (!n) { free(col); if (c) free(c); return; }
    E.output_lines = n; E.output_lines[E.output_n++] = col;
    /* bound lines to avoid unbounded growth (keep last 5000) */
    if (E.output_n > 5000) {
        free(E.output_raw_lines[0]); free(E.output_lines[0]);
        memmove(E.output_raw_lines, E.output_raw_lines + 1, sizeof(char*) * (E.output_n - 1));
        memmove(E.output_lines, E.output_lines + 1, sizeof(char*) * (E.output_n - 1));
        E.output_n--;
        char **rr = realloc(E.output_raw_lines, sizeof(char*) * E.output_n); if (rr) E.output_raw_lines = rr;
        char **r = realloc(E.output_lines, sizeof(char*) * E.output_n); if (r) E.output_lines = r;
        if (E.output_scroll > 0) E.output_scroll--;
        if (E.output_sel > 0) E.output_sel--;
    }
}

/* Load the appropriate log file into the in-memory output pane if it changed. */
void output_load_last_log(void) {
    const char *path = (E.output_mode == 1) ? "config/last_man.log" : "config/last_build.log";
    struct stat st;
    if (stat(path, &st) != 0) return; /* no file */
    if (E.output_last_mtime != 0 && E.output_last_mtime == st.st_mtime && E.output_n > 0) return; /* no change */
    FILE *f = fopen(path, "r"); if (!f) return;
    output_clear();
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        output_append_colored_line(line);
    }
    fclose(f);
    E.output_last_mtime = st.st_mtime;
    /* auto-select the first error line (if any), otherwise default to top */
    E.output_scroll = 0; E.output_sel = 0;
    for (int idx = 0; idx < E.output_n; idx++) {
        char pth[512]; int ln = 0, cn = 0;
        if (parse_error_location(E.output_raw_lines[idx], pth, sizeof(pth), &ln, &cn)) { E.output_sel = idx; E.output_scroll = idx; break; }
    }
}

/* Append a raw (uncolored) line to the on-disk log, flush and fsync so it's durable */
void output_write_raw_to_log(const char *line) {
    if (!line) return;
    mkdir("config", 0755); /* best-effort ensure dir exists */
    FILE *f = fopen("config/last_build.log", "a"); if (!f) return;
    fputs(line, f); fputs("\n", f);
    fflush(f); fsync(fileno(f)); fclose(f);
    /* Force next render to reload from disk */
    E.output_last_mtime = 0;
}

/* Strip ANSI escape sequences and other control characters from a string into a buffer.
   Returns the number of characters written (not including terminating NUL). */
int strip_ansi(const char *in, char *out, int outlen) {
    if (!in || !out || outlen <= 0) return 0;
    int oi = 0; const unsigned char *p = (const unsigned char*)in;
    while (*p && oi < outlen - 1) {
        if (*p == 0x1b) {
            /* skip ANSI CSI sequences: ESC '[' ... alpha */
            p++;
            if (*p == '[') {
                p++;
                while (*p && oi < outlen - 1) {
                    if ((*p >= '@' && *p <= '~')) { p++; break; }
                    p++;
                }
                continue;
            }
            /* skip other ESC sequences roughly */
            while (*p && *p != 'm' && *p != '[' && oi < outlen - 1) p++;
            if (*p) p++;
            continue;
        }
        /* drop control characters (except tab and space) */
        if (*p < 32 && *p != '\t' && *p != '\n') { p++; continue; }
        out[oi++] = (char)*p++;
    }
    out[oi] = '\0'; return oi;
}

int parse_error_location(const char *line, char *path, int pathlen, int *lineno, int *colno) {
    if (!line || !path || !lineno) return 0;
    /* check for Python format: File "path", line lineno */
    if (strstr(line, "File \"") == line) {
        const char *quote1 = strchr(line, '"');
        if (quote1) {
            const char *quote2 = strchr(quote1 + 1, '"');
            if (quote2) {
                int plen = (int)(quote2 - quote1 - 1);
                if (plen > 0 && plen < pathlen) {
                    memcpy(path, quote1 + 1, plen);
                    path[plen] = '\0';
                    const char *line_str = strstr(quote2, ", line ");
                    if (line_str) {
                        int ln;
                        if (sscanf(line_str + 7, "%d", &ln) == 1) {
                            *lineno = ln;
                            if (colno) *colno = 0;
                            return 1;
                        }
                    }
                }
            }
        }
    }
    const char *p = line;
    while (*p) {
        /* look for ':' then digits */
        const char *c = strchr(p, ':'); if (!c) break;
        /* ensure there is at least one digit after ':' */
        const char *d = c + 1; if (!isdigit((unsigned char)*d)) { p = c + 1; continue; }
        /* backtrack to start of path token */
        const char *s = c - 1; while (s > line && *s != ' ' && *s != '\t' && *s != '(' && *s != '"') s--; if (s != line) s++;
        int plen = (int)(c - s);
        if (plen <= 0 || plen >= pathlen) { p = c + 1; continue; }
        /* copy path candidate */
        char cand[512]; int cp = plen < (int)sizeof(cand)-1 ? plen : (int)sizeof(cand)-1; memcpy(cand, s, cp); cand[cp] = '\0';
        /* sanitize candidate: strip ANSI/control chars and trim whitespace */
        char tmpcand[512]; strip_ansi(cand, tmpcand, sizeof(tmpcand));
        char *tc = tmpcand; while (*tc && (unsigned char)*tc <= 32) tc++;
        size_t tl = strlen(tc); while (tl > 0 && (unsigned char)tc[tl-1] <= 32) tc[--tl] = '\0';
        /* move cleaned string back into cand for existing checks */
        if (tc != tmpcand) memmove(cand, tc, tl + 1); else strncpy(cand, tmpcand, sizeof(cand)-1), cand[sizeof(cand)-1] = '\0';
        /* parse number after ':' */
        int ln = 0; int col = 0; int consumed = 0;
        if (sscanf(c + 1, "%d%n", &ln, &consumed) != 1) { p = c + 1; continue; }
        const char *after = c + 1 + consumed;
        if (*after == ':') {
            int cc = 0; int cons2 = 0; if (sscanf(after + 1, "%d%n", &cc, &cons2) == 1) { col = cc; after = after + 1 + cons2; }
        }
        /* If current buffer was the one built/selected, prefer it when basenames match */
        if (E.filename && E.filename[0]) {
            char *bn = strrchr(E.filename, '/'); const char *efn = bn ? bn + 1 : E.filename;
            if (strcmp(efn, cand) == 0 || strcmp(E.filename, cand) == 0) {
                strncpy(path, E.filename, pathlen-1); path[pathlen-1] = '\0'; *lineno = ln; if (colno) *colno = col; return 1;
            }
        }
        /* verify the path exists (attempt) — try as-is and also try relative path (same dir) */
        if (access(cand, R_OK) == 0) { strncpy(path, cand, pathlen-1); path[pathlen-1] = '\0'; *lineno = ln; if (colno) *colno = col; return 1; }
        /* try trimming leading './' */
        if (strncmp(cand, "./", 2) == 0) {
            if (access(cand + 2, R_OK) == 0) { strncpy(path, cand + 2, pathlen-1); path[pathlen-1] = '\0'; *lineno = ln; if (colno) *colno = col; return 1; }
        }
        /* maybe path is relative without dir; try as basename matching in cwd */
        DIR *dirp = opendir("."); if (dirp) {
            struct dirent *de; while ((de = readdir(dirp))) {
                if (strcmp(de->d_name, cand) == 0) { strncpy(path, de->d_name, pathlen-1); path[pathlen-1] = '\0'; closedir(dirp); *lineno = ln; if (colno) *colno = col; return 1; }
            }
            closedir(dirp);
        }
        /* also try matching against open tabs (full path or basename) */
        if (Tabs) {
            for (int t = 0; t < NumTabs; t++) {
                if (!Tabs[t].name) continue;
                const char *tn = Tabs[t].name;
                if (strcmp(tn, cand) == 0) { strncpy(path, tn, pathlen-1); path[pathlen-1] = '\0'; *lineno = ln; if (colno) *colno = col; return 1; }
                char *bn = strrchr(tn, '/'); const char *bname = bn ? bn + 1 : tn;
                if (strcmp(bname, cand) == 0) { strncpy(path, tn, pathlen-1); path[pathlen-1] = '\0'; *lineno = ln; if (colno) *colno = col; return 1; }
            }
        }
        p = c + 1;
    }
    return 0;
}

/* Heuristic: detect man page section headers like "NAME", "SYNOPSIS", "DESCRIPTION", "SEE ALSO". */
int is_man_header(const char *line) {
    if (!line) return 0;
    /* trim */
    const char *s = line; while (*s && (unsigned char)*s <= 32) s++;
    int len = (int)strlen(s);
    while (len > 0 && (unsigned char)s[len-1] <= 32) len--;
    if (len <= 0 || len > 80) return 0;
    int has_alpha = 0; int bad = 0;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (isalpha(c)) { if (!isupper(c)) { bad = 1; break; } has_alpha = 1; }
        else if (c == ' ' || c == '-' || c == '/' || c == '(' || c == ')' || isdigit(c) || c == '.' || c == ',') continue;
        else { bad = 1; break; }
    }
    return (!bad && has_alpha);
}
