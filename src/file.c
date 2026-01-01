/* file.c - File operations (save, open, etc.)
 *
 * This module handles file I/O operations:
 * - Saving buffers to files
 * - Opening files in current window or new tabs
 * - Swap file management
 */

#define _GNU_SOURCE
#include "file.h"
#include "jed.h"
#include "buffer.h"
#include "undo.h"
#include "tabs.h"
#include "terminal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

/* External references */
extern struct Editor E;
extern struct JedConfig conf;
extern int CurTab;
extern int NumTabs;
extern struct Tab *Tabs;

/* Forward declarations for functions in other modules */
void set_language_from_filename(const char *fname);
void editorScroll(void);
int execute_command(const char *cmd);

/* ============================================================================
 * File Save Operations
 * ============================================================================ */

void save_to_file(const char *fname) {
    const char *use = fname;
    if (!use) use = (E.filename ? E.filename : "editor_save.txt");
    FILE *f = fopen(use, "w");
    if (!f) { snprintf(E.msg, sizeof(E.msg), "Save failed: %s", strerror(errno)); E.msg_time = time(NULL); return; }
    for (int i = 0; i < E.numrows; i++) {
        fprintf(f, "%s\n", E.rows[i]);
    }
    fclose(f);
    // update saved snapshot so we can detect unsaved changes
    free(E.saved_snapshot);
    E.saved_snapshot = serialize_buffer();
    // if we're in a tab, update that tab's saved snapshot too
    if (CurTab >= 0 && CurTab < NumTabs) {
        free(Tabs[CurTab].saved_snapshot);
        Tabs[CurTab].saved_snapshot = E.saved_snapshot ? strdup(E.saved_snapshot) : NULL;
    }
    // record filename if given
    if (fname) {
        free(E.filename);
        E.filename = strdup(fname);
    }
    snprintf(E.msg, sizeof(E.msg), "Saved %s", use); E.msg_time = time(NULL);
    // remove swap file after a successful save
    if (E.filename) {
        char *base = strrchr(E.filename, '/');
        const char *b = base ? base + 1 : E.filename;
        char swapbuf[1024];
        if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - E.filename), E.filename, b);
        else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
        unlink(swapbuf);
    }
    // if we were waiting for the user to save the build file before running
    if (E.awaiting_buildfile_save && E.post_edit_cmd[0]) {
        // run the command using internal shim so output is captured in config/last_build.log
        char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", E.post_edit_cmd);
        // clear flag BEFORE running in case run triggers other saves
        E.awaiting_buildfile_save = 0; E.post_edit_cmd[0] = '\0';
        int st = execute_command(runcmd);
        (void)st; // we don't currently have a secondary run command to execute here
    }
}

/* ============================================================================
 * File Open Operations
 * ============================================================================ */

void open_file_in_current_window_no_push(const char *fname) {
    E.welcome_visible = 0;
    FILE *f = fopen(fname, "r");
    if (!f) {
        // prompt to create
        char __tmpbuf[64]; int __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows);
        if (__tmpn > 0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
        const char *fn_prompt2 = "\x1b[93mFile not found. Create?\x1b[0m \x1b[92m(y)\x1b[0m \x1b[91m(n)\x1b[0m ";
        write(STDOUT_FILENO, fn_prompt2, strlen(fn_prompt2));
        int resp = 0;
        while (1) {
            int key = readKey();
            if (key == -1) continue;
            if (key=='y'||key=='Y') { resp='y'; break; }
            if (key=='n'||key=='N'||key==27) { resp='n'; break; }
        }
        __tmpn = snprintf(__tmpbuf, sizeof(__tmpbuf), "\x1b[%d;1H\x1b[K", E.screenrows); if (__tmpn>0) write(STDOUT_FILENO, __tmpbuf, (size_t)__tmpn);
        if (resp != 'y') { snprintf(E.msg, sizeof(E.msg), "Open cancelled"); E.msg_time = time(NULL); return; }
        free(E.filename); E.filename = strdup(fname); free(E.saved_snapshot); E.saved_snapshot = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); set_language_from_filename(fname); snprintf(E.msg, sizeof(E.msg), "New file %s", fname); E.msg_time = time(NULL);
        /* Ensure new file opens at the top */
        E.cy = 0; E.cx = 0; E.row_offset = 0; E.col_offset = 0; editorScroll();
    } else {
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        char *buf = malloc(sz + 1); if (buf) { fread(buf, 1, sz, f); buf[sz] = '\0'; load_buffer_from_string(buf); free(buf); free(E.filename); E.filename = strdup(fname); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer(); set_language_from_filename(fname); snprintf(E.msg, sizeof(E.msg), "Opened %s", fname); E.msg_time = time(NULL);
            /* Ensure opened file shows from the top */
            E.cy = 0; E.cx = 0; E.row_offset = 0; E.col_offset = 0; editorScroll(); }
        fclose(f);
    }
}

void open_file_in_new_tab(const char *fname) {
    // create a new tab with the requested file loaded into it
    struct Tab t = {0};
    t.name = strdup(fname);
    // try to load file content into a temporary snapshot
    FILE *f = fopen(fname, "r");
    if (!f) {
        // new empty buffer
        t.snapshot = strdup("");
        t.saved_snapshot = NULL;
    } else {
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        char *buf = malloc(sz + 1);
        if (buf) { fread(buf, 1, sz, f); buf[sz] = '\0'; t.snapshot = strdup(buf); free(buf); }
        fclose(f);
        t.saved_snapshot = t.snapshot ? strdup(t.snapshot) : NULL;
    }
    /* Ensure new tab opens at the top (cursor and view) */
    t.cx = 0; t.cy = 0; t.row_offset = 0; t.col_offset = 0;
    /* OPEN_TAB_IMPL */
    int idx = append_tab(t);
    if (idx >= 0) switch_to_tab(idx);
}
