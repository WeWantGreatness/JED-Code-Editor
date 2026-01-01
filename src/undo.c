/* undo.c - Undo/redo history management
 *
 * This module handles:
 * - History snapshot creation and storage
 * - Undo/redo navigation
 * - Edit grouping (consecutive similar edits grouped together)
 * - Swap file creation for crash recovery
 */

#define _DEFAULT_SOURCE
#include "undo.h"
#include "jed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <time.h>

/* External functions from editor_min.c */
extern char *serialize_buffer(void);
extern void load_buffer_from_string(const char *s);

/* ============================================================================
 * Time Helpers
 * ============================================================================ */

static long long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

/* ============================================================================
 * Snapshot Management
 * ============================================================================ */

void save_snapshot(void) {
    char *snapshot = serialize_buffer();
    if (!snapshot) return;
    
    /* Avoid pushing duplicate consecutive snapshots */
    if (E.history_count > 0 && E.history[E.history_count - 1] && 
        strcmp(E.history[E.history_count - 1], snapshot) == 0) {
        free(snapshot);
        return;
    }
    
    /* Truncate future redo history */
    for (int i = E.history_idx + 1; i < E.history_count; i++) {
        free(E.history[i]);
    }
    E.history_count = E.history_idx + 1;
    
    char **newhist = realloc(E.history, sizeof(char*) * (E.history_count + 1));
    if (!newhist) {
        free(snapshot);
        return;
    }
    E.history = newhist;
    E.history[E.history_count++] = snapshot;
    E.history_idx = E.history_count - 1;
    
    /* Cap history at limit */
    if (E.history_count > HISTORY_LIMIT) {
        free(E.history[0]);
        memmove(&E.history[0], &E.history[1], sizeof(char*) * (E.history_count - 1));
        E.history_count--;
        E.history_idx--;
        char **shrink = realloc(E.history, sizeof(char*) * E.history_count);
        if (shrink) E.history = shrink;
    }
}

/* ============================================================================
 * Batch Mode
 * ============================================================================ */

void begin_batch(void) {
    E.batching++;
}

void end_batch(void) {
    if (E.batching > 0) E.batching--;
}

/* ============================================================================
 * Edit Grouping
 * ============================================================================ */

void maybe_snapshot(int kind) {
    if (E.batching) return;
    
    long long now = now_ms();
    if (E.last_edit_kind == kind && (now - E.last_edit_time_ms) < EDIT_GROUP_MS) {
        E.last_edit_time_ms = now;
        return;
    }
    
    save_snapshot();
    
    /* Write swap file for crash recovery if we have a filename */
    if (E.filename) {
        char *s = serialize_buffer();
        if (s) {
            char *sw = NULL;
            char *base = strrchr(E.filename, '/');
            const char *b = base ? base + 1 : E.filename;
            
            if (base) {
                size_t dlen = base - E.filename;
                size_t need = dlen + 1 + 1 + strlen(b) + 5 + 1;
                sw = malloc(need);
                if (sw) snprintf(sw, need, "%.*s/.%s.swp", (int)dlen, E.filename, b);
            } else {
                size_t need = 1 + strlen(b) + 4 + 1;
                sw = malloc(need);
                if (sw) snprintf(sw, need, ".%s.swp", b);
            }
            
            if (sw) {
                FILE *f = fopen(sw, "w");
                if (f) {
                    fwrite(s, 1, strlen(s), f);
                    fclose(f);
                    chmod(sw, S_IRUSR | S_IWUSR);
                }
                free(sw);
            }
            free(s);
        }
    }
    
    E.last_edit_kind = kind;
    E.last_edit_time_ms = now;
}

/* ============================================================================
 * Snapshot Loading
 * ============================================================================ */

static void load_snapshot(int idx) {
    if (idx < 0 || idx >= E.history_count) return;
    load_buffer_from_string(E.history[idx]);
    if (E.cy >= E.numrows) E.cy = E.numrows - 1;
    if (E.cy < 0) E.cy = 0;
    if (E.cx > (int)strlen(E.rows[E.cy])) E.cx = strlen(E.rows[E.cy]);
}

/* ============================================================================
 * Undo/Redo Commands
 * ============================================================================ */

void undo_cmd(void) {
    if (E.history_idx > 0) {
        E.history_idx--;
        load_snapshot(E.history_idx);
        snprintf(E.msg, sizeof(E.msg), "Undo (%d/%d)", E.history_idx, E.history_count - 1);
        E.msg_time = time(NULL);
    } else {
        snprintf(E.msg, sizeof(E.msg), "No more undo (%d/%d)", E.history_idx, E.history_count - 1);
        E.msg_time = time(NULL);
    }
}

void redo_cmd(void) {
    if (E.history_idx + 1 < E.history_count) {
        E.history_idx++;
        load_snapshot(E.history_idx);
        snprintf(E.msg, sizeof(E.msg), "Redo (%d/%d)", E.history_idx, E.history_count - 1);
        E.msg_time = time(NULL);
    } else {
        snprintf(E.msg, sizeof(E.msg), "No more redo (%d/%d)", E.history_idx, E.history_count - 1);
        E.msg_time = time(NULL);
    }
}
