#ifndef TABS_H
#define TABS_H

/* Tab data structure for multi-file editing */
struct Tab {
    char *name;           /* filename or empty */
    char *snapshot;       /* serialized buffer (caller must free) */
    char *saved_snapshot; /* serialized saved snapshot for this tab (NULL if unsaved/unknown) */
    int cx, cy, row_offset, col_offset;
};

/* Tab array and state (extern - defined in tabs.c) */
extern struct Tab *Tabs;
extern int NumTabs;
extern int CurTab;       /* index of currently loaded tab (-1 == "home" / current buffer) */
extern struct Tab HomeTab;
extern int HaveHomeTab;

#define MAX_TABS 10

/* Tab management functions */
void free_tab(struct Tab *t);
struct Tab make_tab_from_editor(void);
int append_tab(struct Tab t);
int push_current_to_tab_list(void);
int insert_tab_at(int pos, struct Tab t);
int push_home_to_front(void);
int switch_to_tab(int idx);
void save_current_to_home(void);
void load_tab_snapshot(int idx);
int close_tab(int idx);
int switch_to_home(void);
void editorSeekLine(int lineno);

#endif /* TABS_H */
