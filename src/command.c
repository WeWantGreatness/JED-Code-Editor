/* command.c - Command execution and parsing
 *
 * This module handles the main command interpreter for the editor's command mode.
 * Commands can be typed in VIEW mode and executed with Enter.
 */

#define _GNU_SOURCE
#include "command.h"
#include "jed.h"
#include "terminal.h"
#include "undo.h"
#include "tabs.h"
#include "buffer.h"
#include "file.h"
#include "clipboard.h"
#include "output.h"
#include "build.h"
#include "file_browser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <ctype.h>
#include <sys/stat.h>
#include <limits.h>

/* External references */
extern struct Editor E;
extern struct JedConfig conf;
extern int CurTab;
extern int NumTabs;
extern struct Tab *Tabs;
extern struct Tab HomeTab;
extern int HaveHomeTab;

/* Forward declarations for functions in other modules */
void editorRefreshScreen(void);
void editorScroll(void);
void set_language_from_filename(const char *fname);
void run_embedded_terminal(void);
int run_command_in_pty(const char *shell_cmd, FILE *out);

void clear_current_highlight(void) {
    if (E.current_highlight) {
        free(E.current_highlight);
        E.current_highlight = NULL;
        snprintf(E.msg, sizeof(E.msg), "Highlight cleared");
        E.msg_time = time(NULL);
    }
}
/* Case-insensitive helpers for highlight matching */
const char *strchr_icase(const char *s, char c) {
    if (!s) return NULL;
    unsigned char lc = (unsigned char)tolower((unsigned char)c);
    for (; *s; s++) {
        if ((unsigned char)tolower((unsigned char)*s) == lc) return s;
    }
    return NULL;
}

const char *strstr_icase(const char *hay, const char *needle) {
    if (!hay || !needle) return NULL;
    size_t nlen = strlen(needle);
    if (nlen == 0) return hay;
    for (; *hay; hay++) {
        if ((unsigned char)tolower((unsigned char)*hay) == (unsigned char)tolower((unsigned char)needle[0])) {
            size_t i; for (i = 1; i < nlen; i++) {
                if (hay[i] == '\0') break;
                if ((unsigned char)tolower((unsigned char)hay[i]) != (unsigned char)tolower((unsigned char)needle[i])) break;
            }
            if (i == nlen) return hay;
        }
    }
    return NULL;
}

/* Toggle comment on a list of 1-based lines. Uses // by default. */
static void toggle_comment_on_lines(int *list, int cnt) {
    if (!list || cnt <= 0) return;
    const char *tok = "// "; size_t tlen = strlen(tok);
    int all_have = 1;
    for (int k = 0; k < cnt; k++) {
        int ln = list[k]; if (ln < 1 || ln > E.numrows) continue;
        if (strncmp(E.rows[ln-1], tok, tlen) != 0) { all_have = 0; break; }
    }
    save_snapshot();
    for (int k = 0; k < cnt; k++) {
        int ln = list[k]; if (ln < 1 || ln > E.numrows) continue;
        char *r = E.rows[ln-1]; if (all_have) {
            if (strncmp(r, tok, tlen) == 0) {
                size_t L = strlen(r) - tlen; memmove(r, r + tlen, L + 1);
            }
        } else {
            size_t L = strlen(r);
            char *nr = malloc(L + tlen + 1); if (!nr) die("malloc");
            memcpy(nr, tok, tlen); memcpy(nr + tlen, r, L + 1);
            free(E.rows[ln-1]); E.rows[ln-1] = nr;
        }
    }
    snprintf(E.msg, sizeof(E.msg), "%s %d lines", all_have ? "Uncommented" : "Commented", cnt); E.msg_time = time(NULL);
    editorScroll(); save_snapshot();
}

// helper: delete line at index (0-based)
static void delete_line_at(int idx) {
    if (idx < 0 || idx >= E.numrows) return;
    free(E.rows[idx]);
    memmove(&E.rows[idx], &E.rows[idx+1], sizeof(char*) * (E.numrows - idx - 1));
    E.numrows--;
    if (E.numrows == 0) editorAppendRow("");
    if (E.cy >= E.numrows) E.cy = E.numrows - 1;
    if (E.cy < 0) E.cy = 0;
}

static void delete_last_words(int n) {
    if (n <= 0) return;
    char *row = E.rows[E.cy];
    int len = (int)strlen(row);
    if (len == 0) return;
    // find the last n words
    int word_count = 0;
    int pos = len - 1;
    // skip trailing whitespace
    while (pos >= 0 && (row[pos] == ' ' || row[pos] == '\t')) pos--;
    while (pos >= 0 && word_count < n) {
        // skip non-whitespace (word)
        while (pos >= 0 && row[pos] != ' ' && row[pos] != '\t') pos--;
        word_count++;
        // skip whitespace
        while (pos >= 0 && (row[pos] == ' ' || row[pos] == '\t')) pos--;
    }
    if (word_count < n) pos = -1; // delete all if not enough words
    int new_len = pos + 1;
    if (new_len < 0) new_len = 0;
    row[new_len] = '\0';
    E.cx = new_len;
    if (E.cx > len) E.cx = len; // shouldn't happen
    editorScroll();
}

static void delete_first_words(int n) {
    if (n <= 0) return;
    char *row = E.rows[E.cy];
    int len = (int)strlen(row);
    if (len == 0) return;
    // find the first n words
    int word_count = 0;
    int pos = 0;
    // skip leading whitespace
    while (pos < len && (row[pos] == ' ' || row[pos] == '\t')) pos++;
    while (pos < len && word_count < n) {
        // skip word
        while (pos < len && row[pos] != ' ' && row[pos] != '\t') pos++;
        word_count++;
        // skip whitespace
        while (pos < len && (row[pos] == ' ' || row[pos] == '\t')) pos++;
    }
    if (word_count < n) pos = len; // delete all
    // shift the rest
    memmove(row, row + pos, len - pos + 1);
    E.cx = 0;
    editorScroll();
}

// parse a positive integer from s[pos], update pos via *pidx; return -1 if no digits
int parse_number_at(const char *s, int *pidx) {
    int i = *pidx;
    int val = 0;
    int found = 0;
    while (s[i] && isdigit((unsigned char)s[i])) {
        found = 1;
        val = val * 10 + (s[i] - '0');
        i++;
    }
    if (!found) return -1;
    *pidx = i;
    return val;
}

// parse a list like "1-5,7,9" starting at s[pos]; returns a malloc'd array of ints in *out (1-based indices), count in *outc
// updates *pidx to new position; returns 0 on success, -1 on error
int parse_line_list(const char *s, int *pidx, int **out, int *outc) {
    int i = *pidx;
    int *arr = NULL; int cnt = 0;
    while (s[i]) {
        if (!isdigit((unsigned char)s[i])) break;
        // parse first number
        int a = 0; int b = 0;
        while (s[i] && isdigit((unsigned char)s[i])) { a = a*10 + (s[i]-'0'); i++; }
        if (s[i] == '-') {
            i++;
            if (!isdigit((unsigned char)s[i])) { free(arr); return -1; }
            while (s[i] && isdigit((unsigned char)s[i])) { b = b*10 + (s[i]-'0'); i++; }
        } else {
            b = a;
        }
        // add range a..b
        if (b < a) { int tmp = a; a = b; b = tmp; }
        for (int v = a; v <= b; v++) {
            int *narr = realloc(arr, sizeof(int) * (cnt + 1));
            if (!narr) { free(arr); return -1; }
            arr = narr; arr[cnt++] = v;
        }
        if (s[i] == ',') { i++; continue; }
        break;
    }
    *pidx = i;
    *out = arr; *outc = cnt;
    return 0;
}

static int cmp_desc(const void *a, const void *b) {
    return *(const int *)b - *(const int *)a;
}

/* save_to_file moved to file.c */

int execute_command(const char *cmd) {
    int i = 0; int L = strlen(cmd);
    /* If the command is not a highlight command, clear any existing highlight so highlights are temporary. */
    int k = 0; while (k < L && isspace((unsigned char)cmd[k])) k++; if (k >= L || cmd[k] != 'h') clear_current_highlight();
    // Defensive: if NumTabs > 0 but Tabs pointer is NULL, reset NumTabs to avoid dereferencing a null pointer in later loops
    if (NumTabs > 0 && !Tabs) NumTabs = 0;
    // allow quick build/run shim: "__run_shell__:<shell cmd>" will exec the shell cmd
    if (strncmp(cmd, "__run_shell__:", 14) == 0) {
        char shell_cmd[2048];
        strncpy(shell_cmd, cmd + 14, sizeof(shell_cmd) - 1);
        shell_cmd[sizeof(shell_cmd)-1] = '\0';
        // if buffer is unsaved and we have a filename, write current buffer to temp file and modify command
        if (is_unsaved() && E.filename) {
            const char *base = strrchr(E.filename, '/');
            if (base) base++; else base = E.filename;
            char temp_path[1024];
            snprintf(temp_path, sizeof(temp_path), "/tmp/editor_build_temp_%s", base);
            FILE *tf = fopen(temp_path, "w");
            if (tf) {
                for (int j = 0; j < E.numrows; j++) {
                    fprintf(tf, "%s\n", E.rows[j]);
                }
                fclose(tf);
                // replace E.filename in shell_cmd with temp_path
                char *pos = strstr(shell_cmd, E.filename);
                if (pos) {
                    size_t pre_len = pos - shell_cmd;
                    size_t fname_len = strlen(E.filename);
                    size_t post_start = pre_len + fname_len;
                    size_t temp_len = strlen(temp_path);
                    size_t new_len = pre_len + temp_len + strlen(pos + fname_len);
                    if (new_len < sizeof(shell_cmd)) {
                        memmove(pos + temp_len, pos + fname_len, strlen(pos + fname_len) + 1);
                        memcpy(pos, temp_path, temp_len);
                    }
                }
            }
        }
        const char *shell = shell_cmd;
        // ensure config directory exists (best-effort)
        mkdir("config", 0755);
        // determine log file: use separate file for man pages to avoid mixing with build logs
        const char *log_path = (strncmp(shell_cmd, "man ", 4) == 0) ? "config/last_man.log" : "config/last_build.log";
        // remove any existing log file so we create a fresh file/inode for this run
        (void)unlink(log_path);
        // write output to log file and open it
        FILE *out = fopen(log_path, "a");
        if (out) {
            // clear any previous in-editor output so the pane only reflects this run
            output_clear();
            // add a timestamp header to the log and the pane so it's clear this run's output
            time_t _t = time(NULL); struct tm *_tm = localtime(&_t); char _th[128]; if (_tm) strftime(_th, sizeof(_th), "=== Run at %Y-%m-%d %H:%M:%S ===", _tm); else snprintf(_th, sizeof(_th), "=== Run started ==="); fputs(_th, out); fputs("\n", out); output_append_colored_line(_th);
            // use PTY to run command interactively
            int exitcode = run_command_in_pty(shell, out);
            if (exitcode != -1) {
                if (out) { fflush(out); fsync(fileno(out)); }
                if (out) fclose(out);
                // force reload of on-disk log when rendering
                E.output_last_mtime = 0;
                // show output pane in-editor (and keep log file too)
                E.output_visible = 1; if (E.output_n > 0) { E.output_scroll = 0; E.output_sel = 0; }
                // set output mode: man if man command, else generic
                if (strncmp(shell_cmd, "man ", 4) != 0) E.output_mode = 0;
                editorRefreshScreen();
                snprintf(E.msg, sizeof(E.msg), "Command finished (exit %d)", exitcode); E.msg_time = time(NULL);
                return exitcode;
            } else {
                char emsg[4096]; snprintf(emsg, sizeof(emsg), "Failed to run: %s", shell);
                if (out) { fputs(emsg, out); fputs("\n", out); fflush(out); fsync(fileno(out)); }
                if (out) fclose(out);
                // also surface the error in the in-editor output pane
                output_clear();
                output_append_colored_line(emsg);
                // ensure any later render picks up the on-disk log
                E.output_last_mtime = 0;
                E.output_visible = 1; E.output_scroll = 0; E.output_sel = 0; editorRefreshScreen();
                snprintf(E.msg, sizeof(E.msg), "%s", emsg); E.msg_time = time(NULL); return -1;
            }
        } else {
            char emsg[256]; snprintf(emsg, sizeof(emsg), "Failed to create or open 'config/last_build.log': %s", strerror(errno));
            output_clear();
            output_append_colored_line(emsg);
            E.output_last_mtime = 0;
            E.output_visible = 1; E.output_scroll = 0; E.output_sel = 0; editorRefreshScreen();
            snprintf(E.msg, sizeof(E.msg), "%s", emsg); E.msg_time = time(NULL); return -1;
        }
    }

    // be forgiving: allow commands prefixed with ':' and optional space
    while (i < L && (cmd[i] == ':' || cmd[i] == ' ')) i++;

    /* Support short build/run commands typed into the command buffer and executed on Enter:
       - 'b' or 'B' : build (same as invoking Build flow)
       - 'br' or 'BR' : build then run (same as BR)
       - 'r' or 'R' : run only
       These are only processed when the user presses Enter (so typing is safe).
    */
    /* Only accept uppercase B/BR/R as explicit build/run commands (case-sensitive).
       Lowercase letters will be treated as normal typed commands as you expect. */
    if (i < L && cmd[i] == 'B') {
        // check for 'BR'
        int start = i; i++;
        int do_run_after = 0;
        if (i < L && cmd[i] == 'R') { do_run_after = 1; i++; }
        // consume optional trailing letters and whitespace
        while (i < L && isalpha((unsigned char)cmd[i])) i++;
        while (i < L && cmd[i] == ' ') i++;
        handle_build_run(do_run_after);
    }
    else if (i < L && (cmd[i] == 'R' || strncasecmp(&cmd[i], "run", 3) == 0)) {
        // run-only command: accept uppercase 'R' or the word 'run' (case-insensitive)
        if (cmd[i] == 'R') { i++; }
        else { i += 3; } // consumed 'run'
        while (i < L && isalpha((unsigned char)cmd[i])) i++; // consume any trailing letters (safety)
        while (i < L && cmd[i] == ' ') i++;
        const char *arg = NULL; char argbuf[1024] = {0};
        if (i < L) {
            // copy remainder as argument (trim leading/trailing spaces)
            int j = 0;
            while (i < L && cmd[i] == ' ') i++;
            while (i < L && j < (int)sizeof(argbuf)-1) { argbuf[j++] = cmd[i++]; }
            argbuf[j] = '\0';
            for (int trim = j - 1; trim >= 0 && isspace((unsigned char)argbuf[trim]); trim--) {
                argbuf[trim] = '\0';
            }
            if (argbuf[0]) arg = argbuf;
        }
        handle_run_only(0, arg);
    }

    while (i < L) {
        // md <dirname> -> make directory (allow top-level placement)
        if (i + 1 < L && cmd[i] == 'm' && cmd[i+1] == 'd') {
            i += 2; while (i < L && cmd[i] == ' ') i++;
            int recursive = 0;
            // accept optional '-p' flag
            if (i + 1 < L && cmd[i] == '-') {
                int fstart = i; while (i < L && cmd[i] != ' ') i++; int flen = i - fstart;
                if (flen == 2 && cmd[fstart] == '-' && cmd[fstart+1] == 'p') recursive = 1;
                while (i < L && cmd[i] == ' ') i++;
            }
            int start = i; while (i < L && cmd[i] != ' ') i++; int tlen = i - start;
            if (tlen <= 0) { snprintf(E.msg, sizeof(E.msg), "Directory name required"); E.msg_time = time(NULL); continue; }
            char dname[512]; int sl = (tlen < (int)sizeof(dname) - 1) ? tlen : (int)sizeof(dname) - 1;
            memcpy(dname, &cmd[start], sl); dname[sl] = '\0';
            if (!recursive) {
                if (mkdir(dname, 0755) == 0) snprintf(E.msg, sizeof(E.msg), "Created directory %s", dname);
                else snprintf(E.msg, sizeof(E.msg), "mkdir failed: %s", strerror(errno));
                E.msg_time = time(NULL);
                continue;
            }
            // recursive (-p) behavior: create each component
            {
                char accum[1024] = {0};
                const char *s = dname;
                // preserve leading slash for absolute paths
                if (s[0] == '/') { strcpy(accum, "/"); }
                int failed = 0;
                while (*s) {
                    // skip any '/' separators
                    while (*s == '/') s++;
                    if (!*s) break;
                    const char *e = s; while (*e && *e != '/') e++;
                    int len = (int)(e - s);
                    if ((int)strlen(accum) + len + 2 >= (int)sizeof(accum)) { snprintf(E.msg, sizeof(E.msg), "Path too long"); failed = 1; break; }
                    if (!(strlen(accum) == 1 && accum[0] == '/')) strcat(accum, "/");
                    strncat(accum, s, len);
                    if (mkdir(accum, 0755) != 0) {
                        if (errno == EEXIST) { /* ok */ }
                        else { snprintf(E.msg, sizeof(E.msg), "mkdir failed: %s", strerror(errno)); failed = 1; break; }
                    }
                    s = e;
                }
                if (!failed) snprintf(E.msg, sizeof(E.msg), "Created directory %s", dname);
                E.msg_time = time(NULL);
                continue;
            }
        }
        // open file or manage files: fn <filename> | fn add <filename> | fn del <filename>
        if (i + 1 < L && cmd[i] == 'f' && cmd[i+1] == 'n') { i += 2;
            while (i < L && cmd[i] == ' ') i++;
            int start = i;
            // capture next token into tokenbuf
            while (i < L && cmd[i] != ' ') i++;
            int token_len = i - start;
            char token[64] = {0};
            if (token_len > 0) {
                int sl = (token_len < (int)sizeof(token) - 1) ? token_len : (int)sizeof(token) - 1;
                memcpy(token, &cmd[start], sl);
                token[sl] = '\0';
            }
            // if token is 'add' or 'del', parse next token as filename
            if (token_len > 0 && (strcmp(token, "add") == 0 || strcmp(token, "del") == 0)) {
                while (i < L && cmd[i] == ' ') i++;
                int fname_start = i;
                while (i < L && cmd[i] != ' ') i++;
                int flen = i - fname_start;
                if (flen > 0) {
                    char fname[512];
                    int sl = (flen < (int)sizeof(fname) - 1) ? flen : (int)sizeof(fname) - 1;
                    memcpy(fname, &cmd[fname_start], sl);
                    fname[sl] = '\0';
                    if (strcmp(token, "add") == 0) {
                        // create file on disk without opening it
                        FILE *cf = fopen(fname, "w");
                        if (cf) { fclose(cf); snprintf(E.msg, sizeof(E.msg), "Created %s", fname); E.msg_time = time(NULL); }
                        else { snprintf(E.msg, sizeof(E.msg), "Create failed: %s", strerror(errno)); E.msg_time = time(NULL); }
                    } else {
                        // del
                        if (access(fname, F_OK) == 0) {
                            if (unlink(fname) == 0) {
                    // if we deleted the currently open file, switch to last tab if available
                    if (E.filename && strcmp(E.filename, fname) == 0) {
                        if (NumTabs > 0) {
                            int target = NumTabs - 1;
                            if (switch_to_tab(target) == 0) {
                                snprintf(E.msg, sizeof(E.msg), "Deleted %s; switched to tab %d", fname, target+2);
                            } else {
                                // fallback: clear buffer
                                free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); snprintf(E.msg, sizeof(E.msg), "Deleted %s; opened empty buffer", fname);
                            }
                        } else {
                            free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); E.welcome_visible = 1; snprintf(E.msg, sizeof(E.msg), "Deleted %s; opened empty buffer", fname);
                        }
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "Deleted %s", fname);
                    }
                    E.msg_time = time(NULL);
                } else { snprintf(E.msg, sizeof(E.msg), "Delete failed: %s", strerror(errno)); E.msg_time = time(NULL); }
                        } else {
                            snprintf(E.msg, sizeof(E.msg), "No such file %s", fname); E.msg_time = time(NULL);
                        }
                    }
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Filename required"); E.msg_time = time(NULL);
                }
                continue;
            }

            

            // otherwise treat token as a filename (rename if current file has name, else error)
            if (token_len > 0) {
                char fname[512];
                int sl = (token_len < (int)sizeof(fname) - 1) ? token_len : (int)sizeof(fname) - 1;
                memcpy(fname, &cmd[start], sl);
                fname[sl] = '\0';
                if (E.filename && E.filename[0]) {
                    // has filename: rename to fname after confirmation
                    char __tmpbuf[128]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mRename\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mto\x1b[0m \x1b[96m'%s'\x1b[0m? \x1b[92m(y)\x1b[0m\x1b[91m(N)\x1b[0m: ", E.filename, fname);
                    if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                    int y = 0; while (1) { int k2 = readKey(); if (k2 == -1) continue; if (k2=='y' || k2=='Y') { y = 1; break; } if (k2=='n' || k2=='N' || k2==27) { y = 0; break; } }
                    __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    if (y) {
                        // rename: if file exists on disk, rename it; update E.filename
                        if (access(E.filename, F_OK) == 0) {
                            if (rename(E.filename, fname) == 0) {
                                free(E.filename); E.filename = strdup(fname);
                                set_language_from_filename(fname);
                                snprintf(E.msg, sizeof(E.msg), "Renamed to %s", fname);
                            } else {
                                snprintf(E.msg, sizeof(E.msg), "Rename failed: %s", strerror(errno));
                            }
                        } else {
                            // file not on disk, just update name
                            free(E.filename); E.filename = strdup(fname);
                            set_language_from_filename(fname);
                            snprintf(E.msg, sizeof(E.msg), "Renamed to %s", fname);
                        }
                    } else {
                        snprintf(E.msg, sizeof(E.msg), "Rename cancelled");
                    }
                    E.msg_time = time(NULL);
                } else {
                    // no filename: set the filename for this buffer
                    free(E.filename); E.filename = strdup(fname);
                    set_language_from_filename(fname);
                    // mark as unsaved
                    free(E.saved_snapshot); E.saved_snapshot = NULL;
                    snprintf(E.msg, sizeof(E.msg), "File named %s", fname);
                    E.msg_time = time(NULL);
                }
                continue;
            }
        }

        // opent <file> -> open file in a new tab (create if missing)
        if (i + 4 < L && strncmp(&cmd[i], "opent", 5) == 0) {
            char next = (i + 5 < L) ? cmd[i+5] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 5; while (i < L && cmd[i] == ' ') i++;
            int start = i; while (i < L && cmd[i] != ' ') i++; int tlen = i - start;
            if (tlen <= 0) { snprintf(E.msg, sizeof(E.msg), "Filename required"); E.msg_time = time(NULL); continue; }
            char fname[512]; int sl = (tlen < (int)sizeof(fname)-1) ? tlen : (int)sizeof(fname)-1; memcpy(fname, &cmd[start], sl); fname[sl] = '\0';
            // debug: show parsed filename and existence
            snprintf(E.msg, sizeof(E.msg), "opent -> '%s' (exists=%d)", fname, access(fname, F_OK) == 0); E.msg_time = time(NULL);
            // if file exists, prompt
            if (access(fname, F_OK) == 0) {
                // file exists: prompt open / create duplicate / cancel
                char __tmpbuf[128]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) {
                    int __wn = __tmpn;
                    if (__wn >= (int)sizeof(__tmpbuf)) __wn = (int)sizeof(__tmpbuf) - 1;
                    if (__wn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__wn);
                }
                int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mFile\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mexists\x1b[0m. \x1b[92m(o) Open\x1b[0m / \x1b[94m(d) Create duplicate\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", fname);
                if (pn > 0) {
                    int __wn = pn;
                    if (__wn >= (int)sizeof(__tmpbuf)) __wn = (int)sizeof(__tmpbuf) - 1;
                    if (__wn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__wn);
                }
                int resp = 0;
                while (1) {
                    int kk = readKey(); if (kk == -1) continue;
                    if (kk == 'o' || kk == 'O') { resp = 'o'; break; }
                    if (kk == 'd' || kk == 'D') { resp = 'd'; break; }
                    if (kk == 'c' || kk == 'C' || kk == 27) { resp = 'c'; break; }
                }
                __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                if (resp == 'c') { snprintf(E.msg, sizeof(E.msg), "Open cancelled"); E.msg_time = time(NULL); continue; }
                if (resp == 'd') {
                    // create duplicate: find available name like fname1.ext, fname2.ext, etc.
                    char base[512]; char ext[64] = {0};
                    char *dot = strrchr(fname, '.');
                    if (dot) {
                        int blen = dot - fname;
                        if (blen > 0) memcpy(base, fname, blen);
                        base[blen] = '\0';
                        strcpy(ext, dot);
                    } else {
                        strcpy(base, fname);
                    }
                    char newname[2048];
                    int num = 1;
                    while (1) {
                        if (ext[0]) snprintf(newname, sizeof(newname), "%s%d%s", base, num, ext);
                        else snprintf(newname, sizeof(newname), "%s%d", base, num);
                        if (access(newname, F_OK) != 0) break;
                        num++;
                        if (num > 100) { snprintf(E.msg, sizeof(E.msg), "Too many duplicates"); E.msg_time = time(NULL); continue; }
                    }
                    // set fname to newname
                    strcpy(fname, newname);
                    // fall through to create
                }
                // resp == 'o': fall through to open existing
            } else {
                // doesn't exist: will create
            }
            // check if it's a directory
            struct stat st;
            if (stat(fname, &st) == 0 && S_ISDIR(st.st_mode)) {
                // open directory in browser
                char orig_cwd[512];
                if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) {
                    snprintf(E.msg, sizeof(E.msg), "getcwd failed"); E.msg_time = time(NULL); continue;
                }
                if (chdir(fname) != 0) {
                    snprintf(E.msg, sizeof(E.msg), "Cannot access directory %s: %s", fname, strerror(errno)); E.msg_time = time(NULL); continue;
                }
                show_file_browser();
                chdir(orig_cwd);
                continue;
            }
            // Create a new tab with the file without modifying the current buffer
            open_file_in_new_tab(fname);
            snprintf(E.msg, sizeof(E.msg), "opent: opened %s", fname); E.msg_time = time(NULL);
            continue;
        }

        // man <topic> -> fetch man page and open it in a new tab
        if (i + 2 < L && strncmp(&cmd[i], "man", 3) == 0) {
            char next = (i + 3 < L) ? cmd[i+3] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 3; while (i < L && cmd[i] == ' ') i++;
            int start = i; while (i < L && cmd[i] != ' ') i++; int tlen = i - start;
            if (tlen <= 0) { snprintf(E.msg, sizeof(E.msg), "man: topic required"); E.msg_time = time(NULL); continue; }
            char topic[256]; int sl = (tlen < (int)sizeof(topic)-1) ? tlen : (int)sizeof(topic)-1; memcpy(topic, &cmd[start], sl); topic[sl] = '\0';
            // Run man through the PTY runner so output appears in the output pane
            char runshim[512]; snprintf(runshim, sizeof(runshim), "__run_shell__:man %s | col -b", topic);
            // mark output pane as a man page view so Tab/Enter behave accordingly
            E.output_mode = 1; strncpy(E.output_man_topic, topic, sizeof(E.output_man_topic)-1); E.output_man_topic[sizeof(E.output_man_topic)-1] = '\0';
            execute_command(runshim);
            continue;
        }

        // open <file> -> open in current window but move current file to a new tab
        if (i + 3 < L && strncmp(&cmd[i], "open", 4) == 0) {
            char next = (i + 4 < L) ? cmd[i+4] : '\0'; if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 4; while (i < L && cmd[i] == ' ') i++;
            int start = i; while (i < L && cmd[i] != ' ') i++; int tlen = i - start;
            if (tlen <= 0) { snprintf(E.msg, sizeof(E.msg), "Filename required"); E.msg_time = time(NULL); continue; }
            char fname[512]; int sl = (tlen < (int)sizeof(fname)-1) ? tlen : (int)sizeof(fname)-1; memcpy(fname, &cmd[start], sl); fname[sl] = '\0';
            // debug: show parsed filename and existence
            snprintf(E.msg, sizeof(E.msg), "open -> '%s' (exists=%d)", fname, access(fname, F_OK) == 0); E.msg_time = time(NULL);
            // check if it's a directory
            struct stat st;
            if (stat(fname, &st) == 0 && S_ISDIR(st.st_mode)) {
                // open directory in browser
                char orig_cwd[512];
                if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) {
                    snprintf(E.msg, sizeof(E.msg), "getcwd failed"); E.msg_time = time(NULL); continue;
                }
                if (chdir(fname) != 0) {
                    snprintf(E.msg, sizeof(E.msg), "Cannot access directory %s: %s", fname, strerror(errno)); E.msg_time = time(NULL); continue;
                }
                show_file_browser();
                chdir(orig_cwd);
                continue;
            }
            // push current HOME snapshot to front, switch to home, and open requested file into home
            push_home_to_front();
            switch_to_home();
            // then open requested file into current editor
            if (access(fname, F_OK) == 0) {
                // file exists: prompt open / create duplicate / cancel
                char __tmpbuf[128]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) {
                    int __wn = __tmpn;
                    if (__wn >= (int)sizeof(__tmpbuf)) __wn = (int)sizeof(__tmpbuf) - 1;
                    if (__wn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__wn);
                }
                int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mFile\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mexists\x1b[0m. \x1b[92m(o) Open\x1b[0m / \x1b[94m(d) Create duplicate\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", fname);
                if (pn > 0) {
                    int __wn = pn;
                    if (__wn >= (int)sizeof(__tmpbuf)) __wn = (int)sizeof(__tmpbuf) - 1;
                    if (__wn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__wn);
                }
                int resp = 0;
                while (1) {
                    int kk = readKey(); if (kk == -1) continue;
                    if (kk == 'o' || kk == 'O') { resp = 'o'; break; }
                    if (kk == 'd' || kk == 'D') { resp = 'd'; break; }
                    if (kk == 'c' || kk == 'C' || kk == 27) { resp = 'c'; break; }
                }
                __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                if (resp == 'c') { snprintf(E.msg, sizeof(E.msg), "Open cancelled"); E.msg_time = time(NULL); continue; }
                if (resp == 'd') {
                    // create duplicate: find available name like fname1.ext, fname2.ext, etc.
                    char base[512]; char ext[64] = {0};
                    char *dot = strrchr(fname, '.');
                    if (dot) {
                        int blen = dot - fname;
                        if (blen > 0) memcpy(base, fname, blen);
                        base[blen] = '\0';
                        strcpy(ext, dot);
                    } else {
                        strcpy(base, fname);
                    }
                    char newname[2048];
                    int num = 1;
                    while (1) {
                        if (ext[0]) snprintf(newname, sizeof(newname), "%s%d%s", base, num, ext);
                        else snprintf(newname, sizeof(newname), "%s%d", base, num);
                        if (access(newname, F_OK) != 0) break;
                        num++;
                        if (num > 100) { snprintf(E.msg, sizeof(E.msg), "Too many duplicates"); E.msg_time = time(NULL); continue; }
                    }
                    // create new file with newname
                    FILE *nf = fopen(newname, "w");
                    if (nf) { fclose(nf); free(E.filename); E.filename = strdup(newname); free(E.saved_snapshot); E.saved_snapshot = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); snprintf(E.msg, sizeof(E.msg), "Created duplicate %s", newname); E.msg_time = time(NULL); E.welcome_visible = 0; }
                    else { snprintf(E.msg, sizeof(E.msg), "Create duplicate failed: %s", strerror(errno)); E.msg_time = time(NULL); }
                    continue;
                }
                // resp == 'o': fall through to open existing
            }
            FILE *f = fopen(fname, "r");
            if (!f) {
                // file doesn't exist: create it
                free(E.filename); E.filename = strdup(fname); free(E.saved_snapshot); E.saved_snapshot = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); snprintf(E.msg, sizeof(E.msg), "New file %s", fname); E.msg_time = time(NULL); E.welcome_visible = 0;
                /* ensure new file opens at top */
                E.cy = 0; E.cx = 0; E.row_offset = 0; E.col_offset = 0; editorScroll();
            } else {
                fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
                char *buf = malloc(sz + 1); if (buf) { fread(buf, 1, sz, f); buf[sz] = '\0'; load_buffer_from_string(buf); free(buf); free(E.filename); E.filename = strdup(fname); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); snprintf(E.msg, sizeof(E.msg), "Opened %s", fname); E.msg_time = time(NULL); E.welcome_visible = 0;
                    /* ensure opened file shows from the top */
                    E.cy = 0; E.cx = 0; E.row_offset = 0; E.col_offset = 0; editorScroll();
                }
                fclose(f);
            }
            // debug: confirm push succeeded (num tabs)
            snprintf(E.msg, sizeof(E.msg), "open: pushed (tabs=%d)", NumTabs); E.msg_time = time(NULL);
            continue;
        }
        if (cmd[i] == 'c' && (i+1 >= L || cmd[i+1] == ' ' || isdigit((unsigned char)cmd[i+1]))) {
            i += 1;
            if (!isdigit((unsigned char)cmd[i])) {
                // copy current line
                clipboard_copy_line(&E, E.cy + 1); continue;
            } else {
                int *list = NULL; int cnt = 0;
                int starti = i;
                if (parse_line_list(cmd, &i, &list, &cnt) == 0 && cnt > 0) {
                    clipboard_copy_lines(&E, list, cnt);
                    free(list);
                } else {
                    i = starti; // rollback to single number
                    int num = parse_number_at(cmd, &i);
                    if (num > 0) clipboard_copy_line(&E, num);
                }
                continue;
            }
        }
        if (i + 1 < L && strncmp(&cmd[i], "pf", 2) == 0) {
            i += 2; int num = parse_number_at(cmd, &i); if (num > 0) { clipboard_paste_at_line_front(&E, num); } continue;
        }
        if (cmd[i] == 'p' && (i+1 >= L || cmd[i+1] == ' ' || isdigit((unsigned char)cmd[i+1]))) {
            i += 1; int num = parse_number_at(cmd, &i);
            if (num > 0) { clipboard_paste_at_line(&E, num); }
            else { /* no numeric arg -> paste at cursor (fix chained commands that hit this branch) */ clipboard_paste_at_cursor(&E); }
            continue;
        }
        // +<N> or +<list> -> comment/uncomment line(s)
        if (cmd[i] == '+' && (i+1 >= L || cmd[i+1] == ' ' || isdigit((unsigned char)cmd[i+1]))) {
            i += 1;
            if (!isdigit((unsigned char)cmd[i])) {
                int one = E.cy + 1; int list[1] = { one }; toggle_comment_on_lines(list, 1); continue;
            } else {
                int *list = NULL; int cnt = 0; int starti = i;
                if (parse_line_list(cmd, &i, &list, &cnt) == 0 && cnt > 0) {
                    toggle_comment_on_lines(list, cnt); free(list); continue;
                } else {
                    i = starti; int num = parse_number_at(cmd, &i); if (num > 0) { int tmp[1] = { num }; toggle_comment_on_lines(tmp, 1); } continue;
                }
            }
        }
        // dall -> delete all lines (clear buffer)
        if (i + 3 < L && strncmp(&cmd[i], "dall", 4) == 0) {
            i += 4;
            /* snapshot current buffer before destructive clear so undo can restore the full content */
            save_snapshot();
            editorFreeRows();
            editorAppendRow("");
            /* Do not update E.saved_snapshot here; leave saved state as-is so the buffer is marked unsaved after clearing */
            E.cy = 0; E.cx = 0;
            /* snapshot after clearing so undo restores the buffer before this clear */
            save_snapshot();
            snprintf(E.msg, sizeof(E.msg), "Deleted all lines"); E.msg_time = time(NULL);
            continue;
        }

        // dl<N>w -> delete last N words on current line
        if (i + 2 < L && strncmp(&cmd[i], "dl", 2) == 0) {
            int save_i = i;
            i += 2;
            int num = parse_number_at(cmd, &i);
            if (num > 0 && i < L && cmd[i] == 'w') {
                i++; // consume 'w'
                save_snapshot(); delete_last_words(num); save_snapshot();
                continue;
            }
            i = save_i; // rollback
        }
        // df<N>w -> delete first N words on current line
        if (i + 2 < L && strncmp(&cmd[i], "df", 2) == 0) {
            int save_i = i;
            i += 2;
            int num = parse_number_at(cmd, &i);
            if (num > 0 && i < L && cmd[i] == 'w') {
                i++; // consume 'w'
                save_snapshot(); delete_first_words(num); save_snapshot();
                continue;
            }
            i = save_i; // rollback
        }

        /* NOTE: Historically the delete commands only saved a snapshot *before* performing deletions.
           That meant the post-delete state wasn't recorded, so pressing 'u' immediately after a delete
           would not restore the deleted content (but 'r' could reapply it). To make undo/redo symmetric
           we now call `save_snapshot()` both *before* and *after* delete operations so an immediate
           `u` restores the state prior to the deletion. */
        if (cmd[i] == 'd' && (i+1 >= L || cmd[i+1] == ' ' || isdigit((unsigned char)cmd[i+1]))) {
            i += 1;
            if (!isdigit((unsigned char)cmd[i])) {
                // delete current line
                save_snapshot(); delete_line_at(E.cy); save_snapshot(); continue;
            } else {
                int *list = NULL; int cnt = 0;
                int starti = i;
                if (parse_line_list(cmd, &i, &list, &cnt) == 0 && cnt > 0) {
                    qsort(list, cnt, sizeof(int), cmp_desc);
                    save_snapshot();
                    // delete each line
                    for (int idx = 0; idx < cnt; idx++) {
                        int ln = list[idx];
                        if (ln < 1 || ln > E.numrows) continue;
                        delete_line_at(ln - 1);
                    }
                    /* snapshot after deleting the requested lines */
                    save_snapshot();
                    free(list);
                } else {
                    i = starti; // rollback to single number
                    int num = parse_number_at(cmd, &i);
                    if (num >= 1 && num <= E.numrows) {
                        save_snapshot();
                        int idx = num - 1;
                        char *row = E.rows[idx];
                        int len = (int)strlen(row);
                        int is_whitespace = 1;
                        for (int j = 0; j < len; j++) {
                            if (row[j] != ' ' && row[j] != '\t' && row[j] != '\r' && row[j] != '\n') {
                                is_whitespace = 0;
                                break;
                            }
                        }
                        if (is_whitespace) {
                            delete_line_at(idx);
                        } else {
                            row[0] = '\0';
                            if (E.cy == idx) E.cx = 0;
                        }
                        /* snapshot after deleting/replacing the numbered line */
                        save_snapshot();
                    }
                }
                continue;
            }
        }
        if (cmd[i] == 'j' && (i+1 >= L || cmd[i+1] == ' ' || isdigit((unsigned char)cmd[i+1]))) {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (!(next == '\0' || next == ' ' || isdigit((unsigned char)next))) { i++; continue; }
            i += 1; int starti = i; int num = parse_number_at(cmd, &i);
            if (num == -1) {
                /* No numeric argument: jump to front of current line */
                int target = E.cy;
                if (target < 0) target = 0;
                if (target >= E.numrows) target = (E.numrows > 0) ? E.numrows - 1 : 0;
                /* move to first non-whitespace on the target line */
                {
                    char *trow = E.rows[target];
                    int first_non = 0; while (trow[first_non] && (trow[first_non] == ' ' || trow[first_non] == '\t')) first_non++;
                    int rowlen = (int)strlen(trow);
                    if (first_non > rowlen) first_non = rowlen;
                    E.cy = target; E.cx = first_non;
                }
                editorScroll(); snprintf(E.msg, sizeof(E.msg), "Jumped to line %d", target + 1); E.msg_time = time(NULL);
            } else if (num >= 1) {
                /* allow jumping to visible blank lines beyond EOF */
                int content_rows = E.screenrows - 1; if (conf.show_tab_bar) content_rows -= 1; if (content_rows < 1) content_rows = 1;
                int max_line = (E.numrows > content_rows) ? E.numrows : content_rows;
                if (num <= max_line) {
                    /* ensure strict: after number must be end or space */
                    if (i == starti || cmd[i] == '\0' || cmd[i] == ' ') {
                        E.cy = num - 1;
                        if (E.cy < E.numrows) {
                            /* move to first non-whitespace on the target line (front of statement) */
                            char *trow = E.rows[E.cy];
                            int first_non = 0; while (trow[first_non] && (trow[first_non] == ' ' || trow[first_non] == '\t')) first_non++;
                            int rowlen = (int)strlen(trow);
                            if (first_non > rowlen) first_non = rowlen;
                            E.cx = first_non;
                        } else {
                            /* visual blank line beyond EOF */
                            E.cx = 0;
                        }
                        editorScroll(); snprintf(E.msg, sizeof(E.msg), "Jumped to line %d", num); E.msg_time = time(NULL);
                    }
                }
            }
            continue;
        }

        // tabs - list tabs
        if (i + 3 < L && strncmp(&cmd[i], "tabs", 4) == 0) {
            i += 4;
            // build a small list into E.msg (truncate if needed). Include home as tab 1, then stored tabs 2..N+1
            char buf[256]; buf[0] = '\0'; int p = 0;
            // home tab
            const char *hname = (CurTab == -1) ? (E.filename ? E.filename : "(No Name)") : (HaveHomeTab && HomeTab.name ? HomeTab.name : "(No Name)");
            int n = snprintf(buf + p, sizeof(buf) - p, "1:%s ", hname); if (n > 0) p += n;
            if (Tabs) {
                for (int t = 0; t < NumTabs; t++) {
                    int n2 = snprintf(buf + p, sizeof(buf) - p, "%d:%s ", t+2, Tabs[t].name ? Tabs[t].name : "");
                    if (n2 <= 0) break;
                    p += n2;
                    if (p >= (int)sizeof(buf)-20) break;
                }
            }
            if (p == 0) { snprintf(E.msg, sizeof(E.msg), "No tabs"); }
            else { snprintf(E.msg, sizeof(E.msg), "%s", buf); }
            E.msg_time = time(NULL);
            continue;
        }

        // browse - open file browser overlay. Allow single-letter 'b' as alias (e.g. ':b')
        if ((i + 4 < L && strncmp(&cmd[i], "browse", 6) == 0) || (cmd[i] == 'b' && (i+1 >= L || cmd[i+1] == ' '))) {
            if (cmd[i] == 'b') i += 1;
            else i += 6;
            show_file_browser();
            continue;
        }

        // log - show output pane
        if (i + 2 < L && strncmp(&cmd[i], "log", 3) == 0) {
            i += 3;
            // ensure we view the build/run log (not the man log)
            E.output_mode = 0; E.output_man_topic[0] = '\0';
            E.output_visible = 1;
            if (E.output_n > 0) { E.output_scroll = 0; E.output_sel = 0; }
            editorRefreshScreen();
            continue;
        }

        // cd <path> - change directory
        if (i + 1 < L && strncmp(&cmd[i], "cd", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 2; while (i < L && cmd[i] == ' ') i++;
            if (i >= L) { snprintf(E.msg, sizeof(E.msg), "cd: missing path"); E.msg_time = time(NULL); continue; }
            char path[512]; int pidx = 0;
            while (i < L && pidx < (int)sizeof(path)-1) { path[pidx++] = cmd[i++]; }
            path[pidx] = '\0';
            if (chdir(path) == 0) {
                char cwd[512]; getcwd(cwd, sizeof(cwd));
                snprintf(E.msg, sizeof(E.msg), "Changed directory to %s", cwd);
            } else {
                snprintf(E.msg, sizeof(E.msg), "cd failed: %s", strerror(errno));
            }
            E.msg_time = time(NULL);
            continue;
        }

        // help - toggle help overlay
        if (i + 3 < L && strncmp(&cmd[i], "help", 4) == 0) { i += 4; E.welcome_visible = 0; E.help_visible = 1; E.help_scroll = 0; E.help_sel = 0; continue; }

        // tabc <N> - close tab N (1-based). Allow compact forms like "tabc1" or "tabc 1" etc.
        // tabc all - close all tabs with prompts for unsaved changes
        if (i + 3 < L && strncmp(&cmd[i], "tabc", 4) == 0) {
            char next = (i + 4 < L) ? cmd[i+4] : '\0'; if (!(next == '\0' || next == ' ' || isdigit((unsigned char)next) || next == 'a')) { i++; continue; }
            i += 4; while (i < L && cmd[i] == ' ') i++; int start = i;
            // check if "all"
            if (i + 2 < L && strncmp(&cmd[i], "all", 3) == 0 && (i + 3 >= L || cmd[i+3] == ' ' || cmd[i+3] == '\0')) {
                i += 3;
                // tabc all: close all tabs, prompting for unsaved changes
                int cancelled = 0;
                // First, check home tab (tab 1)
                if (CurTab == -1) {
                    // home is current
                    char *cur = serialize_buffer();
                    int needs_save = 1;
                    if (E.saved_snapshot) {
                        if (strcmp(cur ? cur : "", E.saved_snapshot ? E.saved_snapshot : "") == 0) needs_save = 0;
                    }
                    free(cur);
                    if (needs_save) {
                        char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        const char *tabname = E.filename ? E.filename : "(No Name)";
                        // truncate tabname if too long to fit in buffer
                        char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                        int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                        if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                        int resp = 0;
                        while (1) {
                            int key = readKey();
                            if (key == -1) continue;
                            if (key == 's' || key == 'S') { resp = 's'; break; }
                            if (key == 'd' || key == 'D') { resp = 'd'; break; }
                            if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                        }
                        __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        if (resp == 'c') { cancelled = 1; }
                        if (resp == 's') { save_to_file(NULL); }
                        // resp == 'd': discard, do nothing
                    }
                } else {
                    // home is not current, check if it has unsaved changes
                    if (HaveHomeTab) {
                        int needs_save = 1;
                        if (HomeTab.saved_snapshot) {
                            if (strcmp(HomeTab.snapshot ? HomeTab.snapshot : "", HomeTab.saved_snapshot ? HomeTab.saved_snapshot : "") == 0) needs_save = 0;
                        }
                        if (needs_save) {
                            char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                            if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                            const char *tabname = HomeTab.name && HomeTab.name[0] ? HomeTab.name : "(No Name)";
                            // truncate tabname if too long to fit in buffer
                            char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                            int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                            if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                            int resp = 0;
                            while (1) {
                                int key = readKey();
                                if (key == -1) continue;
                                if (key == 's' || key == 'S') { resp = 's'; break; }
                                if (key == 'd' || key == 'D') { resp = 'd'; break; }
                                if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                            }
                            __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                            if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                            if (resp == 'c') { cancelled = 1; }
                            if (resp == 's') {
                                // save home tab: temporarily switch to it, save, switch back
                                int orig_cur = CurTab;
                                switch_to_home();
                                save_to_file(NULL);
                                if (orig_cur >= 0) switch_to_tab(orig_cur);
                            }
                            // resp == 'd': discard, do nothing
                        }
                    }
                }
                // Now check each stored tab
                for (int t = 0; t < NumTabs && !cancelled; t++) {
                    int needs_save = 1;
                    if (Tabs[t].saved_snapshot) {
                        if (strcmp(Tabs[t].snapshot ? Tabs[t].snapshot : "", Tabs[t].saved_snapshot ? Tabs[t].saved_snapshot : "") == 0) needs_save = 0;
                    }
                    if (needs_save) {
                        char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        const char *tabname = Tabs[t].name && Tabs[t].name[0] ? Tabs[t].name : "(No Name)";
                        // truncate tabname if too long to fit in buffer
                        char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                        int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                        if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                        int resp = 0;
                        while (1) {
                            int key = readKey();
                            if (key == -1) continue;
                            if (key == 's' || key == 'S') { resp = 's'; break; }
                            if (key == 'd' || key == 'D') { resp = 'd'; break; }
                            if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                        }
                        __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        if (resp == 'c') { cancelled = 1; }
                        if (resp == 's') {
                            // save this tab: temporarily switch to it, save, switch back
                            int orig_cur = CurTab;
                            switch_to_tab(t);
                            save_to_file(NULL);
                            if (orig_cur >= 0 && orig_cur != t) switch_to_tab(orig_cur);
                            else if (orig_cur == -1) switch_to_home();
                        }
                        // resp == 'd': discard, do nothing
                    }
                }
                if (cancelled) {
                    snprintf(E.msg, sizeof(E.msg), "Close all cancelled"); E.msg_time = time(NULL);
                    continue;
                }
                // Now close all tabs: free all stored tabs, clear home, switch to empty buffer
                if (Tabs) {
                    for (int t = 0; t < NumTabs; t++) free_tab(&Tabs[t]);
                    free(Tabs); Tabs = NULL;
                }
                NumTabs = 0; CurTab = -1;
                free_tab(&HomeTab); HaveHomeTab = 0;
                free(E.filename); E.filename = NULL;
                editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
                E.welcome_visible = 1; E.help_from_welcome = 0; E.browser_from_welcome = 0;
                snprintf(E.msg, sizeof(E.msg), "Closed all tabs"); E.msg_time = time(NULL);
                continue;
            }
            // parse number
            while (i < L && isdigit((unsigned char)cmd[i])) i++;
            int tlen = i - start;
            if (tlen <= 0) {
                // no number: close the currently-displayed tab (home==1 or stored)
                if (CurTab >= 0) {
                    int val = CurTab + 2; // displayed number
                    if (close_tab(CurTab) == 0) snprintf(E.msg, sizeof(E.msg), "Closed current tab %d", val);
                    else snprintf(E.msg, sizeof(E.msg), "Close failed for current tab %d", val);
                } else {
                    // closing home buffer
                    if (NumTabs > 0) {
                        int target = NumTabs - 1;
                        HomeTab = Tabs[target];
                        HaveHomeTab = 1;
                        NumTabs--;
                        CurTab = -1;
                        switch_to_home();
                        snprintf(E.msg, sizeof(E.msg), "Closed current buffer; promoted tab %d to home", target + 2);
                    } else {
                        // no other tabs: clear to empty buffer and show welcome page
                        free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
                        E.welcome_visible = 1;
                        free_tab(&HomeTab); HaveHomeTab = 0;
                        snprintf(E.msg, sizeof(E.msg), "Closed current buffer");
                    }
                }
                E.msg_time = time(NULL);
                continue;
            }
            int val = 0;
            for (int digit_idx = 0; digit_idx < tlen; digit_idx++) {
                val = val * 10 + (cmd[start + digit_idx] - '0');
            }
            if (val < 1 || val > NumTabs + 1) { snprintf(E.msg, sizeof(E.msg), "Bad tab %d", val); E.msg_time = time(NULL); continue; }
            if (val == 1) {
                // close home explicitly
                if (CurTab == -1) {
                    // same as no-number close above
                    if (NumTabs > 0) {
                        int target = NumTabs - 1;
                        HomeTab = Tabs[target];
                        HaveHomeTab = 1;
                        NumTabs--;
                        CurTab = -1;
                        switch_to_home();
                        snprintf(E.msg, sizeof(E.msg), "Closed tab 1");
                    } else {
                        free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); E.welcome_visible = 1; free_tab(&HomeTab); HaveHomeTab = 0; snprintf(E.msg, sizeof(E.msg), "Closed current buffer");
                    }
                } else {
                    // home not visible: promote first stored tab (if any) to home so tab numbering remains compact
                    if (NumTabs > 0) {
                        // move Tabs[0] into HomeTab
                        free_tab(&HomeTab);
                        HomeTab = Tabs[0];
                        HaveHomeTab = 1;
                        // shift remaining tabs left
                        for (int _j = 0; _j < NumTabs - 1; _j++) Tabs[_j] = Tabs[_j + 1];
                        NumTabs--;
                        // adjust current tab index: if user was viewing a stored tab, update its index
                        if (CurTab > 0) CurTab--; else if (CurTab == 0) { CurTab = -1; switch_to_home(); }
                        snprintf(E.msg, sizeof(E.msg), "Closed buffer 1 (home); promoted next tab to home");
                    } else {
                        free_tab(&HomeTab); HaveHomeTab = 0; snprintf(E.msg, sizeof(E.msg), "Closed buffer 1 (home)");
                    }
                }
                E.msg_time = time(NULL); continue;
            }
            // val > 1 -> stored tab index = val - 2
            if (close_tab(val - 2) == 0) snprintf(E.msg, sizeof(E.msg), "Closed tab %d", val);
            else snprintf(E.msg, sizeof(E.msg), "Close failed for tab %d", val);
            E.msg_time = time(NULL);
            continue;
        }

        // tab <N> - switch to tab N (1-based). Allow compact forms like "tab1" or "tab  1" etc.
        if (i + 2 < L && strncmp(&cmd[i], "tab", 3) == 0) {
            char next = (i + 3 < L) ? cmd[i+3] : '\0'; if (!(next == '\0' || next == ' ' || isdigit((unsigned char)next))) { i++; continue; }
            i += 3; while (i < L && cmd[i] == ' ') i++; int start = i; while (i < L && isdigit((unsigned char)cmd[i])) i++; int tlen = i - start;
            if (tlen <= 0) { snprintf(E.msg, sizeof(E.msg), "Tab number required"); E.msg_time = time(NULL); continue; }
            int val = 0; for (int k = 0; k < tlen; k++) val = val * 10 + (cmd[start + k] - '0');
            if (val < 1 || val > NumTabs + 1) { snprintf(E.msg, sizeof(E.msg), "Bad tab %d", val); E.msg_time = time(NULL); continue; }
            if (val == 1) {
                switch_to_home();
            } else {
                switch_to_tab(val - 2);
            }
            snprintf(E.msg, sizeof(E.msg), "Switched to tab %d", val); E.msg_time = time(NULL);
            continue;
        }
        if (i + 2 < L && strncmp(&cmd[i], "jfl", 3) == 0) {
            char next = (i + 3 < L) ? cmd[i+3] : '\0';
            if (next == '\0' || next == ' ' || isdigit((unsigned char)next)) {
                int idx = i + 3; while (idx < L && cmd[idx] == ' ') idx++;
                int num = parse_number_at(cmd, &idx);
                /* if there was a number, require that it be followed by space or end */
                if (num != -1 && !(idx == i+3 || cmd[idx] == '\0' || cmd[idx] == ' ')) { i++; continue; }
                int target = (num >= 1 && num <= E.numrows) ? num - 1 : E.cy;
                if (target < 0) target = 0;
                if (target >= E.numrows) target = E.numrows - 1;
                E.cy = target;
                // move to first non-whitespace on the target line (front)
                {
                    char *trow = E.rows[E.cy];
                    int first_non = 0; while (trow[first_non] && (trow[first_non] == ' ' || trow[first_non] == '\t')) first_non++;
                    int rowlen = (int)strlen(trow);
                    if (first_non > rowlen) first_non = rowlen;
                    E.cx = first_non;
                }
                editorScroll();
                snprintf(E.msg, sizeof(E.msg), "Jumped to line %d front", target + 1); E.msg_time = time(NULL);
                i = idx; continue;
            }
        }
        if (i + 1 < L && strncmp(&cmd[i], "je", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (next == '\0' || next == ' ' || isdigit((unsigned char)next)) {
                int idx = i + 2; while (idx < L && cmd[idx] == ' ') idx++;
                int num = parse_number_at(cmd, &idx);
                /* if there was a number, require that it be followed by space or end */
                if (num != -1 && !(idx == i+2 || cmd[idx] == '\0' || cmd[idx] == ' ')) { i++; continue; }
                int target = (num >= 1 && num <= E.numrows) ? num - 1 : E.cy;
                if (target < 0) target = 0;
                if (target >= E.numrows) target = E.numrows - 1;
                E.cy = target;
                E.cx = strlen(E.rows[target]);
                editorScroll();
                snprintf(E.msg, sizeof(E.msg), "Jumped to line %d end", target + 1); E.msg_time = time(NULL);
                i = idx; continue;
            }
        }
        if (i + 1 < L && strncmp(&cmd[i], "jm", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (next == '\0' || next == ' ' || isdigit((unsigned char)next)) {
                int idx = i + 2; while (idx < L && cmd[idx] == ' ') idx++;
                int num = parse_number_at(cmd, &idx);
                int target = (num >= 1 && num <= E.numrows) ? num - 1 : E.cy;
                if (target < 0) target = 0;
                if (target >= E.numrows) target = E.numrows - 1;
                E.cy = target;
                E.cx = (int)(strlen(E.rows[target]) / 2);
                editorScroll();
                snprintf(E.msg, sizeof(E.msg), "Jumped to line %d middle", target + 1); E.msg_time = time(NULL);
                i = idx; continue;
            }
        }
        if (i + 1 < L && strncmp(&cmd[i], "js", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (next == '\0' || next == ' ') {
                int idx = i + 2; while (idx < L && cmd[idx] == ' ') idx++;
                int pat_start = idx;
                while (idx < L && cmd[idx] != ' ') idx++;
                int pat_len = idx - pat_start;
                if (pat_len <= 0) { snprintf(E.msg, sizeof(E.msg), "js: missing pattern"); E.msg_time = time(NULL); i = idx; continue; }
                char pat[512]; int sl = (pat_len < (int)sizeof(pat)-1) ? pat_len : (int)sizeof(pat)-1; memcpy(pat, &cmd[pat_start], sl); pat[sl] = '\0';
                while (idx < L && cmd[idx] == ' ') idx++;
                int occ = parse_number_at(cmd, &idx); if (occ == -1) occ = 1;
                /* Search current line for Nth occurrence of pattern */
                int matches = 0; int found_pos = -1;
                if (E.cy >= 0 && E.cy < E.numrows) {
                    const char *row = E.rows[E.cy];
                    const char *search = row;
                    while (search && *search) {
                        const char *p = strstr_icase(search, pat);
                        if (!p) break;
                        matches++;
                        if (matches == occ) { found_pos = (int)(p - row); break; }
                        search = p + 1;
                    }
                }
                if (found_pos >= 0) {
                    E.cx = found_pos; editorScroll(); snprintf(E.msg, sizeof(E.msg), "Jumped to pattern '%s' (occurrence %d)", pat, occ); E.msg_time = time(NULL);
                } else {
                    if (matches == 0) snprintf(E.msg, sizeof(E.msg), "js: '%s' not found on line", pat);
                    else snprintf(E.msg, sizeof(E.msg), "js: only %d match(es) on line", matches);
                    E.msg_time = time(NULL);
                }
                i = idx; continue;
            }
        }
        if (i + 1 < L && strncmp(&cmd[i], "ot", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 2;
            // Open embedded PTY terminal inside the editor
            run_embedded_terminal();
            continue;
        }
        // single-char tokens (strict: only trigger when followed by end or space)
        if (cmd[i] == 'u') {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (next == '\0' || next == ' ') { undo_cmd(); i++; continue; } else { i++; continue; }
        }
        if (cmd[i] == 'r') {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (next == '\0' || next == ' ') { redo_cmd(); i++; continue; } else { i++; continue; }
        }
        if (cmd[i] == 's') {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (next == '\0' || next == ' ') {
                // prompt to confirm save
                char __tmpbuf[128]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1mSave file?\x1b[0m \x1b[92m(y)\x1b[0m\x1b[91m(N)\x1b[0m: ");
                if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                int y = 0; while (1) { int k2 = readKey(); if (k2 == -1) continue; if (k2=='y' || k2=='Y') { y = 1; break; } if (k2=='n' || k2=='N' || k2==27) { y = 0; break; } }
                __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                if (y) {
                    save_to_file(NULL);
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Save cancelled"); E.msg_time = time(NULL);
                }
                i++; continue;
            } else { i++; continue; }
        }
        if (cmd[i] == 'p') {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (next == '\0' || next == ' ') { clipboard_paste_at_cursor(&E); i++; continue; } else { i++; continue; }
        }
        if (cmd[i] == 'h') {
            /* Accept both forms: 'hPAT' (no space) and 'h PAT' */
            int start = i + 1;
            if (start < L && cmd[start] == ' ') {
                while (start < L && cmd[start] == ' ') start++;
            }
            /* If there's no pattern after h, clear highlight */
            if (start >= L) {
                free(E.current_highlight);
                E.current_highlight = NULL;
                snprintf(E.msg, sizeof(E.msg), "Highlight cleared");
                E.msg_time = time(NULL);
                i = L; continue;
            }
            /* collect pattern: everything from 'start' to end or up to next space */
            char pat[512]; int pidx = 0; int j = start;
            while (j < L && pidx < (int)sizeof(pat)-1 && cmd[j] != ' ') { pat[pidx++] = cmd[j++]; }
            pat[pidx] = '\0';

            /* Validate pattern against current line so invalid patterns do not set a highlight
             * Supported forms:
             *  - single char: 'f' (highlight all occurrences)
             *  - single char with occurrence: 'r2' (highlight only 2nd occurrence of 'r')
             *  - two-char range: 'pr' (highlight from 'p' to next 'r')
             *  - two-char range with occurrence: 'pr2' (highlight from 'p' to 2nd 'r' after p)
             *  - literal substring: 'foo' (match substring)
             */
            const char *cline = (E.cy >= 0 && E.cy < E.numrows && E.rows[E.cy]) ? E.rows[E.cy] : "";
            int found = 0;
            int pat_len = (int)strlen(pat);

            /* Parse flexible pattern forms:
             *  a
             *  aN
             *  ab
             *  aNb
             *  abN
             *  aNbM
             * Any other form falls back to literal substring matching.
             */
            if (pat_len <= 0) { found = 0; }
            else {
                int idx = 0;
                char a = pat[idx++];
                long a_occ = 0;
                while (idx < pat_len && isdigit((unsigned char)pat[idx])) { a_occ = a_occ * 10 + (pat[idx] - '0'); if (a_occ > INT_MAX) a_occ = INT_MAX; idx++; }
                if (idx >= pat_len) {
                    /* single char, maybe with occurrence */
                    if (a_occ == 0) { if (strchr_icase(cline, a) != NULL) found = 1; }
                    else {
                        const char *p = cline; long cnt = 0;
                        while ((p = strchr_icase(p, a)) != NULL) { cnt++; if (cnt == a_occ) { found = 1; break; } p = p + 1; }
                    }
                } else {
                    /* there is another char; parse it as b and optional digits after */
                    char b = pat[idx++]; long b_occ = 0;
                    while (idx < pat_len && isdigit((unsigned char)pat[idx])) { b_occ = b_occ * 10 + (pat[idx] - '0'); if (b_occ > INT_MAX) b_occ = INT_MAX; idx++; }
                    if (idx != pat_len) {
                        /* trailing junk -> treat as literal substring */
                        if (strstr_icase(cline, pat) != NULL) found = 1;
                    } else {
                        /* Range-like pattern a (opt N) b (opt M) */
                        /* If user omitted the start-occurrence number but provided
                         * an end-occurrence (e.g. "ee3"), treat the omitted start
                         * as the first occurrence (a_occ == 1). */
                        if (a_occ == 0 && b_occ > 0) a_occ = 1;
                        if (a_occ > 0 && b_occ > 0) {
                            /* interpret as global occurrences: highlight from nth a to mth b if m>n and positions valid */
                            const char *p = cline; long cnt = 0; const char *startp = NULL; const char *endp = NULL;
                            while ((p = strchr_icase(p, a)) != NULL) { cnt++; if (cnt == a_occ) { startp = p; break; } p = p + 1; }
                            if (startp) {
                                p = cline; cnt = 0;
                                while ((p = strchr_icase(p, b)) != NULL) { cnt++; if (cnt == b_occ) { endp = p; break; } p = p + 1; }
                                if (endp && endp >= startp) found = 1;
                            }
                        } else if (a_occ > 0) {
                            /* start at nth a, find first b after it */
                            const char *p = cline; long cnt = 0; const char *startp = NULL;
                            while ((p = strchr_icase(p, a)) != NULL) { cnt++; if (cnt == a_occ) { startp = p; break; } p = p + 1; }
                            if (startp) {
                                const char *q = strchr_icase(startp + 1, b);
                                if (q) found = 1;
                            }
                        } else {
                            /* a_occ == 0: search each occurrence of a and try to find b occurrence after it
                             * if b_occ == 0 -> first b after a; else find b_occ-th b after that a.
                             */
                            const char *p = cline;
                            while ((p = strchr_icase(p, a)) != NULL) {
                                const char *q = p + 1; int cnt = 0; const char *q0 = q; int ok = 0;
                                if (b_occ == 0) {
                                    if (strchr_icase(q, b) != NULL) { ok = 1; }
                                } else {
                                    while ((q0 = strchr_icase(q0, b)) != NULL) { cnt++; q0++; if (cnt == b_occ) { ok = 1; break; } }
                                }
                                if (ok) { found = 1; break; }
                                p = p + 1;
                            }
                        }
                    }
                }
            }

            if (!found) {
                free(E.current_highlight);
                E.current_highlight = NULL;
                snprintf(E.msg, sizeof(E.msg), "No matches for '%s' on current line", pat);
                E.msg_time = time(NULL);
            } else {
                free(E.current_highlight);
                E.current_highlight = strdup(pat);
                snprintf(E.msg, sizeof(E.msg), "Highlight set to '%s'", pat);
                E.msg_time = time(NULL);
            }

            /* advance i past the processed chunk */
            i = j; continue;
        }
        if (cmd[i] == 'q') {
            char next = (i + 1 < L) ? cmd[i+1] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            // quit: check all tabs for unsaved changes, prompt individually
            int cancelled = 0;
            // First, check home tab (tab 1)
            if (CurTab == -1) {
                // home is current
                char *cur = serialize_buffer();
                int needs_save = 1;
                if (E.saved_snapshot) {
                    if (strcmp(cur ? cur : "", E.saved_snapshot ? E.saved_snapshot : "") == 0) needs_save = 0;
                }
                free(cur);
                if (needs_save) {
                    char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    const char *tabname = E.filename ? E.filename : "(No Name)";
                    // truncate tabname if too long to fit in buffer
                    char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                    int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                    if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                    int resp = 0;
                    while (1) {
                        int key = readKey(); if (key == -1) continue;
                        if (key == 's' || key == 'S') { resp = 's'; break; }
                        if (key == 'd' || key == 'D') { resp = 'd'; break; }
                        if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                    }
                    __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    if (resp == 'c') { cancelled = 1; }
                    if (resp == 's') { save_to_file(NULL); }
                    // resp == 'd': discard, do nothing
                }
            } else {
                // home is not current, check if it has unsaved changes
                if (HaveHomeTab) {
                    int needs_save = 1;
                    if (HomeTab.saved_snapshot) {
                        if (strcmp(HomeTab.snapshot ? HomeTab.snapshot : "", HomeTab.saved_snapshot ? HomeTab.saved_snapshot : "") == 0) needs_save = 0;
                    }
                    if (needs_save) {
                        char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        const char *tabname = HomeTab.name && HomeTab.name[0] ? HomeTab.name : "(No Name)";
                        // truncate tabname if too long to fit in buffer
                        char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                        int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                        if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                        int resp = 0;
                        while (1) {
                            int key = readKey(); if (key == -1) continue;
                            if (key == 's' || key == 'S') { resp = 's'; break; }
                            if (key == 'd' || key == 'D') { resp = 'd'; break; }
                            if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                        }
                        __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                        if (resp == 'c') { cancelled = 1; }
                        if (resp == 's') {
                            // save home tab: temporarily switch to it, save, switch back
                            int orig_cur = CurTab;
                            switch_to_home();
                            save_to_file(NULL);
                            if (orig_cur >= 0) switch_to_tab(orig_cur);
                        }
                        // resp == 'd': discard, do nothing
                    }
                }
            }
            // Now check each stored tab
            if (Tabs) for (int t = 0; t < NumTabs && !cancelled; t++) {
                int needs_save = 1;
                if (t == CurTab) {
                    char *cur = serialize_buffer();
                    if (cur) {
                        if (E.saved_snapshot && strcmp(E.saved_snapshot, cur) == 0) needs_save = 0;
                        free(cur);
                    }
                } else {
                    if (Tabs[t].saved_snapshot) {
                        if (strcmp(Tabs[t].snapshot ? Tabs[t].snapshot : "", Tabs[t].saved_snapshot ? Tabs[t].saved_snapshot : "") == 0) needs_save = 0;
                    }
                }
                if (needs_save) {
                    char __tmpbuf[512]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    const char *tabname = Tabs[t].name && Tabs[t].name[0] ? Tabs[t].name : "(No Name)";
                    // truncate tabname if too long to fit in buffer
                    char tabname_buf[256]; if (strlen(tabname) > sizeof(tabname_buf)-3) { memcpy(tabname_buf, tabname, sizeof(tabname_buf)-4); tabname_buf[sizeof(tabname_buf)-4] = '.'; tabname_buf[sizeof(tabname_buf)-3] = '.'; tabname_buf[sizeof(tabname_buf)-2] = '.'; tabname_buf[sizeof(tabname_buf)-1] = '\0'; tabname = tabname_buf; }
                    int pn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[1;97mTab\x1b[0m \x1b[96m'%s'\x1b[0m \x1b[1;97mhas unsaved changes\x1b[0m. \x1b[92m(s) Save\x1b[0m / \x1b[94m(d) Discard\x1b[0m / \x1b[93m(c) Cancel\x1b[0m: ", tabname);
                    if (pn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)pn);
                    int resp = 0;
                    while (1) {
                        int key = readKey(); if (key == -1) continue;
                        if (key == 's' || key == 'S') { resp = 's'; break; }
                        if (key == 'd' || key == 'D') { resp = 'd'; break; }
                        if (key == 'c' || key == 'C' || key == 27) { resp = 'c'; break; }
                    }
                    __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
                    if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
                    if (resp == 'c') { cancelled = 1; }
                    if (resp == 's') {
                        if (t == CurTab) {
                            save_to_file(NULL);
                        } else {
                            // save this tab: temporarily switch to it, save, switch back
                            int orig_cur = CurTab;
                            switch_to_tab(t);
                            save_to_file(NULL);
                            if (orig_cur >= 0 && orig_cur != t) switch_to_tab(orig_cur);
                            else if (orig_cur == -1) switch_to_home();
                        }
                    }
                    // resp == 'd': discard, do nothing
                }
            }
            if (cancelled) {
                snprintf(E.msg, sizeof(E.msg), "Quit cancelled"); E.msg_time = time(NULL);
                i++; continue;
            }
            // Now quit: remove swap files for all tabs
            // remove swap for home
            if (E.filename) {
                char *base = strrchr(E.filename, '/');
                const char *b = base ? base + 1 : E.filename;
                char swapbuf[1024];
                if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - E.filename), E.filename, b);
                else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
                unlink(swapbuf);
            }
            // remove swap for stored tabs
            if (Tabs) for (int t = 0; t < NumTabs; t++) {
                if (Tabs[t].name) {
                    char *base = strrchr(Tabs[t].name, '/');
                    const char *b = base ? base + 1 : Tabs[t].name;
                    char swapbuf[1024];
                    if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - Tabs[t].name), Tabs[t].name, b);
                    else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
                    unlink(swapbuf);
                }
            }
            write(STDOUT_FILENO, "\x1b[2J", 4); write(STDOUT_FILENO, "\x1b[H", 3); disableRawMode(); exit(0);
        }
        if (i + 1 < L && strncmp(&cmd[i], "qs", 2) == 0) {
            char next = (i + 2 < L) ? cmd[i+2] : '\0';
            if (!(next == '\0' || next == ' ')) { i++; continue; }
            i += 2;
            // quit and save: save all unsaved tabs, then quit
            // First, save home tab if needed
            if (CurTab == -1) {
                // home is current
                char *cur = serialize_buffer();
                int needs_save = 1;
                if (E.saved_snapshot) {
                    if (strcmp(cur ? cur : "", E.saved_snapshot ? E.saved_snapshot : "") == 0) needs_save = 0;
                }
                free(cur);
                if (needs_save) save_to_file(NULL);
            } else {
                // home is not current, check if it has unsaved changes
                if (HaveHomeTab) {
                    int needs_save = 1;
                    if (HomeTab.saved_snapshot) {
                        if (strcmp(HomeTab.snapshot ? HomeTab.snapshot : "", HomeTab.saved_snapshot ? HomeTab.saved_snapshot : "") == 0) needs_save = 0;
                    }
                    if (needs_save) {
                        // save home tab: temporarily switch to it, save, switch back
                        int orig_cur = CurTab;
                        switch_to_home();
                        save_to_file(NULL);
                        if (orig_cur >= 0) switch_to_tab(orig_cur);
                    }
                }
            }
            // Now save each stored tab if needed
            if (Tabs) {
                for (int t = 0; t < NumTabs; t++) {
                    int needs_save = 1;
                    if (Tabs[t].saved_snapshot) {
                        if (strcmp(Tabs[t].snapshot ? Tabs[t].snapshot : "", Tabs[t].saved_snapshot ? Tabs[t].saved_snapshot : "") == 0) needs_save = 0;
                    }
                    if (needs_save) {
                        // save this tab: temporarily switch to it, save, switch back
                        int orig_cur = CurTab;
                        switch_to_tab(t);
                        save_to_file(NULL);
                        if (orig_cur >= 0 && orig_cur != t) switch_to_tab(orig_cur);
                        else if (orig_cur == -1) switch_to_home();
                    }
                }
            }
            // Now quit: remove swap files for all tabs
            // remove swap for home
            if (E.filename) {
                char *base = strrchr(E.filename, '/');
                const char *b = base ? base + 1 : E.filename;
                char swapbuf[1024];
                if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - E.filename), E.filename, b);
                else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
                unlink(swapbuf);
            }
            // remove swap for stored tabs
            if (Tabs) for (int t = 0; t < NumTabs; t++) {
                if (Tabs[t].name) {
                    char *base = strrchr(Tabs[t].name, '/');
                    const char *b = base ? base + 1 : Tabs[t].name;
                    char swapbuf[1024];
                    if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - Tabs[t].name), Tabs[t].name, b);
                    else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
                    unlink(swapbuf);
                }
            }
            write(STDOUT_FILENO, "\x1b[2J", 4); write(STDOUT_FILENO, "\x1b[H", 3); disableRawMode(); exit(0);
        }

        // unknown token: skip
        i++;
    }
    return 0;
}
