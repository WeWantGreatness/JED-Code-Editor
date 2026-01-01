/* clipboard.c - Clipboard operations for the editor
 *
 * This module handles all clipboard-related operations including:
 * - System clipboard integration (wl-copy/wl-paste, xclip, xsel)
 * - Internal clipboard buffer management
 * - Copy operations (single line, multiple lines)
 * - Paste operations (at line, at cursor, with whitespace trimming)
 *
 * The clipboard module integrates with the system clipboard whenever possible,
 * falling back to an internal buffer when system clipboard tools are unavailable.
 */

#include "clipboard.h"
#include "jed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ============================================================================
 * System Clipboard Integration
 * ============================================================================ */

/**
 * Push text to system clipboard using available tools (wl-copy, xclip, xsel).
 * Tries tools in order until one succeeds.
 */
void clipboard_push_system(const char *text) {
    if (!text) return;
    FILE *p = popen("wl-copy -n 2>/dev/null", "w");
    if (!p) p = popen("xclip -selection clipboard -i 2>/dev/null", "w");
    if (!p) p = popen("xsel --clipboard --input 2>/dev/null", "w");
    if (!p) return;
    fputs(text, p);
    pclose(p);
}

/**
 * Pull text from system clipboard using available tools (wl-paste, xclip, xsel).
 * Returns allocated string that caller must free, or NULL on failure.
 */
char *clipboard_pull_system(void) {
    FILE *p = popen("wl-paste -n 2>/dev/null", "r");
    if (!p) p = popen("xclip -selection clipboard -o 2>/dev/null", "r");
    if (!p) p = popen("xsel --clipboard --output 2>/dev/null", "r");
    if (!p) return NULL;
    
    char buf[4096];
    size_t sz = 0;
    char *res = NULL;
    
    while (fgets(buf, sizeof(buf), p)) {
        size_t l = strlen(buf);
        char *nr = realloc(res, sz + l + 1);
        if (!nr) {
            free(res);
            res = NULL;
            break;
        }
        res = nr;
        memcpy(res + sz, buf, l);
        sz += l;
    }
    
    if (res) res[sz] = '\0';
    pclose(p);
    
    /* Trim trailing newlines/carriage returns */
    if (res) {
        while (sz > 0 && (res[sz-1] == '\n' || res[sz-1] == '\r')) {
            res[--sz] = '\0';
        }
    }
    
    return res;
}

/* ============================================================================
 * Helper Functions
 * ============================================================================ */

/**
 * Trim leading whitespace from a string.
 * Returns a newly allocated string that caller must free.
 */
char *clipboard_trim_leading_whitespace(const char *str) {
    while (*str && (*str == ' ' || *str == '\t')) str++;
    return strdup(str);
}

/* ============================================================================
 * Copy Operations
 * ============================================================================ */

/**
 * Copy a single line (1-based line number) to the clipboard.
 */
void clipboard_copy_line(struct Editor *ed, int line_num) {
    if (line_num < 1 || line_num > ed->numrows) {
        snprintf(ed->msg, sizeof(ed->msg), "Bad line %d", line_num);
        ed->msg_time = time(NULL);
        return;
    }
    
    free(ed->clipboard);
    ed->clipboard = strdup(ed->rows[line_num - 1]);
    clipboard_push_system(ed->clipboard);
    
    snprintf(ed->msg, sizeof(ed->msg), "Copied line %d", line_num);
    ed->msg_time = time(NULL);
}

/**
 * Copy multiple lines (1-based line numbers) to the clipboard.
 * Lines are joined with newlines in the clipboard buffer.
 */
void clipboard_copy_lines(struct Editor *ed, int *line_list, int count) {
    if (count <= 0) return;
    
    /* Calculate total length needed */
    size_t total_len = 0;
    for (int k = 0; k < count; k++) {
        int ln = line_list[k];
        if (ln < 1 || ln > ed->numrows) continue;
        total_len += strlen(ed->rows[ln - 1]) + 1; /* +1 for \n */
    }
    
    if (total_len == 0) {
        snprintf(ed->msg, sizeof(ed->msg), "No valid lines to copy");
        ed->msg_time = time(NULL);
        return;
    }
    
    char *buf = malloc(total_len);
    if (!buf) {
        snprintf(ed->msg, sizeof(ed->msg), "Memory error");
        ed->msg_time = time(NULL);
        return;
    }
    
    buf[0] = '\0';
    for (int k = 0; k < count; k++) {
        int ln = line_list[k];
        if (ln < 1 || ln > ed->numrows) continue;
        if (buf[0]) strcat(buf, "\n");
        strcat(buf, ed->rows[ln - 1]);
    }
    
    free(ed->clipboard);
    ed->clipboard = buf;
    clipboard_push_system(ed->clipboard);
    
    snprintf(ed->msg, sizeof(ed->msg), "Copied %d lines", count);
    ed->msg_time = time(NULL);
}

/* ============================================================================
 * Paste Operations
 * ============================================================================ */

/**
 * Paste clipboard contents at line N (1-based), appending to the end of the line.
 * If the line is blank/whitespace-only, replaces it.
 * Multi-line clipboards insert additional lines after the target.
 */
void clipboard_paste_at_line(struct Editor *ed, int line_num) {
    if (!ed->clipboard) {
        char *sys = clipboard_pull_system();
        if (sys) {
            ed->clipboard = sys;
        } else {
            snprintf(ed->msg, sizeof(ed->msg), "Clipboard empty");
            ed->msg_time = time(NULL);
            return;
        }
    }
    
    int at = line_num;
    if (at < 1) at = 1;
    if (at > ed->numrows) at = ed->numrows + 1;
    int target_idx = at - 1;
    const char *p = ed->clipboard;
    
    /* If target exists and is non-blank, append first clipboard line to it */
    if (target_idx >= 0 && target_idx < ed->numrows) {
        char *t = ed->rows[target_idx];
        int j = 0;
        int onlyws = 1;
        while (t[j]) {
            if (t[j] != ' ' && t[j] != '\t' && t[j] != '\r' && t[j] != '\n') {
                onlyws = 0;
                break;
            }
            j++;
        }
        
        /* Find first clipboard line */
        const char *nl = strchr(p, '\n');
        size_t first_len = nl ? (size_t)(nl - p) : strlen(p);
        
        /* Insertion column: append to end */
        int insert_col = (int)strlen(ed->rows[target_idx]);
        
        if (onlyws) {
            /* Replace blank row with first clipboard line */
            free(ed->rows[target_idx]);
            ed->rows[target_idx] = malloc(first_len + 1);
            if (!ed->rows[target_idx]) die("malloc");
            memcpy(ed->rows[target_idx], p, first_len);
            ed->rows[target_idx][first_len] = '\0';
            
            ed->cy = target_idx;
            ed->cx = (int)strlen(ed->rows[target_idx]);
            editorScroll();
            
            /* Insert remaining lines after target */
            const char *rest = nl ? (nl + 1) : NULL;
            while (rest && *rest) {
                const char *n2 = strchr(rest, '\n');
                size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
                begin_batch();
                editorInsertRow(target_idx + 1, "");
                free(ed->rows[target_idx + 1]);
                ed->rows[target_idx + 1] = malloc(L + 1);
                if (!ed->rows[target_idx + 1]) die("malloc");
                memcpy(ed->rows[target_idx + 1], rest, L);
                ed->rows[target_idx + 1][L] = '\0';
                end_batch();
                target_idx++;
                rest = n2 ? (n2 + 1) : NULL;
            }
            
            snprintf(ed->msg, sizeof(ed->msg), "Pasted into line %d", at);
            ed->msg_time = time(NULL);
            save_snapshot();
            return;
        } else {
            /* Insert first line at append position */
            int oldlen = (int)strlen(ed->rows[target_idx]);
            int ins = insert_col;
            if (ins < 0) ins = 0;
            if (ins > oldlen) ins = oldlen;
            
            char *newrow = malloc(oldlen + (int)first_len + 1);
            if (!newrow) die("malloc");
            memcpy(newrow, ed->rows[target_idx], ins);
            memcpy(newrow + ins, p, first_len);
            memcpy(newrow + ins + first_len, ed->rows[target_idx] + ins, oldlen - ins + 1);
            free(ed->rows[target_idx]);
            ed->rows[target_idx] = newrow;
            
            /* Insert remaining lines */
            const char *rest = nl ? (nl + 1) : NULL;
            int last_idx = target_idx;
            while (rest && *rest) {
                const char *n2 = strchr(rest, '\n');
                size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
                begin_batch();
                editorInsertRow(last_idx + 1, "");
                free(ed->rows[last_idx + 1]);
                ed->rows[last_idx + 1] = malloc(L + 1);
                if (!ed->rows[last_idx + 1]) die("malloc");
                memcpy(ed->rows[last_idx + 1], rest, L);
                ed->rows[last_idx + 1][L] = '\0';
                end_batch();
                last_idx++;
                rest = n2 ? (n2 + 1) : NULL;
            }
            
            ed->cy = last_idx;
            ed->cx = (int)strlen(ed->rows[last_idx]);
            editorScroll();
            
            snprintf(ed->msg, sizeof(ed->msg), "Pasted at line %d", at);
            ed->msg_time = time(NULL);
            save_snapshot();
            return;
        }
    }
    
    /* Target doesn't exist - insert lines starting at position */
    int insert_idx = at - 1;
    const char *rest = p;
    int last_idx = insert_idx - 1;
    
    while (rest && *rest) {
        const char *n2 = strchr(rest, '\n');
        size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
        begin_batch();
        editorInsertRow(last_idx + 1, "");
        free(ed->rows[last_idx + 1]);
        ed->rows[last_idx + 1] = malloc(L + 1);
        if (!ed->rows[last_idx + 1]) die("malloc");
        memcpy(ed->rows[last_idx + 1], rest, L);
        ed->rows[last_idx + 1][L] = '\0';
        end_batch();
        last_idx++;
        rest = n2 ? (n2 + 1) : NULL;
    }
    
    ed->cy = last_idx;
    ed->cx = (int)strlen(ed->rows[last_idx]);
    editorScroll();
    
    snprintf(ed->msg, sizeof(ed->msg), "Pasted at line %d", at);
    ed->msg_time = time(NULL);
    save_snapshot();
}

/**
 * Paste clipboard contents at the front (column 0) of line N.
 * Similar to clipboard_paste_at_line but inserts at the beginning instead of end.
 */
void clipboard_paste_at_line_front(struct Editor *ed, int line_num) {
    if (!ed->clipboard) {
        char *sys = clipboard_pull_system();
        if (sys) {
            ed->clipboard = sys;
        } else {
            snprintf(ed->msg, sizeof(ed->msg), "Clipboard empty");
            ed->msg_time = time(NULL);
            return;
        }
    }
    
    int at = line_num;
    if (at < 1) at = 1;
    if (at > ed->numrows) at = ed->numrows + 1;
    int target_idx = at - 1;
    const char *p = ed->clipboard;
    
    if (target_idx >= 0 && target_idx < ed->numrows) {
        char *t = ed->rows[target_idx];
        int j = 0;
        int onlyws = 1;
        while (t[j]) {
            if (t[j] != ' ' && t[j] != '\t' && t[j] != '\r' && t[j] != '\n') {
                onlyws = 0;
                break;
            }
            j++;
        }
        
        const char *nl = strchr(p, '\n');
        size_t first_len = nl ? (size_t)(nl - p) : strlen(p);
        
        /* Insertion column: front (0) */
        int insert_col = 0;
        
        if (onlyws) {
            free(ed->rows[target_idx]);
            ed->rows[target_idx] = malloc(first_len + 1);
            if (!ed->rows[target_idx]) die("malloc");
            memcpy(ed->rows[target_idx], p, first_len);
            ed->rows[target_idx][first_len] = '\0';
            
            ed->cy = target_idx;
            ed->cx = (int)strlen(ed->rows[target_idx]);
            editorScroll();
            
            const char *rest = nl ? (nl + 1) : NULL;
            while (rest && *rest) {
                const char *n2 = strchr(rest, '\n');
                size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
                begin_batch();
                editorInsertRow(target_idx + 1, "");
                free(ed->rows[target_idx + 1]);
                ed->rows[target_idx + 1] = malloc(L + 1);
                if (!ed->rows[target_idx + 1]) die("malloc");
                memcpy(ed->rows[target_idx + 1], rest, L);
                ed->rows[target_idx + 1][L] = '\0';
                end_batch();
                target_idx++;
                rest = n2 ? (n2 + 1) : NULL;
            }
            
            snprintf(ed->msg, sizeof(ed->msg), "Pasted into line %d", at);
            ed->msg_time = time(NULL);
            save_snapshot();
            return;
        } else {
            int oldlen = (int)strlen(ed->rows[target_idx]);
            int ins = insert_col;
            if (ins < 0) ins = 0;
            if (ins > oldlen) ins = oldlen;
            
            char *newrow = malloc(oldlen + (int)first_len + 1);
            if (!newrow) die("malloc");
            memcpy(newrow, ed->rows[target_idx], ins);
            memcpy(newrow + ins, p, first_len);
            memcpy(newrow + ins + first_len, ed->rows[target_idx] + ins, oldlen - ins + 1);
            free(ed->rows[target_idx]);
            ed->rows[target_idx] = newrow;
            
            const char *rest = nl ? (nl + 1) : NULL;
            int last_idx = target_idx;
            while (rest && *rest) {
                const char *n2 = strchr(rest, '\n');
                size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
                begin_batch();
                editorInsertRow(last_idx + 1, "");
                free(ed->rows[last_idx + 1]);
                ed->rows[last_idx + 1] = malloc(L + 1);
                if (!ed->rows[last_idx + 1]) die("malloc");
                memcpy(ed->rows[last_idx + 1], rest, L);
                ed->rows[last_idx + 1][L] = '\0';
                end_batch();
                last_idx++;
                rest = n2 ? (n2 + 1) : NULL;
            }
            
            ed->cy = last_idx;
            ed->cx = (int)strlen(ed->rows[last_idx]);
            editorScroll();
            
            snprintf(ed->msg, sizeof(ed->msg), "Pasted at line %d", at);
            ed->msg_time = time(NULL);
            save_snapshot();
            return;
        }
    }
    
    /* Target doesn't exist */
    int insert_idx = at - 1;
    const char *rest = p;
    int last_idx = insert_idx - 1;
    
    while (rest && *rest) {
        const char *n2 = strchr(rest, '\n');
        size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
        begin_batch();
        editorInsertRow(last_idx + 1, "");
        free(ed->rows[last_idx + 1]);
        ed->rows[last_idx + 1] = malloc(L + 1);
        if (!ed->rows[last_idx + 1]) die("malloc");
        memcpy(ed->rows[last_idx + 1], rest, L);
        ed->rows[last_idx + 1][L] = '\0';
        end_batch();
        last_idx++;
        rest = n2 ? (n2 + 1) : NULL;
    }
    
    ed->cy = last_idx;
    ed->cx = (int)strlen(ed->rows[last_idx]);
    editorScroll();
    
    snprintf(ed->msg, sizeof(ed->msg), "Pasted at line %d", at);
    ed->msg_time = time(NULL);
    save_snapshot();
}

/**
 * Paste clipboard contents at the current cursor position.
 * Trims leading whitespace from each line before pasting.
 * Single-line clipboard inserts into current row.
 * Multi-line clipboard splits the current row and inserts lines between.
 */
void clipboard_paste_at_cursor(struct Editor *ed) {
    if (!ed->clipboard) {
        char *sys = clipboard_pull_system();
        if (sys) {
            ed->clipboard = sys;
        } else {
            snprintf(ed->msg, sizeof(ed->msg), "Clipboard empty");
            ed->msg_time = time(NULL);
            return;
        }
    }
    
    /* Create trimmed clipboard: trim leading whitespace from each line */
    char *trimmed_clipboard = NULL;
    size_t trimmed_len = 0;
    const char *p = ed->clipboard;
    
    while (*p) {
        const char *line_start = p;
        const char *line_end = strchr(p, '\n');
        if (!line_end) line_end = p + strlen(p);
        
        char *trimmed_line = clipboard_trim_leading_whitespace(line_start);
        size_t line_len = strlen(trimmed_line);
        
        if (line_end - line_start > 0) {
            trimmed_clipboard = realloc(trimmed_clipboard, trimmed_len + line_len + 1);
            if (!trimmed_clipboard) die("malloc");
            memcpy(trimmed_clipboard + trimmed_len, trimmed_line, line_len);
            trimmed_len += line_len;
            if (*line_end == '\n') {
                trimmed_clipboard[trimmed_len++] = '\n';
            }
        }
        
        free(trimmed_line);
        p = (*line_end == '\n') ? line_end + 1 : line_end;
    }
    
    if (trimmed_clipboard) trimmed_clipboard[trimmed_len] = '\0';
    const char *clipboard_to_use = trimmed_clipboard ? trimmed_clipboard : ed->clipboard;
    
    /* Ensure valid cursor position */
    if (ed->cy < 0) ed->cy = 0;
    if (ed->cy >= ed->numrows) {
        while (ed->numrows <= ed->cy) editorAppendRow("");
    }
    
    char *row = ed->rows[ed->cy];
    int rowlen = (int)strlen(row);
    if (ed->cx < 0) ed->cx = 0;
    if (ed->cx > rowlen) ed->cx = rowlen;
    
    p = clipboard_to_use;
    const char *nl = strchr(p, '\n');
    
    if (!nl) {
        /* Single-line clipboard: insert into current row */
        size_t addlen = strlen(p);
        char *newrow = malloc(rowlen + (int)addlen + 1);
        if (!newrow) die("malloc");
        memcpy(newrow, row, ed->cx);
        memcpy(newrow + ed->cx, p, addlen);
        memcpy(newrow + ed->cx + addlen, row + ed->cx, rowlen - ed->cx + 1);
        free(ed->rows[ed->cy]);
        ed->rows[ed->cy] = newrow;
        ed->cx += (int)addlen;
        editorScroll();
        
        snprintf(ed->msg, sizeof(ed->msg), "Pasted at cursor");
        ed->msg_time = time(NULL);
        save_snapshot();
        free(trimmed_clipboard);
        return;
    }
    
    /* Multi-line clipboard: split current row */
    size_t first_len = (size_t)(nl - p);
    char *first_part = malloc(ed->cx + (int)first_len + 1);
    if (!first_part) die("malloc");
    memcpy(first_part, row, ed->cx);
    memcpy(first_part + ed->cx, p, first_len);
    first_part[ed->cx + first_len] = '\0';
    free(ed->rows[ed->cy]);
    ed->rows[ed->cy] = first_part;
    
    int last_idx = ed->cy;
    const char *rest = nl + 1;
    
    while (rest && *rest) {
        const char *n2 = strchr(rest, '\n');
        size_t L = n2 ? (size_t)(n2 - rest) : strlen(rest);
        begin_batch();
        editorInsertRow(last_idx + 1, "");
        free(ed->rows[last_idx + 1]);
        ed->rows[last_idx + 1] = malloc(L + 1);
        if (!ed->rows[last_idx + 1]) die("malloc");
        memcpy(ed->rows[last_idx + 1], rest, L);
        ed->rows[last_idx + 1][L] = '\0';
        end_batch();
        last_idx++;
        rest = n2 ? (n2 + 1) : NULL;
    }
    
    ed->cy = last_idx;
    ed->cx = (int)strlen(ed->rows[last_idx]);
    editorScroll();
    
    snprintf(ed->msg, sizeof(ed->msg), "Pasted at cursor (multi-line)");
    ed->msg_time = time(NULL);
    save_snapshot();
    free(trimmed_clipboard);
}
