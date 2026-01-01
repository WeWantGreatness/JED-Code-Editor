/*
 * tabs.c - Tab/buffer management for jed editor
 * 
 * Provides multi-file editing through a tab system. Tabs store snapshots
 * of buffer state so users can switch between files.
 */

#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jed.h"
#include "tabs.h"

/* Global tab storage */
struct Tab *Tabs = NULL;
int NumTabs = 0;
int CurTab = -1;       /* index of currently loaded tab (-1 == "home" / current buffer) */
struct Tab HomeTab = {0};
int HaveHomeTab = 0;

/* External functions from editor_min.c */
extern char *serialize_buffer(void);
extern void load_buffer_from_string(const char *s);
extern void editorFreeRows(void);
extern void editorScroll(void);
extern void editorAppendRow(const char *s);
extern void save_snapshot(void);

void free_tab(struct Tab *t) {
    if (!t) return;
    free(t->name); free(t->snapshot); free(t->saved_snapshot);
    t->name = NULL; t->snapshot = NULL; t->saved_snapshot = NULL;
}

/* Save current editor state into a tab structure (caller must manage append) */
struct Tab make_tab_from_editor(void) {
    struct Tab t = {0};
    t.name = E.filename ? strdup(E.filename) : strdup("");
    t.snapshot = serialize_buffer();
    t.saved_snapshot = E.saved_snapshot ? strdup(E.saved_snapshot) : NULL;
    t.cx = E.cx; t.cy = E.cy; t.row_offset = E.row_offset; t.col_offset = E.col_offset;
    return t;
}

int append_tab(struct Tab t) {
    struct Tab *newtabs = realloc(Tabs, sizeof(struct Tab) * (NumTabs + 1));
    if (!newtabs) { free_tab(&t); return -1; }
    Tabs = newtabs; Tabs[NumTabs] = t; NumTabs++; return NumTabs - 1;
}

/* Save current editor into the tabs list as a new tab and return its index
 * Do not push an unnamed, empty buffer (avoid creating spurious "No name" tabs). */
int push_current_to_tab_list(void) {
    struct Tab t = make_tab_from_editor();
    if ((t.name == NULL || strlen(t.name) == 0) && (t.snapshot == NULL || t.snapshot[0] == '\0')) {
        free_tab(&t);
        return -1;
    }
    return append_tab(t);
}

/* Insert a tab at position `pos` shifting existing tabs to the right.
 * Returns the inserted index or -1 on failure. */
int insert_tab_at(int pos, struct Tab t) {
    if (pos < 0) pos = 0;
    if (pos > NumTabs) pos = NumTabs;
    struct Tab *newtabs = realloc(Tabs, sizeof(struct Tab) * (NumTabs + 1));
    if (!newtabs) { free_tab(&t); return -1; }
    Tabs = newtabs;
    /* shift right */
    for (int i = NumTabs; i > pos; i--) Tabs[i] = Tabs[i-1];
    Tabs[pos] = t;
    NumTabs++;
    if (CurTab >= pos) CurTab++; /* adjust current tab index if it shifted */
    return pos;
}

/* Push the "home" snapshot (the current home buffer) to the front of the tabs list.
 * If we are currently on a stored tab, copy HomeTab; otherwise snapshot current editor. */
int push_home_to_front(void) {
    struct Tab t = {0};
    if (CurTab == -1) {
        t = make_tab_from_editor();
    } else {
        if (HaveHomeTab) {
            t.name = HomeTab.name ? strdup(HomeTab.name) : strdup("");
            t.snapshot = HomeTab.snapshot ? strdup(HomeTab.snapshot) : NULL;
            t.saved_snapshot = HomeTab.saved_snapshot ? strdup(HomeTab.saved_snapshot) : NULL;
            t.cx = HomeTab.cx; t.cy = HomeTab.cy; t.row_offset = HomeTab.row_offset; t.col_offset = HomeTab.col_offset;
        } else {
            t = make_tab_from_editor();
        }
    }
    /* Avoid inserting an empty unnamed home buffer which would create a spurious tab */
    if ((t.name == NULL || strlen(t.name) == 0) && (t.snapshot == NULL || t.snapshot[0] == '\0')) {
        free_tab(&t);
        return -1;
    }
    return insert_tab_at(0, t);
}

/* Load tab at index into the editor (saving current into its slot first) */
int switch_to_tab(int idx) {
    if (idx < 0 || idx >= NumTabs) return -1;
    /* save current into current slot if CurTab >=0 */
    if (CurTab >= 0 && CurTab < NumTabs) {
        free(Tabs[CurTab].snapshot);
        Tabs[CurTab].snapshot = serialize_buffer();
        free(Tabs[CurTab].name); Tabs[CurTab].name = E.filename ? strdup(E.filename) : strdup("");
        free(Tabs[CurTab].saved_snapshot);
        Tabs[CurTab].saved_snapshot = E.saved_snapshot ? strdup(E.saved_snapshot) : NULL;
        Tabs[CurTab].cx = E.cx; Tabs[CurTab].cy = E.cy; Tabs[CurTab].row_offset = E.row_offset; Tabs[CurTab].col_offset = E.col_offset;
    } else if (CurTab == -1) {
        /* when leaving the home buffer, capture its state so "tab 1" can restore it */
        free_tab(&HomeTab);
        HomeTab = make_tab_from_editor();
        HaveHomeTab = 1;
    }
    /* load target */
    free(E.filename); E.filename = NULL;
    editorFreeRows();
    if (Tabs[idx].snapshot) load_buffer_from_string(Tabs[idx].snapshot);
    if (Tabs[idx].name && Tabs[idx].name[0]) E.filename = strdup(Tabs[idx].name);
    free(E.saved_snapshot);
    E.saved_snapshot = Tabs[idx].saved_snapshot ? strdup(Tabs[idx].saved_snapshot) : NULL;
    E.cx = Tabs[idx].cx; E.cy = Tabs[idx].cy; E.row_offset = Tabs[idx].row_offset; E.col_offset = Tabs[idx].col_offset;
    CurTab = idx;
    editorScroll(); return 0;
}

/* Tab management helpers */
void save_current_to_home(void) {
    free_tab(&HomeTab);
    HomeTab = make_tab_from_editor();
    HaveHomeTab = 1;
}

void load_tab_snapshot(int idx) {
    free(E.filename); E.filename = NULL;
    editorFreeRows();
    if (Tabs[idx].snapshot) load_buffer_from_string(Tabs[idx].snapshot);
    if (Tabs[idx].name && Tabs[idx].name[0]) E.filename = strdup(Tabs[idx].name);
    free(E.saved_snapshot);
    E.saved_snapshot = Tabs[idx].saved_snapshot ? strdup(Tabs[idx].saved_snapshot) : NULL;
    E.cx = Tabs[idx].cx; E.cy = Tabs[idx].cy; E.row_offset = Tabs[idx].row_offset; E.col_offset = Tabs[idx].col_offset;
    CurTab = idx;
    editorScroll();
}

void editorSeekLine(int lineno) {
    if (lineno < 1) lineno = 1;
    E.cy = lineno - 1;
    E.cx = 0;
    editorScroll();
}

/* Close tab at index; if closing the currently-visible tab, load a neighboring tab */
int close_tab(int idx) {
    if (idx < 0 || idx >= NumTabs) return -1;
    int was_current = (CurTab == idx);
    /* free the tab resources */
    free_tab(&Tabs[idx]);
    /* compact array */
    for (int j = idx; j < NumTabs - 1; j++) Tabs[j] = Tabs[j+1];
    NumTabs--;
    if (NumTabs == 0) {
        free(Tabs); Tabs = NULL; CurTab = -1;
        if (was_current) {
            if (HaveHomeTab) {
                switch_to_home();
            } else {
                free(E.filename); E.filename = NULL;
                editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
            }
        }
        return 0;
    }
    if (was_current) {
        int newidx = idx; if (newidx >= NumTabs) newidx = NumTabs - 1;
        switch_to_tab(newidx);
    } else {
        if (CurTab > idx) CurTab--; /* shifted left */
    }
    return 0;
}

/* Switch to the saved "home" (current buffer) state; if none captured, load empty buffer */
int switch_to_home(void) {
    /* save current visible tab into its slot if necessary */
    if (CurTab >= 0 && CurTab < NumTabs) {
        free(Tabs[CurTab].snapshot);
        Tabs[CurTab].snapshot = serialize_buffer();
        free(Tabs[CurTab].name); Tabs[CurTab].name = E.filename ? strdup(E.filename) : strdup("");
        free(Tabs[CurTab].saved_snapshot);
        Tabs[CurTab].saved_snapshot = E.saved_snapshot ? strdup(E.saved_snapshot) : NULL;
        Tabs[CurTab].cx = E.cx; Tabs[CurTab].cy = E.cy; Tabs[CurTab].row_offset = E.row_offset; Tabs[CurTab].col_offset = E.col_offset;
    }
    /* load home snapshot */
    free(E.filename); E.filename = NULL;
    editorFreeRows();
    if (HaveHomeTab && HomeTab.snapshot) {
        load_buffer_from_string(HomeTab.snapshot);
        if (HomeTab.name && HomeTab.name[0]) E.filename = strdup(HomeTab.name);
        free(E.saved_snapshot);
        E.saved_snapshot = HomeTab.saved_snapshot ? strdup(HomeTab.saved_snapshot) : NULL;
        E.cx = HomeTab.cx; E.cy = HomeTab.cy; E.row_offset = HomeTab.row_offset; E.col_offset = HomeTab.col_offset;
    } else {
        /* no saved home state: show welcome page (keep a single empty buffer underneath) */
        editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
        E.welcome_visible = 1;
        E.help_from_welcome = 0;
        E.browser_from_welcome = 0;
    }
    CurTab = -1; editorScroll(); return 0;
}
