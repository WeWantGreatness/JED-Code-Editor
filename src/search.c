/*
 * search.c - Search and pattern matching
 *
 * Provides ripgrep/grep-based code search with highlighting.
 */

#include "jed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/wait.h>

static void execvp_const(const char *file, const char *const argv[]) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-qual"
    execvp(file, (char *const *)argv);
#pragma GCC diagnostic pop
}

/*
 * run_search - Run ripgrep (rg) or grep and return results
 * Returns an array of strdup'd strings formatted as "path:lineno: snippet"
 * If the query is quoted ("...") a fixed-string exact match is used.
 */
char **run_search(const char *query, int max, int *out_n) {
    if (!query || !*query) { if (out_n) *out_n = 0; return NULL; }
    /* detect quoted exact match */
    int exact = 0; char qcopy[512]; size_t qlen = strlen(query);
    if (qlen >= 2 && query[0] == '"' && query[qlen-1] == '"') {
        exact = 1; size_t copylen = qlen - 2; if (copylen >= sizeof(qcopy)) copylen = sizeof(qcopy)-1; memcpy(qcopy, &query[1], copylen); qcopy[copylen] = '\0';
    } else {
        size_t copylen = qlen; if (copylen >= sizeof(qcopy)) copylen = sizeof(qcopy)-1; memcpy(qcopy, query, copylen); qcopy[copylen] = '\0';
    }

    int pfd[2]; if (pipe(pfd) == -1) { if (out_n) *out_n = 0; return NULL; }
    pid_t pid = fork();
    if (pid == -1) { close(pfd[0]); close(pfd[1]); if (out_n) *out_n = 0; return NULL; }
    if (pid == 0) {
        close(pfd[0]); if (dup2(pfd[1], STDOUT_FILENO) == -1) _exit(127); close(pfd[1]);
        if (exact) {
            char pattern[512];
            snprintf(pattern, sizeof(pattern), "\\<%s", qcopy);
            const char *argv[] = {"rg", "--no-heading", "--line-number", "--hidden", "--glob", "!.git", "-i", "-e", pattern, ".", NULL};
            execvp_const("rg", argv);
            const char *argv2[] = {"grep", "-RInE", "--exclude-dir=.git", pattern, ".", NULL};
            execvp_const("grep", argv2);
        } else {
            const char *argv[] = {"rg", "--no-heading", "--line-number", "--hidden", "--glob", "!.git", "-S", qcopy, ".", NULL};
            execvp_const("rg", argv);
            const char *argv2[] = {"grep", "-RIn", "--exclude-dir=.git", qcopy, ".", NULL};
            execvp_const("grep", argv2);
        }
        _exit(127);
    }

    close(pfd[1]); FILE *f = fdopen(pfd[0], "r"); if (!f) { close(pfd[0]); waitpid(pid, NULL, 0); if (out_n) *out_n = 0; return NULL; }
    int capacity = (max > 0) ? (max + 1) : 64; char **results = malloc(sizeof(char*) * capacity); int n = 0;
    if (!results) { fclose(f); waitpid(pid, NULL, 0); if (out_n) *out_n = 0; return NULL; }
    char buf[1024]; while (fgets(buf, sizeof(buf), f)) {
        if (n >= max) break;
        /* trim newline */
        size_t L = strlen(buf); while (L > 0 && (buf[L-1] == '\n' || buf[L-1] == '\r')) buf[--L] = '\0';
        /* parse path:lineno:rest */
        const char *p1 = strchr(buf, ':'); if (!p1) continue;
        size_t pathlen = p1 - buf; const char *p2 = strchr(p1 + 1, ':'); if (!p2) continue;
        char path[512]; size_t plen = (pathlen < sizeof(path)-1) ? pathlen : (sizeof(path)-1); memcpy(path, buf, plen); path[plen] = '\0';
        char linenobuf[32]; size_t llen = p2 - (p1 + 1); if (llen >= sizeof(linenobuf)) llen = sizeof(linenobuf)-1; memcpy(linenobuf, p1+1, llen); linenobuf[llen] = '\0';
        int lineno = atoi(linenobuf);
        const char *rest = p2 + 1;
        /* find match in rest and highlight */
        char snippet[512]; const char *matchloc = NULL;
        /* case-insensitive search for the query */
        const char *r = rest; size_t ql = strlen(qcopy);
        while (*r) {
            size_t i; for (i = 0; i < ql; i++) {
                char a = r[i]; char b = qcopy[i]; if (!a) { i = ql; break; }
                if (tolower((unsigned char)a) != tolower((unsigned char)b)) break;
            }
            if (i == ql) { matchloc = r; break; }
            r++;
        }
        if (matchloc) {
            /* ensure match is at word-start when exact quoted query is used */
            if (exact) {
                const char *search = rest; const char *ml = NULL;
                while ((ml = strstr(search, qcopy)) != NULL) {
                    int before = (int)(ml - rest);
                    if (before == 0 || !(isalnum((unsigned char)rest[before-1]) || rest[before-1] == '_')) { matchloc = ml; break; }
                    search = ml + 1;
                }
                if (!matchloc) { /* no suitable word-start match */; }
            }
            if (!matchloc) continue;
            /* build context around match (50 chars each side) */
            int before = (int)(matchloc - rest);
            int start = before - 50; if (start < 0) start = 0;
            int matchlen = strlen(qcopy);
            int restlen = (int)strlen(rest);
            int end = before + matchlen + 50; if (end > restlen) end = restlen;
            int outlen = end - start; if (outlen >= (int)sizeof(snippet)-1) outlen = (int)sizeof(snippet)-5;
            if (start > 0) { snprintf(snippet, sizeof(snippet), "...%.*s", outlen, rest + start); } else { snprintf(snippet, sizeof(snippet), "%.*s", outlen, rest + start); }
            /* now find position within snippet to highlight */
            int pos = 0; int found = 0;
            const char *rr = snippet; size_t ql2 = strlen(qcopy);
            while (*rr) {
                size_t i; for (i = 0; i < ql2; i++) {
                    char a = rr[i]; char b = qcopy[i]; if (!a) { i = ql2; break; }
                    if (tolower((unsigned char)a) != tolower((unsigned char)b)) break;
                }
                if (i == ql2) { pos = rr - snippet; found = 1; break; }
                rr++;
            }
            if (found) {
                char out[700]; snprintf(out, sizeof(out), "%.*s\x1b[1;30;42m%.*s\x1b[0m%.*s",
                    pos, snippet,
                    (int)strlen(qcopy), snippet + pos,
                    (int)(strlen(snippet) - pos - strlen(qcopy)), snippet + pos + strlen(qcopy));
                char full[2048];
                const char *display_path = path;
                if (display_path[0] == '.' && display_path[1] == '/') display_path += 2;
                snprintf(full, sizeof(full), "%s:%d: %s", display_path, lineno, out);
                /* Sanitize snippet by removing control characters */
                for (char *p = full; *p; p++) {
                    unsigned char uc = (unsigned char)*p;
                    if (uc != '\t' && uc != '\n' && uc != '\r' && (uc < 32 || uc == 127)) {
                        *p = ' ';
                    }
                }
                char *dup = strdup(full);
                if (dup) results[n++] = dup;
                continue;
            }
        }
        /* fallback: include trimmed rest */
        char out[700]; if (L > 600) { buf[597] = '.'; buf[598] = '.'; buf[599] = '.'; buf[600] = '\0'; }
        snprintf(out, sizeof(out), "%s", buf);
        /* sanitize fallback */
        for (char *p = out; *p; p++) { unsigned char uc = (unsigned char)*p; if (uc != '\t' && uc != '\n' && uc != '\r' && (uc < 32 || uc == 127)) *p = ' '; }
        char *dup = strdup(out);
        if (dup) results[n++] = dup;
    }
    fclose(f); waitpid(pid, NULL, 0);
    if (n == 0) { free(results); if (out_n) *out_n = 0; return NULL; }
    if (out_n) *out_n = n;
    return results;
}
