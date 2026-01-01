/*
 * file_browser.c - File browser UI
 */

#include "jed.h"
#include <ctype.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>

/* ============================================================================
 * Directory Utilities
 * ============================================================================ */

/* Helper: case-insensitive directory-first sort for entries */
int alphasort_entries(const void *a, const void *b) {
    const char *const *pa = (const char *const *)a;
    const char *const *pb = (const char *const *)b;
    const char *A = *pa;
    const char *B = *pb;
    // put directories (ending with '/') before files
    int da = (A[strlen(A)-1] == '/');
    int db = (B[strlen(B)-1] == '/');
    if (da != db) return db - da; // directories first
    // case-insensitive compare
    return strcasecmp(A, B);
}

/* Return array of directory entries (names with trailing '/' for directories).
 * Caller must free returned array and strings. */
char **dir_entries(const char *dir, int *out_n) {
    char **entries = NULL; int nentries = 0;
    DIR *d = opendir(dir ? dir : ".");
    if (!d) { if (out_n) *out_n = 0; return NULL; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0) continue; // skip self
        char *name = NULL;
        struct stat st;
        if (stat(de->d_name, &st) == 0 && S_ISDIR(st.st_mode)) {
            int l = (int)strlen(de->d_name) + 2; name = malloc(l); if (!name) continue; snprintf(name, l, "%s/", de->d_name);
        } else {
            name = strdup(de->d_name);
        }
        if (!name) continue;
        char **n = realloc(entries, sizeof(char*) * (nentries + 1)); if (!n) { free(name); continue; }
        entries = n; entries[nentries++] = name;
    }
    closedir(d);
    if (nentries == 0) { if (out_n) *out_n = 0; return entries; }
    qsort(entries, nentries, sizeof(char*), alphasort_entries);
    if (out_n) *out_n = nentries;
    return entries;
}

/* Recursively collect directory entries (relative paths with trailing '/' for directories)
 * Caller must free returned array and strings. */
char **recursive_dir_entries(const char *dir, int *out_n) {
    char **entries = NULL; int nentries = 0;
    const char *base = dir ? dir : ".";
    // recursive collector
    void collect(const char *curpath) {
        DIR *d = opendir(curpath);
        if (!d) return;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            int plen = (int)strlen(curpath);
            int namelen = (int)strlen(de->d_name);
            int total = plen + 1 + namelen + 2; // include '/' and possible trailing '/' and NUL
            char *name = malloc(total);
            if (!name) continue;
            if (strcmp(curpath, ".") == 0) snprintf(name, total, "%s", de->d_name);
            else snprintf(name, total, "%s/%s", curpath, de->d_name);
            struct stat st;
            if (stat(name, &st) == 0 && S_ISDIR(st.st_mode)) {
                // append trailing '/'
                int l = (int)strlen(name);
                char *nname = realloc(name, l + 2);
                if (!nname) { free(name); continue; }
                name = nname; name[l] = '/'; name[l+1] = '\0';
                char **n = realloc(entries, sizeof(char*) * (nentries + 1)); if (!n) { free(name); continue; }
                entries = n; entries[nentries++] = name;
                // recurse
                char *subpath = NULL;
                if (strcmp(curpath, ".") == 0) subpath = strdup(de->d_name);
                else { subpath = malloc(plen + 1 + namelen + 1); if (subpath) snprintf(subpath, plen + 1 + namelen + 1, "%s/%s", curpath, de->d_name); }
                if (subpath) { collect(subpath); free(subpath); }
            } else {
                char **n = realloc(entries, sizeof(char*) * (nentries + 1)); if (!n) { free(name); continue; }
                entries = n; entries[nentries++] = name;
            }
        }
        closedir(d);
    }
    collect(base);
    if (nentries == 0) { if (out_n) *out_n = 0; return entries; }
    qsort(entries, nentries, sizeof(char*), alphasort_entries);
    if (out_n) *out_n = nentries;
    return entries;
}

/* Collect directory paths up to max_depth.
 * Returns up to 10000 directories as an array of strdup'd strings. */
char **collect_dir_paths(const char *base, int max_depth, int *out_n) {
    char **list = NULL; int count = 0;
    const int MAX_DIR_COLLECT = 10000; /* safety cap */

    void add_dir(const char *path) {
        if (count >= MAX_DIR_COLLECT) return;
        char **n = realloc(list, sizeof(char*) * (count + 1));
        if (!n) return;
        list = n;
        list[count] = strdup(path);
        if (list[count]) count++;
    }

    void recurse(const char *current, int depth) {
        if (depth >= max_depth) return;
        if (count >= MAX_DIR_COLLECT) return;
        DIR *d = opendir(current);
        if (!d) return;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (count >= MAX_DIR_COLLECT) break;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            char full[1024];
            if (snprintf(full, sizeof(full), "%s/%s", current, de->d_name) >= (int)sizeof(full)) continue;
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                add_dir(full);
                recurse(full, depth + 1);
            }
        }
        closedir(d);
    }

    recurse(base, 0);
    *out_n = count;
    return list;
}

/* ============================================================================
 * File Browser UI
 * ============================================================================ */

static int visible_index_for_len(const char *s, int vis) {
    if (!s || vis <= 0) return 0;
    int len = 0;
    int idx = 0;
    while (s[idx] && len < vis) {
        if (s[idx] == '\x1b' && s[idx + 1] == '[') {
            idx += 2;
            while (s[idx] && ((s[idx] >= '0' && s[idx] <= '9') || s[idx] == ';')) idx++;
            if (s[idx] == 'm') idx++;
            continue;
        }
        len++;
        idx++;
    }
    return idx;
}

void show_file_browser(void) {
    char **entries = NULL; int nentries = 0;
    char cwd[512]; getcwd(cwd, sizeof(cwd));
    // remember whether we started the browser from the welcome page; use this
    // to decide whether to restore the welcome page if the user cancels.
    int started_from_welcome = (E.welcome_visible || E.browser_from_welcome);
    /* clear browser_from_welcome to avoid stale state in later calls */
    E.browser_from_welcome = 0;
    // ensure other overlays (help) are hidden while browser is active
    E.help_visible = 0;
    int file_opened = 0;

    /* directory history stack: dir_history[0] is the initial directory, top is dir_history[dh_count-1]
     * When user enters a directory we push the new cwd; Backspace pops and returns to previous cwd.
     */
    char **dir_history = NULL; int dh_count = 0;
    // push initial cwd
    dir_history = realloc(dir_history, sizeof(char*) * (dh_count + 1)); if (dir_history) dir_history[dh_count++] = strdup(cwd);

    // helper to (re)populate entries for current directory
    auto_reload:
    if (entries) {
        for (int i = 0; i < nentries; i++) { free(entries[i]); }
        free(entries); entries = NULL;
    }
    nentries = 0;

    DIR *d = opendir(".");
    if (!d) { snprintf(E.msg, sizeof(E.msg), "Cannot open dir: %s", strerror(errno)); E.msg_time = time(NULL); return; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0) continue;
        // include ".." to go up
        char *name = NULL;
        struct stat st;
        if (stat(de->d_name, &st) == 0 && S_ISDIR(st.st_mode)) {
            int l = (int)strlen(de->d_name) + 2;
            name = malloc(l);
            if (!name) continue;
            snprintf(name, l, "%s/", de->d_name);
        } else {
            name = strdup(de->d_name);
        }
        if (!name) continue;
        char **n = realloc(entries, sizeof(char*) * (nentries + 1));
        if (!n) { free(name); continue; }
        entries = n;
        entries[nentries++] = name;
    }
    closedir(d);
    if (nentries == 0) { snprintf(E.msg, sizeof(E.msg), "(empty)"); E.msg_time = time(NULL); return; }
    qsort(entries, nentries, sizeof(char*), alphasort_entries);

    int page = 0;
    char selbuf[32] = {0}; int selpos = 0;
    while (1) {
        /* if terminal was resized, update dimensions and recompute page size */
        if (winch_received) { getWindowSize(); editorScroll(); editorRefreshScreen(); winch_received = 0; }
        int page_size = E.screenrows - 8; if (page_size < 3) page_size = 3;

        // clear underlying editor region (clear full screen to avoid leftover artifacts from editor content)
        for (int _ln = 1; _ln <= E.screenrows; _ln++) {
            char __tmp[64]; int __n = snprintf(__tmp, sizeof(__tmp), "\x1b[%d;1H\x1b[2K", _ln);
            if (__n > 0) write(STDOUT_FILENO, __tmp, (size_t)__n);
        }
        // draw overlay box
        int total_pages = (nentries + page_size - 1) / page_size;
        if (page >= total_pages) page = total_pages - 1;
        int start = page * page_size; int end = start + page_size; if (end > nentries) end = nentries;
        // compute maximum entry width
        int maxn = 0;
        for (int i = start; i < end; i++) { int l = (int)strlen(entries[i]); if (l > maxn) maxn = l; }
        // number of entries on this page affects number column width
        int entries_on_page = end - start;
        int numDigits = (entries_on_page > 0) ? snprintf(NULL, 0, "%d", entries_on_page) : 1;
        int local_prefix = numDigits + 3; // e.g. "NN) "
        // compute box width/height ensuring it can contain the widest entry and prompt
        int minBoxW = local_prefix + maxn + 4;
        int boxw = minBoxW;
        /*
         * If there's more horizontal space available than the minimum required,
         * prefer to use it so long paths/help text aren't unnecessarily
         * truncated. This makes the overlay expand when the terminal is
         * enlarged.
         */
        if (E.screencols > boxw) boxw = E.screencols;
        if (boxw > E.screencols) boxw = E.screencols; // still clamp as a safety
        // add an extra line so we can render two prompt lines (selection + help)
        int boxh = (end - start) + 5;
        if (boxh > E.screenrows - 4) boxh = E.screenrows - 4;
        int max_base = boxw - 3 - 1;
        if (max_base < 0) max_base = 0;
        // help text for second line: use the explicit parenthetical labels the user requested
        char promptBase[128];
        const char *fullPrompt = "\x1b[93mPgUp/PgDn\x1b[0m (page), \x1b[93mBackspace\x1b[0m (Back), \x1b[93mq/ESC\x1b[0m (cancel)";
        const char *shortPrompt = "\x1b[93mPgUp/Dn\x1b[0m (pg), \x1b[93mBS\x1b[0m (bk), \x1b[93mq\x1b[0m (can)";
        int fullVisible = visible_len(fullPrompt);
        int useShort = (fullVisible > max_base) ? 1 : 0;
        const char *chosenPrompt = useShort ? shortPrompt : fullPrompt;
        int chosenVisible = visible_len(chosenPrompt);
        int trunc_visible = (chosenVisible > max_base) ? max_base : chosenVisible;
        int trunc_index = visible_index_for_len(chosenPrompt, trunc_visible);
        snprintf(promptBase, sizeof(promptBase), "%.*s", trunc_index, chosenPrompt);

        int sx = 1; int sy = (E.screenrows - boxh) / 2; // left-align overlay so it covers editor gutter
        // background -- clear the whole box region to avoid leftover artifacts
        for (int y = 0; y < boxh; y++) {
            char buf[128]; int ln = sy + y + 1;
            int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln, sx + 1);
            if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
            for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, " ", 1);
        }
        // title (truncate if needed to fit)
        {
            char title[256]; int tn = snprintf(title, sizeof(title), "Files in %s (page %d/%d)", cwd, page+1, total_pages);
            if (tn > boxw - 6) title[boxw - 6] = '\0';
            char buf[256]; int ln = sy + 1; int col = sx + 3; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH%s", ln, col, title);
            if (n>0) write(STDOUT_FILENO, buf, (size_t)n);
            // clear remaining title line to avoid leftover chars from previous frames
            int title_len = (int)strlen(title);
            int remaining = boxw - (col - sx) - title_len - 1; if (remaining > 0) { for (int _i = 0; _i < remaining; _i++) write(STDOUT_FILENO, " ", 1); }
        }
        // list entries (number column is aligned, and entry names are truncated to fit)
        for (int i = start; i < end; i++) {
            int idx = i - start; int ln = sy + 2 + idx; int col = sx + 3;
            char numbuf[64]; int written = snprintf(numbuf, sizeof(numbuf), "\x1b[%d;%dH%*d) ", ln, col, numDigits, idx + 1);
            if (written > 0) write(STDOUT_FILENO, numbuf, (size_t)written);
            int nameCols = boxw - (col - sx) - (numDigits + 3);
            if (nameCols < 1) nameCols = 1;
            int is_dir = (entries[i][strlen(entries[i]) - 1] == '/');
            // color directories green and files yellow
            int lnwrite = (int)strlen(entries[i]); if (lnwrite > nameCols) lnwrite = nameCols;
            if (is_dir) write(STDOUT_FILENO, "\x1b[32m", 5);
            else write(STDOUT_FILENO, "\x1b[93m", 5);
            write(STDOUT_FILENO, entries[i], (size_t)lnwrite);
            // pad with spaces if the new name is shorter than the previous content
            int pad = nameCols - lnwrite; if (pad > 0) { for (int _p = 0; _p < pad; _p++) write(STDOUT_FILENO, " ", 1); }
            write(STDOUT_FILENO, "\x1b[0m", 4);
        }
        // prompt: two lines
        // 1) selection line (label + current selection)
        {
            int ln = sy + boxh - 2; int col = sx + 3;
            const char sel_label[] = "Select number: ";
            // write label in red
            char pbuf[256]; int n = snprintf(pbuf, sizeof(pbuf), "\x1b[%d;%dH\x1b[93m%s\x1b[0m", ln, col, sel_label);
            if (n>0) write(STDOUT_FILENO, pbuf, (size_t)n);
            // write selection (uncolored so typed digits are clear)
            int write_col = col + (int)strlen(sel_label);
            char sbuf[128]; int sn = snprintf(sbuf, sizeof(sbuf), "\x1b[%d;%dH%s", ln, write_col, selbuf);
            if (sn>0) write(STDOUT_FILENO, sbuf, (size_t)sn);
        }
        // 2) help line (PgUp/PgDn, Backspace behavior, q to cancel)
        {
            int ln = sy + boxh - 1; int col = sx + 3;
            char pbuf2[512]; int n2 = snprintf(pbuf2, sizeof(pbuf2), "\x1b[%d;%dH%s", ln, col, promptBase);
            if (n2>0) write(STDOUT_FILENO, pbuf2, (size_t)n2);
        }
        // move cursor to selection input area (on selection line)
        char cur[64]; int crow = sy + boxh - 2;
        int sel_label_len = (int)strlen("Select number: ");
        int curcol = sx + 3 + sel_label_len + (int)strlen(selbuf);
        if (curcol > sx + boxw - 2) curcol = sx + boxw - 2;
        int m = snprintf(cur, sizeof(cur), "\x1b[%d;%dH", crow, curcol);
        if (m>0) write(STDOUT_FILENO, cur, (size_t)m);

        // input handling
        int k = readKey(); if (k == -1) { continue; }
        if (k == 27 || k == 'q' || k == 'Q') { snprintf(E.msg, sizeof(E.msg), "Browser cancelled"); E.msg_time = time(NULL); break; }
        if (k == PAGE_DOWN) { if (page + 1 < total_pages) page++; selbuf[0] = '\0'; selpos = 0; continue; }
        if (k == PAGE_UP) { if (page > 0) page--; selbuf[0] = '\0'; selpos = 0; continue; }
        // Backspace now only deletes typed selection (if any); if nothing typed, behaves like go-back/cancel
        if (k == 127 || k == 8) {
            /* If there is a typed selection, delete a digit first (expected behavior).
             * Otherwise, if we have a directory history, go back. If we're at the
             * initial directory, do NOT immediately cancel on a single Backspace to
             * avoid accidental closure; instead show a hint (press q to cancel).
             */
            if (selpos > 0) { selpos--; selbuf[selpos] = '\0'; continue; }
            if (dh_count > 1) {
                // pop current
                free(dir_history[dh_count - 1]); dir_history[dh_count - 1] = NULL; dh_count--;
                // chdir to previous
                if (chdir(dir_history[dh_count - 1]) == 0) {
                    getcwd(cwd, sizeof(cwd));
                    // reset pagination and selection
                    page = 0; selbuf[0] = '\0'; selpos = 0;
                    goto auto_reload;
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL);
                    selbuf[0] = '\0'; selpos = 0; continue;
                }
            } else {
                /* At initial directory and no digits typed: show a hint instead of
                 * cancelling immediately (prevents accidental closure).
                 */
                snprintf(E.msg, sizeof(E.msg), "Press q or Esc to cancel the browser"); E.msg_time = time(NULL);
                continue;
            }
        }
        if (k >= '0' && k <= '9') { if (selpos < (int)sizeof(selbuf)-2) { selbuf[selpos++] = (char)k; selbuf[selpos] = '\0'; } continue; }
        if (k == '\r' || k == '\n') {
            if (selpos == 0) continue;
            int sel = atoi(selbuf); if (sel <= 0 || sel > (end - start)) { snprintf(E.msg, sizeof(E.msg), "Bad selection"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
            int selidx = start + sel - 1;
            
            // if directory, chdir and reload
            int is_dir = (entries[selidx][strlen(entries[selidx]) - 1] == '/');
            if (is_dir) {
                // directory selected: offer Open / Delete / Cancel, except for ".." which just goes up
                char tmp[512]; snprintf(tmp, sizeof(tmp), "%s", entries[selidx]); tmp[strlen(tmp)-1] = '\0';
                if (strcmp(tmp, "..") == 0) {
                    // special case: ".." just goes up without prompt
                    if (chdir(tmp) == 0) {
                        getcwd(cwd, sizeof(cwd));
                        char **nh = realloc(dir_history, sizeof(char*) * (dh_count + 1));
                        if (nh) { dir_history = nh; dir_history[dh_count++] = strdup(cwd); }
                        page = 0; selbuf[0] = '\0'; selpos = 0;
                        goto auto_reload;
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue;
                    }
                }
                char __tmpbuf[128]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "Directory '%s': \x1b[92m(o) Open\x1b[0m / \x1b[91m(d) Delete\x1b[0m / \x1b[94m(g) Change Directory\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tmp);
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
                if (dresp == 'c') { snprintf(E.msg, sizeof(E.msg), "Browse cancelled"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
                if (dresp == 'o') {
                    if (chdir(tmp) == 0) {
                        getcwd(cwd, sizeof(cwd));
                        char **nh = realloc(dir_history, sizeof(char*) * (dh_count + 1));
                        if (nh) { dir_history = nh; dir_history[dh_count++] = strdup(cwd); }
                        page = 0; selbuf[0] = '\0'; selpos = 0;
                        goto auto_reload;
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue;
                    }
                }
                if (dresp == 'g') {
                    if (chdir(tmp) == 0) {
                        char newcwd[512]; getcwd(newcwd, sizeof(newcwd));
                        snprintf(E.msg, sizeof(E.msg), "Changed directory to %s", newcwd);
                        E.msg_time = time(NULL);
                        break; // exit browser
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "Chdir failed: %s", strerror(errno)); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue;
                    }
                }
                if (dresp == 'd') {
                    // confirm delete
                    __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[93mDelete directory '%s'?\x1b[0m \x1b[92m(y)\x1b[0m\x1b[91m(N)\x1b[0m: ", tmp);
                    if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                    int y = 0; while (1) { int k2 = readKey(); if (k2 == -1) continue; if (k2=='y') { y = 1; break; } if (k2=='N' || k2==27) { y = 0; break; } }
                    __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    if (!y) { snprintf(E.msg, sizeof(E.msg), "Delete cancelled"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
                    if (rmdir(tmp) == 0) {
                        snprintf(E.msg, sizeof(E.msg), "Deleted directory %s", tmp);
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "rmdir failed: %s", strerror(errno));
                    }
                    E.msg_time = time(NULL);
                    selbuf[0] = '\0'; selpos = 0; goto auto_reload;
                }
            } else {
                // prompt user whether to open in current window or in a new tab
                char __tmpbuf[256]; int __tmpn;
                /* Clear the last one or two lines before drawing the prompt */
                if (E.screenrows > 1) __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[%d;1H\x1b[K", E.screenrows - 1, E.screenrows);
                else __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                // determine whether current buffer is unsaved
                int cur_unsaved = 0; char *curss_tmp = serialize_buffer(); if (curss_tmp) { if (!(E.saved_snapshot && strcmp(E.saved_snapshot, curss_tmp) == 0)) cur_unsaved = 1; free(curss_tmp); }
                int pn;
                /* Show the concise initial choices; defer save/discard confirmation until the user selects Current Tab. Include (d) Delete. */
                if (cur_unsaved) pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mOpen\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mas:\x1b[0m \x1b[94m(t) New Tab\x1b[0m / \x1b[92m(o) Current Tab\x1b[0m / \x1b[91m(d) Delete\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", entries[selidx]);
                else pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mOpen\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mas:\x1b[0m \x1b[94m(t) New Tab\x1b[0m / \x1b[92m(o) Current Tab\x1b[0m / \x1b[91m(d) Delete\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", entries[selidx]);
                if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                int resp = 0;
                while (1) {
                    int kk = readKey(); if (kk == -1) continue;
                    if (kk == 't' || kk == 'T' || kk == 'n' || kk == 'N') { resp = 't'; break; }
                    if (kk == 'o' || kk == 'O' || kk == '\r' || kk == '\n') { resp = 'o'; break; }
                    if (kk == 'd' || kk == 'D') { resp = 'd'; break; }
                    if (kk == 'c' || kk == 'C' || kk == 27) { resp = 'c'; break; }
                }
                // clear prompt line
                __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                if (resp == 'c') { snprintf(E.msg, sizeof(E.msg), "Open cancelled"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
                if (resp == 'd') {
                    // confirm delete
                    char __tmp2[128]; int __n2 = snprintf(__tmp2, sizeof(__tmp2), "\x1b[%d;1H\x1b[K\x1b[93mDelete '%s'?\x1b[0m \x1b[92m(y)\x1b[0m\x1b[91m(N)\x1b[0m: ", E.screenrows, entries[selidx]);
                    if (__n2 > 0) write(STDOUT_FILENO, __tmp2, (size_t)__n2);
                    int ok = 0; while (1) { int k2 = readKey(); if (k2 == -1) continue; if (k2=='y') { ok = 1; break; } if (k2=='N' || k2==27) { ok = 0; break; } }
                    __n2 = snprintf(__tmp2, sizeof(__tmp2), "\x1b[%d;1H\x1b[K", E.screenrows); if (__n2>0) write(STDOUT_FILENO, __tmp2, (size_t)__n2);
                    if (!ok) { snprintf(E.msg, sizeof(E.msg), "Delete cancelled"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
                    // perform unlink
                    if (access(entries[selidx], F_OK) == 0) {
                        if (unlink(entries[selidx]) == 0) {
                            // if we deleted the currently open file, switch similar to fn del
                            if (E.filename && strcmp(E.filename, entries[selidx]) == 0) {
                                if (NumTabs > 0) {
                                    int target = NumTabs - 1;
                                    if (switch_to_tab(target) == 0) {
                                        snprintf(E.msg, sizeof(E.msg), "Deleted %s; switched to tab %d", entries[selidx], target+2);
                                    } else {
                                        free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); E.welcome_visible = 1; snprintf(E.msg, sizeof(E.msg), "Deleted %s; opened empty buffer", entries[selidx]);
                                    }
                                } else {
                                    free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); snprintf(E.msg, sizeof(E.msg), "Deleted %s; opened empty buffer", entries[selidx]);
                                }
                            } else {
                                snprintf(E.msg, sizeof(E.msg), "Deleted %s", entries[selidx]);
                            }
                        } else {
                            snprintf(E.msg, sizeof(E.msg), "Delete failed: %s", strerror(errno));
                        }
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "No such file %s", entries[selidx]);
                    }
                    E.msg_time = time(NULL);
                    selbuf[0] = '\0'; selpos = 0; goto auto_reload;
                }
                if (resp == 't') { file_opened = 1; open_file_in_new_tab(entries[selidx]); break; }
                if (resp == 's') { save_to_file(NULL); file_opened = 1; open_file_in_current_window_no_push(entries[selidx]); break; }
                // resp == 'o' -> open in current window; if unsaved, this will discard unsaved changes
                if (resp == 'o') {
                    if (cur_unsaved) {
                        /* Ask for confirmation and offer save option to avoid accidental data loss */
                        int __pn;
                        if (E.screenrows > 3) {
                            /* four-line layout: message + three option lines */
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[1mCurrent file has unsaved changes:\x1b[0m", E.screenrows - 3);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K(s) \x1b[32mSave changes and open file\x1b[0m", E.screenrows - 2);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K(d) \x1b[91mDiscard unsaved changes and open file\x1b[0m", E.screenrows - 1);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K(c) \x1b[93mCancel\x1b[0m", E.screenrows);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                        } else if (E.screenrows > 1) {
                            /* two-line fallback */
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[1mCurrent file has unsaved changes:\x1b[0m", E.screenrows - 1);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K(s) \x1b[32mSave changes and open file\x1b[0m / (d) \x1b[91mDiscard unsaved changes and open file\x1b[0m / (c) \x1b[93mCancel\x1b[0m", E.screenrows);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                        } else {
                            /* single-line fallback */
                            __pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[93mCurrent file has unsaved changes.\x1b[0m \x1b[32m(s) Save changes and open file\x1b[0m / \x1b[91m(d) Discard unsaved changes and open file\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", E.screenrows);
                            if (__pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__pn);
                        }
                        int __r = 0;
                        while (1) {
                            int __kk = readKey(); if (__kk == -1) continue;
                            if (__kk == 's' || __kk == 'S') { __r = 's'; break; }
                            if (__kk == 'd' || __kk == 'D' || __kk == '\r' || __kk == '\n') { __r = 'd'; break; }
                            if (__kk == 'c' || __kk == 'C' || __kk == 27) { __r = 'c'; break; }
                        }
                        if (E.screenrows > 3) __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[%d;1H\x1b[K\x1b[%d;1H\x1b[K\x1b[%d;1H\x1b[K", E.screenrows - 3, E.screenrows - 2, E.screenrows - 1, E.screenrows);
                        else if (E.screenrows > 1) __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K\x1b[%d;1H\x1b[K", E.screenrows - 1, E.screenrows);
                        else __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        if (__r == 'c') { snprintf(E.msg, sizeof(E.msg), "Open cancelled"); E.msg_time = time(NULL); selbuf[0] = '\0'; selpos = 0; continue; }
                        if (__r == 's') { save_to_file(NULL); file_opened = 1; open_file_in_current_window_no_push(entries[selidx]); break; }
                        /* fallthrough for confirmed discard */
                    }
                    open_file_in_current_window_no_push(entries[selidx]);
                    file_opened = 1;
                    break;
                }
                break;
            }
        }
        // any other key resets selection buffer
        selbuf[0] = '\0'; selpos = 0;
    }
    for (int i = 0; i < nentries; i++) { free(entries[i]); }
    free(entries); entries = NULL; nentries = 0;
    // free directory history
    if (dir_history) {
        for (int i = 0; i < dh_count; i++) { free(dir_history[i]); }
        free(dir_history); dir_history = NULL; dh_count = 0;
    }
    if (started_from_welcome && !file_opened) {
        E.welcome_visible = 1;
        E.browser_from_welcome = 0;
    }
    // redraw editor
    editorRefreshScreen();
}
