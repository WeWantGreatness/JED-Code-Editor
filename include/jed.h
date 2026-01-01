/* jed.h - Main header for modular editor components */

#ifndef JED_H
#define JED_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <termios.h>

/* Include module headers */
#include "terminal.h"
#include "undo.h"
#include "tabs.h"
#include "output.h"
#include "lang.h"
#include "build.h"
#include "file_browser.h"
#include "search.h"
#include "suggestions.h"
#include "ui_utils.h"
#include "picker.h"
#include "overlays.h"
#include "edit.h"
#include "buffer.h"
#include "config.h"
#include "prompt.h"
#include "file.h"
#include "command.h"
#include "display.h"
#include "keypress.h"

/* Editor modes */
typedef enum {
    MODE_VIEW,
    MODE_EDIT
} EditorMode;

/* Main editor state structure */
struct Editor {
    int cx, cy;
    int numrows;
    char **rows;
    struct termios orig_termios;
    int screenrows, screencols;
    int row_offset;
    int col_offset;
    EditorMode mode;
    char command_buf[256];
    int command_len;
    char *current_highlight;
    int help_visible;
    int help_scroll;
    int help_sel;
    int help_from_welcome;
    int browser_from_welcome;
    int welcome_visible;
    int prompt_visible;
    char prompt_message[1024];
    char prompt_options[256];
    char pending_path[512];
    int pending_lineno;
    int output_visible;
    char **output_lines;
    char **output_raw_lines;
    int output_n;
    int output_scroll;
    int output_sel;
    time_t output_last_mtime;
    int output_mode;
    char output_man_topic[256];
    char **history;
    int history_count;
    int history_idx;
    char *clipboard;
    int batching;
    char *saved_snapshot;
    char *filename;
    int last_edit_kind;
    long long last_edit_time_ms;
    char msg[4096];
    time_t msg_time;
    int awaiting_buildfile_save;
    char post_edit_cmd[512];
};

/* Global editor instance */
extern struct Editor E;

/* Configuration structure */
struct JedConfig {
    int indent_size;
    int use_tabs;
    int show_line_numbers;
    int auto_save_interval;
    int show_tab_bar;
};
extern struct JedConfig conf;

/* Core editor functions used by modules */
void die(const char *s);
void editorScroll(void);
void editorInsertRow(int at, const char *s);
void editorAppendRow(const char *s);
void editorFreeRows(void);

/* Buffer serialization (for undo/redo) */
char *serialize_buffer(void);
void load_buffer_from_string(const char *s);

/* File operations */
void save_to_file(const char *fname);
void open_file_in_new_tab(const char *fname);
void open_file_in_current_window_no_push(const char *fname);

/* UI helper functions (used by build system and other modules) */
char *prompt_input(const char *prompt);
int prompt_yesno(const char *msg);
void free_string_array(char **a, int n);

/* Screen and navigation */
void editorRefreshScreen(void);
void editorSeekLine(int lineno);

/* Command execution */
int execute_command(const char *cmd);

/* Language/file detection */
void set_language_from_filename(const char *fname);

/* Unsaved state check */
int is_unsaved(void);

#endif /* JED_H */
