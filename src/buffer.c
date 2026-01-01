/*
 * buffer.c - Buffer and row management operations
 *
 * This module handles the text buffer: row allocation, serialization,
 * and load/save state tracking. Following Vim's buffer.c philosophy.
 */

#include "jed.h"
#include "buffer.h"

/* External editor state */
extern struct Editor E;

/* Append a new row at the end of the buffer */
void editorAppendRow(const char *s) {
    char *line = strdup(s ? s : "");
    if (!line) die("strdup");
    char **newrows = realloc(E.rows, sizeof(char*) * (E.numrows + 1));
    if (!newrows) die("realloc");
    E.rows = newrows;
    E.rows[E.numrows] = line;
    E.numrows++;
}

/* Insert a new row at position `at` */
void editorInsertRow(int at, const char *s) {
    if (at < 0 || at > E.numrows) return; /* guard */
    char *line = strdup(s ? s : "");
    if (!line) die("strdup");
    char **newrows = realloc(E.rows, sizeof(char*) * (E.numrows + 1));
    if (!newrows) die("realloc");
    E.rows = newrows;
    memmove(&E.rows[at+1], &E.rows[at], sizeof(char*) * (E.numrows - at));
    E.rows[at] = line;
    E.numrows++;
}

/* Free all rows in the buffer */
void editorFreeRows(void) {
    for (int i = 0; i < E.numrows; i++) free(E.rows[i]);
    free(E.rows);
    E.rows = NULL;
    E.numrows = 0;
}

/* Serialize buffer to a single string (caller must free) */
char *serialize_buffer(void) {
    size_t total = 0;
    for (int i = 0; i < E.numrows; i++) total += strlen(E.rows[i]) + 1; /* +1 for newline */
    char *s = malloc(total + 1);
    if (!s) return NULL;
    char *p = s;
    for (int i = 0; i < E.numrows; i++) {
        size_t len = strlen(E.rows[i]);
        memcpy(p, E.rows[i], len);
        p += len;
        *p++ = '\n';
    }
    if (p != s) p[-1] = '\0'; else *p = '\0';
    return s;
}

/* Load buffer content from a string */
void load_buffer_from_string(const char *s) {
    editorFreeRows();
    if (!s || *s == '\0') {
        editorAppendRow("");
        return;
    }
    const char *p = s;
    const char *line_start = p;
    while (*p) {
        if (*p == '\n') {
            size_t len = p - line_start;
            char *row = malloc(len + 1);
            if (!row) die("malloc");
            memcpy(row, line_start, len);
            row[len] = '\0';
            char **newrows = realloc(E.rows, sizeof(char*) * (E.numrows + 1));
            if (!newrows) die("realloc");
            E.rows = newrows;
            E.rows[E.numrows++] = row;
            p++;
            line_start = p;
        } else {
            p++;
        }
    }
    /* last line if not terminated by newline */
    if (p > line_start) {
        size_t len = p - line_start;
        char *row = malloc(len + 1);
        if (!row) die("malloc");
        memcpy(row, line_start, len);
        row[len] = '\0';
        char **newrows = realloc(E.rows, sizeof(char*) * (E.numrows + 1));
        if (!newrows) die("realloc");
        E.rows = newrows;
        E.rows[E.numrows++] = row;
    }
}

/* Check if current buffer has unsaved changes */
int is_unsaved(void) {
    if (!E.saved_snapshot) return 1; /* no saved snapshot means unsaved */
    char *current = serialize_buffer();
    if (!current) return 1; /* error, assume unsaved */
    int unsaved = strcmp(current, E.saved_snapshot) != 0;
    free(current);
    return unsaved;
}
