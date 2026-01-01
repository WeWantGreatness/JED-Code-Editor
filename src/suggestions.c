/*
 * suggestions.c - Fuzzy matching and suggestions overlay
 *
 * Handles fuzzy file/directory matching, search integration,
 * and the suggestions overlay UI.
 */

#include "jed.h"
#include "suggestions.h"
#include "search.h"
#include "tabs.h"
#include "terminal.h"
#include "file_browser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>
#include <time.h>

/* Active suggestion state for live completion */
static char **ActiveMatches = NULL;
static int ActiveMatchesN = 0;
static int ActiveMatchSel = 0;
static int ActiveMatchesPage = 0; /* pagination */
static int ActiveFilenameStart = -1; /* offset in E.command_buf where filename begins */
static int SuggestionsVisible = 0;
static int SuggestionMax = 8; /* default suggestion limit (within 5-10 per design) */
static int SuggestionPageSize = 8; /* default page size for suggestion overlay */
static const char *CurrentSearchDir = NULL; /* directory used for the most recent suggestion search */

/* Suggestion state accessors */
int suggestions_visible(void) { return SuggestionsVisible; }
int suggestions_count(void) { return ActiveMatchesN; }
int suggestions_selection(void) { return ActiveMatchSel; }
void suggestions_set_selection(int sel) { ActiveMatchSel = sel; }
int suggestions_page(void) { return ActiveMatchesPage; }
void suggestions_set_page(int page) { ActiveMatchesPage = page; }
int suggestions_filename_start(void) { return ActiveFilenameStart; }
int suggestions_page_size(void) { return SuggestionPageSize; }

/* Navigation helpers */
static int compute_page_size(void) {
    int ps = (ActiveFilenameStart < 0) ? (E.screenrows - 4) : ((E.screenrows - 4 > 3) ? (E.screenrows - 4) : SuggestionPageSize);
    if (ps < 3) ps = 3;
    return ps;
}

void suggestions_nav_down(void) {
    if (ActiveMatchesN <= 0) return;
    int ps = compute_page_size();
    ActiveMatchSel = (ActiveMatchSel + 1) % ActiveMatchesN;
    ActiveMatchesPage = ActiveMatchSel / ps;
}

void suggestions_nav_up(void) {
    if (ActiveMatchesN <= 0) return;
    int ps = compute_page_size();
    ActiveMatchSel = (ActiveMatchSel - 1 + ActiveMatchesN) % ActiveMatchesN;
    ActiveMatchesPage = ActiveMatchSel / ps;
}

void suggestions_nav_page_down(void) {
    if (ActiveMatchesN <= 0) return;
    int ps = compute_page_size();
    int pages = (ActiveMatchesN + ps - 1) / ps;
    ActiveMatchesPage = (ActiveMatchesPage + 1 < pages) ? ActiveMatchesPage + 1 : pages - 1;
    ActiveMatchSel = ActiveMatchesPage * ps;
}

void suggestions_nav_page_up(void) {
    if (ActiveMatchesN <= 0) return;
    int ps = compute_page_size();
    ActiveMatchesPage = (ActiveMatchesPage > 0) ? ActiveMatchesPage - 1 : 0;
    ActiveMatchSel = ActiveMatchesPage * ps;
}

/*
 * fuzzy_score - Simple fuzzy subsequence scorer
 * Returns -1 if not a subsequence, else higher is better.
 * Scoring heuristics: longer matched runs and smaller gaps give higher score;
 * matches at start or after '/','_','-' are rewarded.
 */
int fuzzy_score(const char *name, const char *pat) {
    if (!pat || !*pat) return 0;
    int n = (int)strlen(name); int m = (int)strlen(pat);
    int i = 0, j = 0;
    int score = 0; int last = -1; int consec = 0;
    while (i < n && j < m) {
        char cn = name[i]; char cp = pat[j];
        if (tolower((unsigned char)cn) == tolower((unsigned char)cp)) {
            int idx = i;
            int gap = (last == -1) ? idx : (idx - last - 1);
            /* base points for matching a char */
            int pts = 10;
            /* reward consecutive matches */
            if (last != -1 && idx == last + 1) { consec++; pts += 5 * consec; }
            else consec = 0;
            /* reward if match at start or after separator */
            if (idx == 0 || name[idx-1] == '/' || name[idx-1] == '_' || name[idx-1] == '-') pts += 8;
            /* penalize gaps */
            pts -= gap;
            score += pts;
            last = idx; j++; i++;
        } else {
            i++;
        }
    }
    if (j < m) return -1; /* not a subsequence */
    /* Slight boost for longer patterns matched */
    score += m * 2;
    return score;
}

/* Comparator for match sorting: higher score first, then directory-first, then case-insensitive name */
struct match_item { char *name; int score; };
static int match_cmp(const void *a, const void *b) {
    const struct match_item *A = (const struct match_item *)a;
    const struct match_item *B = (const struct match_item *)b;
    if (A->score != B->score) return B->score - A->score;
    int da = (A->name[strlen(A->name)-1] == '/');
    int db = (B->name[strlen(B->name)-1] == '/');
    if (da != db) return db - da;
    return strcasecmp(A->name, B->name);
}

char *normalize_display_path(const char *p) {
    if (!p) return NULL;
    if (p[0] == '.' && p[1] == '/') return strdup(p + 2);
    return strdup(p);
}

/*
 * get_fuzzy_matches - Get fuzzy matches for a pattern
 * Returns allocated array of strings (caller must free with free_string_array)
 */
char **get_fuzzy_matches(const char *dir, const char *pat, int max, int *out_n,
                         int recursive, int executable_only, int search_directories) {
    if (search_directories) {
        /* Try with max depth 6 first */
        int ndirs = 0; char **dirs = collect_dir_paths(dir, 6, &ndirs);
        struct match_item *matches = malloc(sizeof(struct match_item) * ndirs);
        int mc = 0;
        for (int i = 0; i < ndirs; i++) {
            int sc = -1;
            if (!pat || !*pat) {
                sc = 0; /* empty pattern matches everything */
            } else {
                const char *cmp;
                if (strchr(pat, '/')) cmp = dirs[i];
                else { const char *p = strrchr(dirs[i], '/'); cmp = p ? p+1 : dirs[i]; }
                if (strncasecmp(cmp, pat, strlen(pat)) == 0) {
                    sc = 10000 - (int)strlen(dirs[i]);
                }
            }
            if (sc >= 0) {
                matches[mc].name = dirs[i]; matches[mc].score = sc; mc++;
                dirs[i] = NULL;
            }
        }
        for (int i = 0; i < ndirs; i++) {
            if (dirs[i]) free(dirs[i]);
        }
        free(dirs);
        if (mc == 0) {
            /* No matches at depth 6, try depth 10 */
            ndirs = 0; dirs = collect_dir_paths(dir, 10, &ndirs);
            struct match_item *tmp = realloc(matches, sizeof(struct match_item) * ndirs);
            if (!tmp) { free(matches); matches = NULL; }
            else { matches = tmp; }
            mc = 0;
            for (int i = 0; i < ndirs; i++) {
                int sc = -1;
                if (!pat || !*pat) {
                    sc = 0;
                } else {
                    const char *cmp;
                    if (strchr(pat, '/')) cmp = dirs[i];
                    else { const char *p = strrchr(dirs[i], '/'); cmp = p ? p+1 : dirs[i]; }
                    if (strncasecmp(cmp, pat, strlen(pat)) == 0) {
                        sc = 10000 - (int)strlen(dirs[i]);
                    }
                }
                if (sc >= 0) {
                    matches[mc].name = dirs[i]; matches[mc].score = sc; mc++;
                    dirs[i] = NULL;
                }
            }
            for (int i = 0; i < ndirs; i++) {
                if (dirs[i]) free(dirs[i]);
            }
            free(dirs);
        }
        if (mc == 0) { free(matches); if (out_n) *out_n = 0; return NULL; }
        qsort(matches, mc, sizeof(struct match_item), match_cmp);
        int ret_n = (mc < max) ? mc : max;
        char **ret = malloc(sizeof(char*) * ret_n);
        for (int i = 0; i < ret_n; i++) ret[i] = normalize_display_path(matches[i].name);
        for (int i = 0; i < mc; i++) free(matches[i].name);
        free(matches);
        if (out_n) *out_n = ret_n;
        return ret;
    } else {
        int n = 0; char **entries = recursive ? recursive_dir_entries(dir, &n) : dir_entries(dir, &n);
        if (!entries || n == 0) { if (out_n) *out_n = 0; if (entries) free(entries); return NULL; }
        struct match_item *matches = malloc(sizeof(struct match_item) * n);
        int mc = 0;
        for (int i = 0; i < n; i++) {
            if (executable_only) {
                char fullpath[1024];
                if (snprintf(fullpath, sizeof(fullpath), "%s/%s", dir, entries[i]) >= (int)sizeof(fullpath)) continue;
                if (access(fullpath, X_OK) != 0) continue;
            }
            int sc = fuzzy_score(entries[i], pat);
            if (sc >= 0) {
                matches[mc].name = entries[i]; matches[mc].score = sc; mc++;
                entries[i] = NULL;
            }
        }
        for (int i = 0; i < n; i++) {
            if (entries[i]) free(entries[i]);
        }
        free(entries);
        if (mc == 0) { free(matches); if (out_n) *out_n = 0; return NULL; }
        qsort(matches, mc, sizeof(struct match_item), match_cmp);
        int ret_n = (mc < max) ? mc : max;
        char **ret = malloc(sizeof(char*) * ret_n);
        for (int i = 0; i < ret_n; i++) ret[i] = normalize_display_path(matches[i].name);
        for (int i = 0; i < mc; i++) free(matches[i].name);
        free(matches);
        if (out_n) *out_n = ret_n;
        return ret;
    }
}

void free_matches(char **m, int n) {
    if (!m) return;
    for (int i = 0; i < n; i++) free(m[i]);
    free(m);
}

/* Open file and jump to the given 1-based line number */
void open_file_and_seek(const char *fname, int lineno) {
    if (!fname) return;
    FILE *f = fopen(fname, "r"); if (!f) { snprintf(E.msg, sizeof(E.msg), "Cannot open %s", fname); E.msg_time = time(NULL); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return; }
    fread(buf, 1, sz, f); buf[sz] = '\0'; fclose(f);
    load_buffer_from_string(buf); free(buf);
    free(E.filename); E.filename = strdup(fname);
    save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
    set_language_from_filename(fname);
    /* set cursor to line */
    if (lineno < 1) lineno = 1;
    int content_rows = E.screenrows - 1; if (conf.show_tab_bar) content_rows -= 1; if (content_rows < 1) content_rows = 1;
    int max_line = (E.numrows > content_rows) ? E.numrows : content_rows;
    if (lineno > max_line) lineno = max_line;
    E.cy = lineno - 1; if (E.cy < 0) E.cy = 0; E.cx = 0; editorScroll();
    snprintf(E.msg, sizeof(E.msg), "Opened %s", fname); E.msg_time = time(NULL); E.welcome_visible = 0;
}

void clear_active_suggestions(void) {
    free_matches(ActiveMatches, ActiveMatchesN);
    ActiveMatches = NULL; ActiveMatchesN = 0; ActiveMatchSel = 0; ActiveFilenameStart = -1; SuggestionsVisible = 0;
}

/*
 * update_suggestions_from_command - Update suggestions based on E.command_buf
 * Shows suggestions if command is 'open', 'opent', 'find', 'run', or 'R'.
 */
void update_suggestions_from_command(void) {
    /* clear previous */
    clear_active_suggestions();
    const char *cmds[] = {"open", "opent"};
    for (int ci = 0; ci < (int)(sizeof(cmds)/sizeof(cmds[0])); ci++) {
        const char *kw = cmds[ci]; size_t kwlen = strlen(kw);
        if (E.command_len >= (int)kwlen && strncmp(E.command_buf, kw, kwlen) == 0) {
            if (E.command_len == (int)kwlen || E.command_buf[kwlen] == ' ') {
                int pos = (int)kwlen; while (pos < E.command_len && E.command_buf[pos] == ' ') pos++;
                /* pattern is remainder (may be empty) */
                char pat[512] = {0}; int plen = 0;
                if (pos < E.command_len) { plen = E.command_len - pos; if (plen > (int)sizeof(pat)-1) plen = (int)sizeof(pat)-1; memcpy(pat, &E.command_buf[pos], plen); pat[plen] = '\0'; }
                int n = 0;
                char **matches;
                if (pat[0] == '/') {
                    /* directory search from root */
                    char *new_pat = pat + 1;
                    matches = get_fuzzy_matches("/", new_pat, SuggestionMax, &n, 1, 0, 1);
                } else {
                    /* recursive file search from current directory (files only, not directories) */
                    matches = get_fuzzy_matches(".", pat, SuggestionMax, &n, 1, 0, 0);
                }
                if (n > 0) {
                    ActiveMatches = matches; ActiveMatchesN = n; ActiveMatchSel = 0; ActiveFilenameStart = pos; SuggestionsVisible = 1; return;
                } else {
                    clear_active_suggestions(); return;
                }
            }
        }
    }

    /* support `find` command: show search matches */
    const char *fkw = "find"; size_t fkwlen = strlen(fkw);
    if (E.command_len >= (int)fkwlen && strncmp(E.command_buf, fkw, fkwlen) == 0) {
        if (E.command_len > (int)fkwlen && E.command_buf[fkwlen] == ' ') {
            int pos = (int)fkwlen; while (pos < E.command_len && E.command_buf[pos] == ' ') pos++;
            char pat[512] = {0}; int plen = 0;
            if (pos < E.command_len) { plen = E.command_len - pos; if (plen > (int)sizeof(pat)-1) plen = (int)sizeof(pat)-1; memcpy(pat, &E.command_buf[pos], plen); pat[plen] = '\0'; }
            int n = 0;
            /* allow more results for search */
            char **matches = run_search(pat, 50, &n);
            if (n > 0) {
                ActiveMatches = matches; ActiveMatchesN = n; ActiveMatchSel = 0; ActiveFilenameStart = -1; SuggestionsVisible = 1; return;
            } else { clear_active_suggestions(); return; }
        }
    }

    /* support `run` command: show executable matches */
    const char *rkw = "run"; size_t rkwlen = strlen(rkw);
    if (E.command_len >= (int)rkwlen && strncmp(E.command_buf, rkw, rkwlen) == 0) {
        if (E.command_len == (int)rkwlen || E.command_buf[rkwlen] == ' ') {
            int pos = (int)rkwlen; while (pos < E.command_len && E.command_buf[pos] == ' ') pos++;
            char pat[512] = {0}; int plen = 0;
            if (pos < E.command_len) { plen = E.command_len - pos; if (plen > (int)sizeof(pat)-1) plen = (int)sizeof(pat)-1; memcpy(pat, &E.command_buf[pos], plen); pat[plen] = '\0'; }
            CurrentSearchDir = ".";
            int n = 0;
            char **matches = get_fuzzy_matches(".", pat, SuggestionMax, &n, 0, 1, 0);
            if (n > 0) {
                ActiveMatches = matches; ActiveMatchesN = n; ActiveMatchSel = 0; ActiveFilenameStart = pos; SuggestionsVisible = 1; return;
            } else {
                clear_active_suggestions(); return;
            }
        }
    }
    /* support `R` command: same as run */
    const char *rrkw = "R"; size_t rrkwlen = strlen(rrkw);
    if (E.command_len >= (int)rrkwlen && strncmp(E.command_buf, rrkw, rrkwlen) == 0) {
        if (E.command_len == (int)rrkwlen || E.command_buf[rrkwlen] == ' ') {
            int pos = (int)rrkwlen; while (pos < E.command_len && E.command_buf[pos] == ' ') pos++;
            char pat[512] = {0}; int plen = 0;
            if (pos < E.command_len) { plen = E.command_len - pos; if (plen > (int)sizeof(pat)-1) plen = (int)sizeof(pat)-1; memcpy(pat, &E.command_buf[pos], plen); pat[plen] = '\0'; }
            CurrentSearchDir = ".";
            int n = 0;
            char **matches = get_fuzzy_matches(".", pat, SuggestionMax, &n, 0, 1, 0);
            if (n > 0) {
                ActiveMatches = matches; ActiveMatchesN = n; ActiveMatchSel = 0; ActiveFilenameStart = pos; SuggestionsVisible = 1; return;
            } else {
                clear_active_suggestions(); return;
            }
        }
    }

    /* not a supported command: ensure hidden */
    clear_active_suggestions();
}

/* render suggestions overlay (non-blocking; drawn from refresh) */
void render_suggestions_overlay(void) {
    if (!SuggestionsVisible || ActiveMatchesN <= 0) return;
    if (!ActiveMatches) return; /* safety check */
    int n = ActiveMatchesN;
    int sel = ActiveMatchSel;
    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    int maxlen = 0; for (int i = 0; i < n; i++) { if (ActiveMatches[i]) { int l = visible_len(ActiveMatches[i]); if (l > maxlen) maxlen = l; } }
    int full_page = (ActiveFilenameStart < 0); /* full page for search */
    int boxw, boxh, sx, sy;
    if (full_page) {
        boxw = E.screencols;
        boxh = E.screenrows;
        sx = 0; sy = 0;
    } else {
        boxw = maxlen + 6; if (boxw > E.screencols) boxw = E.screencols;
        boxh = n + 4; if (boxh > E.screenrows) boxh = E.screenrows;
        sx = (E.screencols - boxw) / 2; sy = (E.screenrows - boxh) / 2;
    }
    /* clear box area */
    if (full_page) {
        write(STDOUT_FILENO, "\x1b[2J", 4); /* clear entire screen */
        write(STDOUT_FILENO, "\x1b[H", 3);  /* move to top-left */
    } else {
        for (int y = 0; y < boxh; y++) {
            char buf[128]; int ln = sy + y + 1;
            int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln, sx + 1);
            if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
            for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, " ", 1);
        }
    }
    /* title */
    char title[2048];
    if (ActiveFilenameStart < 0 && E.command_len > 0) {
        snprintf(title, sizeof(title), "Suggestions (%d) : \x1b[37m%s\x1b[0m", n, E.command_buf);
    } else {
        snprintf(title, sizeof(title), "Suggestions (%d)", n);
    }
    int col = full_page ? 1 : sx + 2; int ln = full_page ? 1 : sy + 1; char linebuf[512]; int pn = snprintf(linebuf, sizeof(linebuf), "\x1b[%d;%dH%s", ln, col, title); if (pn>0) write(STDOUT_FILENO, linebuf, (size_t)pn);
    /* list entries (with pagination) */
    int pageSize = full_page ? (E.screenrows - 4) : ((E.screenrows - 4 > 3) ? (E.screenrows - 4) : SuggestionPageSize); if (pageSize < 3) pageSize = 3;
    int pages = (n + pageSize - 1) / pageSize; if (ActiveMatchesPage >= pages) ActiveMatchesPage = pages ? pages - 1 : 0;
    int start = ActiveMatchesPage * pageSize; int end = start + pageSize; if (end > n) end = n;

    for (int idx = start, linei = 0; idx < end; idx++, linei++) {
        int ln2 = full_page ? (ln + 2 + linei) : (sy + 2 + linei);
        int col2 = full_page ? 1 : (sx + 2);
        char buf[512]; int rn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln2, col2);
        if (rn>0) write(STDOUT_FILENO, buf, (size_t)rn);
        int isSel = (idx == sel);
        if (isSel) write(STDOUT_FILENO, "\x1b[7m", 4);
        if (!ActiveMatches[idx]) { if (isSel) write(STDOUT_FILENO, "\x1b[m", 3); continue; }
        /* If this is a search result (ActiveFilenameStart < 0) print path in green */
        if (ActiveFilenameStart < 0) {
            const char *ent = ActiveMatches[idx]; const char *c1 = strchr(ent, ':');
            if (c1) {
                size_t plen = c1 - ent; write(STDOUT_FILENO, "\x1b[32m", 5); write(STDOUT_FILENO, ent, plen); write(STDOUT_FILENO, "\x1b[0m", 4);
                write(STDOUT_FILENO, c1, strlen(c1));
            } else {
                write(STDOUT_FILENO, ActiveMatches[idx], strlen(ActiveMatches[idx]));
            }
        } else {
            int is_dir = (ActiveMatches[idx][strlen(ActiveMatches[idx]) - 1] == '/');
            if (is_dir) write(STDOUT_FILENO, "\x1b[32m", 5);
            else write(STDOUT_FILENO, "\x1b[32m", 5);
            write(STDOUT_FILENO, ActiveMatches[idx], strlen(ActiveMatches[idx]));
            write(STDOUT_FILENO, "\x1b[0m", 4);
        }
        int pad = boxw - 4 - visible_len(ActiveMatches[idx]); if (pad > 0) { for (int p = 0; p < pad; p++) write(STDOUT_FILENO, " ", 1); }
        if (isSel) write(STDOUT_FILENO, "\x1b[m", 3);
    }
    /* footer showing page info */
    int foot_ln = full_page ? (E.screenrows) : (sy + boxh - 1);
    int foot_col = full_page ? 1 : (sx + 2);
    char foot[128]; int fp = snprintf(foot, sizeof(foot), "\x1b[%d;%dHPage %d/%d (%d results)", foot_ln, foot_col, ActiveMatchesPage + 1, pages ? pages : 1, n);
    if (fp > 0) write(STDOUT_FILENO, foot, (size_t)fp);
    /* position cursor and show it */
    write(STDOUT_FILENO, "\x1b[?25h", 6);
    if (E.mode == MODE_VIEW && ActiveFilenameStart < 0) {
        int cursor_col = col + visible_len(title);
        if (cursor_col < 1) cursor_col = 1;
        if (cursor_col > E.screencols) cursor_col = E.screencols;
        char cur[64]; int m = snprintf(cur, sizeof(cur), "\x1b[%d;%dH", ln, cursor_col);
        if (m > 0) write(STDOUT_FILENO, cur, (size_t)m);
    } else {
        int out_ln = full_page ? E.screenrows : (sy + boxh);
        int out_col = full_page ? E.screencols : (sx + 1);
        char cur[64]; int m = snprintf(cur, sizeof(cur), "\x1b[%d;%dH", out_ln, out_col);
        if (m > 0) write(STDOUT_FILENO, cur, (size_t)m);
    }
}

/* accept current active suggestion and insert into command buffer */
void accept_active_suggestion(void) {
    if (!SuggestionsVisible || ActiveMatchesN <= 0) return;
    if (!ActiveMatches) { clear_active_suggestions(); return; }
    int sel = ActiveMatchSel; if (sel < 0 || sel >= ActiveMatchesN) sel = 0;
    if (!ActiveMatches[sel]) { clear_active_suggestions(); return; }
    if (ActiveFilenameStart >= 0) {
        /* filename completion into command buffer */
        int addlen = (int)strlen(ActiveMatches[sel]);
        int pre = ActiveFilenameStart;
        int newlen = pre + addlen;
        /* detect if this match is a directory */
        char selpath[1024]; selpath[0] = '\0';
        const char *mname = ActiveMatches[sel];
        if (!mname) { clear_active_suggestions(); return; }
        if (mname[0] == '/') {
            strncpy(selpath, mname, sizeof(selpath)-1);
        } else {
            const char *base = CurrentSearchDir && *CurrentSearchDir ? CurrentSearchDir : ".";
            if (snprintf(selpath, sizeof(selpath), "%s/%s", base, mname) >= (int)sizeof(selpath)) selpath[0] = '\0';
        }
        struct stat st; int is_dir = 0;
        if (selpath[0] && stat(selpath, &st) == 0 && S_ISDIR(st.st_mode)) is_dir = 1;
        if (is_dir) {
            /* show directory prompt */
            char tmpn[512]; strncpy(tmpn, selpath, sizeof(tmpn)-1); tmpn[sizeof(tmpn)-1] = '\0';
            size_t tlen = strlen(tmpn); if (tlen > 0 && tmpn[tlen-1] == '/') tmpn[tlen-1] = '\0';
            char __tmpbuf[256]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
            if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
            int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "Directory '%s': \x1b[92m(o) Open\x1b[0m / \x1b[91m(d) Delete\x1b[0m / \x1b[94m(g) Change Directory\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tmpn);
            if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
            int dresp = 0;
            while (1) {
                int kk = readKey(); if (kk == -1) continue;
                if (kk == 'o' || kk == 'O' || kk == '\r' || kk == '\n') { dresp = 'o'; break; }
                if (kk == 'd' || kk == 'D') { dresp = 'd'; break; }
                if (kk == 'g' || kk == 'G') { dresp = 'g'; break; }
                if (kk == 'c' || kk == 'C' || kk == 27) { dresp = 'c'; break; }
            }
            __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
            if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
            clear_active_suggestions();
            if (dresp == 'c') { snprintf(E.msg, sizeof(E.msg), "Cancelled"); E.msg_time = time(NULL); E.command_len = 0; E.command_buf[0] = '\0'; return; }
            if (dresp == 'o') {
                if (chdir(selpath) == 0) {
                    show_file_browser();
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL);
                }
                E.command_len = 0; E.command_buf[0] = '\0'; return;
            }
            if (dresp == 'g') {
                if (chdir(selpath) == 0) {
                    char newcwd[512]; getcwd(newcwd, sizeof(newcwd)); snprintf(E.msg, sizeof(E.msg), "Changed directory to %s", newcwd); E.msg_time = time(NULL);
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL);
                }
                E.command_len = 0; E.command_buf[0] = '\0'; return;
            }
            if (dresp == 'd') {
                /* confirm delete */
                char __tmp2[256]; int __n2 = snprintf(__tmp2, sizeof(__tmp2), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__n2 > 0) write(STDOUT_FILENO, __tmp2, (size_t)__n2);
                int pn2 = snprintf(__tmp2, sizeof(__tmp2), "\x1b[93mDelete directory '%s'?\x1b[0m \x1b[92m(y)\x1b[0m\x1b[91m(N)\x1b[0m: ", tmpn);
                if (pn2 > 0) write(STDOUT_FILENO, __tmp2, (size_t)pn2);
                int y = 0; while (1) { int k2 = readKey(); if (k2 == -1) continue; if (k2=='y'||k2=='Y') { y = 1; break; } if (k2=='n'||k2=='N'||k2==27) { y = 0; break; } }
                __n2 = snprintf(__tmp2, sizeof(__tmp2), "\x1b[%d;1H\x1b[K", E.screenrows); if (__n2>0) write(STDOUT_FILENO, __tmp2, (size_t)__n2);
                if (!y) { snprintf(E.msg, sizeof(E.msg), "Delete cancelled"); E.msg_time = time(NULL); E.command_len = 0; E.command_buf[0] = '\0'; return; }
                if (rmdir(selpath) == 0) snprintf(E.msg, sizeof(E.msg), "Deleted directory %s", tmpn); else snprintf(E.msg, sizeof(E.msg), "rmdir failed: %s", strerror(errno));
                E.msg_time = time(NULL); E.command_len = 0; E.command_buf[0] = '\0'; return;
            }
        }
        /* not a directory: insert into command buffer */
        if (newlen + 1 < (int)sizeof(E.command_buf)) {
            memcpy(&E.command_buf[pre], ActiveMatches[sel], addlen);
            E.command_len = newlen; E.command_buf[E.command_len] = '\0';
        }
        clear_active_suggestions();
        return;
    }
    /* if ActiveFilenameStart < 0, treat matches as search results "path:lineno: snippet" */
    const char *entry = ActiveMatches[sel];
    if (!entry) { clear_active_suggestions(); return; }
    /* parse path and lineno */
    const char *p = entry;
    const char *c1 = strchr(p, ':'); if (!c1) { clear_active_suggestions(); return; }
    size_t pathlen = c1 - p;
    char pathbuf[512]; if (pathlen >= sizeof(pathbuf)) pathlen = sizeof(pathbuf)-1;
    memcpy(pathbuf, p, pathlen); pathbuf[pathlen] = '\0';
    const char *p2 = c1 + 1; const char *c2 = strchr(p2, ':'); int lineno = 1;
    if (c2) {
        char numbuf[32]; size_t nlen = c2 - p2; if (nlen >= sizeof(numbuf)) nlen = sizeof(numbuf)-1;
        memcpy(numbuf, p2, nlen); numbuf[nlen] = '\0'; lineno = atoi(numbuf);
    }
    /* check if file is already open in some tab */
    int already_open = 0;
    if (E.filename && strcmp(E.filename, pathbuf) == 0) {
        already_open = 1;
    } else {
        for (int i = 0; i < NumTabs; i++) {
            if (Tabs[i].name && strcmp(Tabs[i].name, pathbuf) == 0) {
                already_open = 1;
                if (CurTab != i) {
                    if (CurTab == -1) save_current_to_home();
                    CurTab = i;
                    load_tab_snapshot(i);
                }
                break;
            }
        }
    }
    if (already_open) {
        editorSeekLine(lineno);
        clear_active_suggestions();
        E.command_len = 0;
        E.command_buf[0] = '\0';
    } else {
        /* prompt to open */
        clear_active_suggestions();
        E.prompt_visible = 1;
        snprintf(E.prompt_message, sizeof(E.prompt_message), "File '%s' is not open. Open it?", pathbuf);
        snprintf(E.prompt_options, sizeof(E.prompt_options), "\x1b[1;92mo\x1b[0m: \x1b[92mcurrent tab\x1b[0m, \x1b[1;94mt\x1b[0m: \x1b[94mnew tab\x1b[0m, \x1b[1;93mc\x1b[0m: \x1b[93mcancel\x1b[0m");
        strcpy(E.pending_path, pathbuf);
        E.pending_lineno = lineno;
        E.command_len = 0;
        E.command_buf[0] = '\0';
    }
}
