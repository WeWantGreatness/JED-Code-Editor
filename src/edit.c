/*
 * edit.c - Text editing operations (insert, delete, newline)
 *
 * This module handles character insertion, deletion, and newline handling
 * with auto-indentation support. Following Vim's philosophy where edit.c
 * contains all insert-mode text manipulation.
 */

#include "jed.h"
#include "edit.h"
#include "undo.h"
#include <ctype.h>

/* External editor state */
extern struct Editor E;
extern struct JedConfig conf;

/* Forward declarations for functions in editor_min.c */
extern void editorAppendRow(const char *s);
extern void editorInsertRow(int at, const char *s);
extern void editorScroll(void);

/* Compute leading indentation in spaces (tabs count as conf.indent_size) */
int compute_leading_spaces(const char *s) {
    int i = 0;
    int width = 0;
    while (s[i]) {
        if (s[i] == ' ') {
            width += 1;
            i++;
        } else if (s[i] == '\t') {
            width += conf.indent_size;
            i++;
        } else {
            break;
        }
    }
    return width;
}

/* Create indentation string for a given space width, respecting conf.use_tabs */
char *make_indent_string(int indent_spaces) {
    if (indent_spaces <= 0) return strdup("");
    if (conf.use_tabs) {
        int tabs = indent_spaces / conf.indent_size;
        int spaces = indent_spaces % conf.indent_size;
        int need = tabs + spaces;
        char *s = malloc(need + 1);
        if (!s) return NULL;
        int p = 0;
        for (int i = 0; i < tabs; i++) s[p++] = '\t';
        for (int i = 0; i < spaces; i++) s[p++] = ' ';
        s[p] = '\0';
        return s;
    } else {
        char *s = malloc(indent_spaces + 1);
        if (!s) return NULL;
        for (int i = 0; i < indent_spaces; i++) s[i] = ' ';
        s[indent_spaces] = '\0';
        return s;
    }
}

/* Insert a single character at the cursor position */
void editorInsertChar(int c) {
    if (E.cy < 0) E.cy = 0;
    if (E.cy >= E.numrows) {
        /* create missing rows up to cy */
        while (E.numrows <= E.cy) editorAppendRow("");
    }

    /* snapshot before the edit so an undo will restore the state prior to the typing group */
    maybe_snapshot(EDIT_KIND_INSERT);

    char *row = E.rows[E.cy];
    int len = strlen(row);
    if (E.cx < 0) E.cx = 0;
    if (E.cx > len) E.cx = len;

    char *newrow = malloc(len + 2 + 1); /* +1 for new char, +1 for NUL */
    if (!newrow) die("malloc");
    memcpy(newrow, row, E.cx);
    newrow[E.cx] = (char)c;
    memcpy(newrow + E.cx + 1, row + E.cx, len - E.cx + 1);

    free(E.rows[E.cy]);
    E.rows[E.cy] = newrow;
    E.cx++;
    editorScroll();
}

/* Insert a newline at the cursor position with auto-indentation */
void editorInsertNewline(void) {
    if (E.cy < 0) E.cy = 0;
    /* snapshot before the edit so undo restores pre-newline state */
    maybe_snapshot(EDIT_KIND_NEWLINE);
    if (E.cy >= E.numrows) {
        editorAppendRow("");
        E.cy = E.numrows - 1;
        E.cx = 0;
        editorScroll();
        return;
    }
    char *row = E.rows[E.cy];
    int len = strlen(row);
    if (E.cx < 0) E.cx = 0;
    if (E.cx > len) E.cx = len;

    /* current row becomes left part */
    char *left = strndup(row, E.cx);
    if (!left) die("strndup");
    /* new row is right part */
    char *right = strdup(row + E.cx);
    if (!right) die("strdup");

    free(E.rows[E.cy]);
    E.rows[E.cy] = left;
    editorInsertRow(E.cy + 1, right);
    free(right);

    E.cy++;
    /* compute indentation for new row based on current (left) row */
    int base_indent = compute_leading_spaces(E.rows[E.cy - 1]);
    int lasti = (int)strlen(E.rows[E.cy - 1]) - 1;
    while (lasti >= 0 && isspace((unsigned char)E.rows[E.cy - 1][lasti])) lasti--;
    char lastch = (lasti >= 0) ? E.rows[E.cy - 1][lasti] : '\0';
    int add = 0;
    if (lastch == '{' || lastch == ':') add = conf.indent_size;
    int new_indent = base_indent + add;
    if (new_indent < 0) new_indent = 0;
    char *ind = make_indent_string(new_indent);
    if (ind && *ind) {
        char *orig = E.rows[E.cy];
        int origlen = strlen(orig);
        int indlen = (int)strlen(ind);
        char *newrow = malloc(indlen + origlen + 1);
        if (newrow) {
            memcpy(newrow, ind, indlen);
            memcpy(newrow + indlen, orig, origlen + 1);
            free(E.rows[E.cy]);
            E.rows[E.cy] = newrow;
            E.cx = indlen;
        }
        free(ind);
    } else {
        E.cx = 0;
    }
    editorScroll();
}

/* Delete the character before the cursor (backspace) */
void editorDelChar(void) {
    if (E.cy < 0 || E.cy >= E.numrows) return;
    /* snapshot before deletion so undo will restore the state before the delete group */
    maybe_snapshot(EDIT_KIND_DELETE);
    char *row = E.rows[E.cy];
    int len = strlen(row);
    if (E.cx > 0) {
        /* remove char to left */
        memmove(row + E.cx - 1, row + E.cx, len - E.cx + 1);
        E.cx--;
    } else if (E.cx == 0 && E.cy > 0) {
        /* join with previous row */
        int prevlen = strlen(E.rows[E.cy - 1]);
        char *newrow = malloc(prevlen + len + 1);
        if (!newrow) die("malloc");
        memcpy(newrow, E.rows[E.cy - 1], prevlen);
        memcpy(newrow + prevlen, row, len + 1);
        free(E.rows[E.cy - 1]);
        E.rows[E.cy - 1] = newrow;
        /* remove current row */
        free(E.rows[E.cy]);
        memmove(&E.rows[E.cy], &E.rows[E.cy + 1], sizeof(char*) * (E.numrows - E.cy - 1));
        E.numrows--;
        E.cy--;
        E.cx = prevlen;
    }
    editorScroll();
    maybe_snapshot(EDIT_KIND_DELETE);
}
