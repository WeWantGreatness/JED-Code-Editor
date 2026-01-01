/* keypress.c - Keyboard input handling
 *
 * Handles all keyboard input processing, mode switching,
 * and key dispatch for the editor.
 */

#include "jed.h"
#include "terminal.h"
#include "tabs.h"
#include "output.h"
#include "file_browser.h"
#include "buffer.h"
#include "config.h"
#include "command.h"
#include "display.h"
#include "edit.h"
#include "undo.h"
#include "clipboard.h"
#include "file.h"
#include "prompt.h"
#include "build.h"
#include "search.h"
#include "suggestions.h"
#include "keypress.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <ctype.h>

void editorProcessKeypress(void) {
    // If prompt visible, handle it
    if (E.prompt_visible) {
        int c = readKey();
        if (c == 'o' || c == 'O') {
            // open in current tab
            open_file_and_seek(E.pending_path, E.pending_lineno);
            E.prompt_visible = 0;
        } else if (c == 't' || c == 'T') {
            // open in new tab
            // find available tab index
            int new_idx = -1;
            for (int i = 0; i < NumTabs; i++) {
                if (!Tabs[i].name || !*Tabs[i].name) { new_idx = i; break; }
            }
            if (new_idx == -1 && NumTabs < MAX_TABS) { new_idx = NumTabs; }
            if (new_idx != -1) {
                // Delegate to the standard helper which correctly appends and switches
                // so that tab allocation, snapshotting and UI updates are consistent.
                if (CurTab == -1) save_current_to_home();
                open_file_in_new_tab(E.pending_path);
            }
            E.prompt_visible = 0;
        } else if (c == 'c' || c == 'C' || c == 27) { // ESC or c
            E.prompt_visible = 0;
        }
        editorRefreshScreen();
        return;
    }

    // If help visible, handle it
    if (E.help_visible) {
        int c = readKey();
        const char *lines[] = {
            "\x1b[96mCommand Cheat Sheet\x1b[0m",
            "",
            "\x1b[96mFile & Tab Management\x1b[0m",
            "\x1b[93mfn <file>\x1b[0m                  Name/rename current file",
            "\x1b[93mfn add <file>\x1b[0m              Create file on disk",
            "\x1b[93mfn del <file>\x1b[0m              Delete file",
            "\x1b[93mopen <file>\x1b[0m                Open in current window",
            "\x1b[93mopent <file>\x1b[0m               Open in new tab",
            "\x1b[93mtabs\x1b[0m                       List tabs",
            "\x1b[93mtab<N>\x1b[0m                     Switch to tab N",
            "\x1b[93mtabc<N>\x1b[0m                    Close tab N",
            "\x1b[93mtabc all\x1b[0m                   Close all tabs (prompts to save)",
            "\x1b[93mmd <dir>\x1b[0m                   Make directory",
            "\x1b[93mmd -p <dir>\x1b[0m                Make directory (recursive)",
            "\x1b[93mcd <path>\x1b[0m                  Change directory",
            "",
            "\x1b[32mNote: 'N' = line number; omit N to apply the command\x1b[0m",
            "\x1b[32mto the current line (cursor position)\x1b[0m",
            "",
            "\x1b[96mEditing\x1b[0m",
            "\x1b[93ms\x1b[0m                          Save",
            "\x1b[93mq\x1b[0m                          Quit (prompts to save)",
            "\x1b[93mqs\x1b[0m                         Quit & Save",
            "\x1b[93mu\x1b[0m                          Undo",
            "\x1b[93mr\x1b[0m                          Redo",
            "\x1b[93mc<N>\x1b[0m                      Copy line(s) N or range",
            "\x1b[93mp\x1b[0m                          Paste at cursor",
            "\x1b[93mp<N>\x1b[0m                      Paste at line N",
            "\x1b[93mpf<N>\x1b[0m                     Paste at front of line N",
            "\x1b[93mdall\x1b[0m                       Delete all lines",
            "\x1b[93md<N>\x1b[0m                      Clear text on line N (remove if empty)",
            "\x1b[93md<Range>\x1b[0m                  Clear text on range (remove empty lines)",
            "\x1b[93mdl<N>w\x1b[0m                     Delete last N words",
            "\x1b[93mdf<N>w\x1b[0m                     Delete first N words",
            "",
            "\x1b[96mNavigation\x1b[0m",
            "\x1b[93mj<N>\x1b[0m                      Jump to front of line N",
            "\x1b[93mjm<N>\x1b[0m                     Jump to middle of line N",
            "\x1b[93mje<N>\x1b[0m                     Jump to end of line N",
            "",
            "\x1b[96mFile Browser\x1b[0m",
            "\x1b[93mb\x1b[0m                          File browser",
            "",
            "\x1b[96mTerminal\x1b[0m",
            "\x1b[93mot\x1b[0m                         Open Terminal",
            "Type \"\x1b[91mexit\x1b[0m\" into the terminal to close",
            "",
            "\x1b[96mBuild & Run\x1b[0m",
            "\x1b[93mB / BR\x1b[0m                     Build / Build & Run",
            "\x1b[93mR / run <args>\x1b[0m             Run program (interactive)",
            "\x1b[93mlog\x1b[0m                        Show output log (build/run)",
            "",
            "\x1b[96mHelp\x1b[0m",
            "\x1b[93mhelp\x1b[0m                       Toggle help overlay",
            "\x1b[93mman <topic>\x1b[0m                Open man page in output pane",
            "",
            ""
        };
        int n = sizeof(lines) / sizeof(lines[0]);
        if (c == 27 || c == '?' || c == '\r' || c == '\n') { // ESC, ?, Enter
            E.help_visible = 0;
            if (E.help_from_welcome) {
                E.welcome_visible = 1;
                E.help_from_welcome = 0;
            }
        } else if (c == ARROW_UP) {
            if (E.help_sel > 0) E.help_sel--;
        } else if (c == ARROW_DOWN) {
            if (E.help_sel < n - 1) E.help_sel++;
        } else if (c == PAGE_UP) {
            int pageSize = E.screenrows - 4;
            E.help_sel -= pageSize;
            if (E.help_sel < 0) E.help_sel = 0;
        } else if (c == PAGE_DOWN) {
            int pageSize = E.screenrows - 4;
            E.help_sel += pageSize;
            if (E.help_sel >= n) E.help_sel = n - 1;
        }
        // adjust scroll to keep selection visible
        int content_h = E.screenrows - 4;
        if (E.help_sel < E.help_scroll) E.help_scroll = E.help_sel;
        else if (E.help_sel >= E.help_scroll + content_h) E.help_scroll = E.help_scroll + (E.help_sel - (E.help_scroll + content_h) + 1);
        editorRefreshScreen();
        return;
    }

    // If terminal resized (SIGWINCH), refresh size and redraw immediately
    if (winch_received) { getWindowSize(); editorRefreshScreen(); winch_received = 0; return; }

    int c = readKey();
    if (c == -1) {
        // if read was interrupted by a signal, re-check window size and redraw
        if (winch_received) { getWindowSize(); editorRefreshScreen(); winch_received = 0; }
        return;
    }
    if (c == 17) { // Ctrl-Q to quit
        // clear screen before exit
        // remove swap file if present
        if (E.filename) {
            char *base = strrchr(E.filename, '/');
            const char *b = base ? base + 1 : E.filename;
            char swapbuf[1024];
            if (base) snprintf(swapbuf, sizeof(swapbuf), "%.*s/.%s.swp", (int)(base - E.filename), E.filename, b);
            else snprintf(swapbuf, sizeof(swapbuf), ".%s.swp", b);
            unlink(swapbuf);
        }
        write(STDOUT_FILENO, "\x1b[2J", 4);
        write(STDOUT_FILENO, "\x1b[H", 3);
        exit(0);
    }

    // Handle welcome page input
    if (E.welcome_visible) {
        if (c == 27) { // ESC
            E.welcome_visible = 0;
            E.command_buf[0] = '\0';
            E.command_len = 0;
            free(E.filename); E.filename = NULL; editorFreeRows(); editorAppendRow(""); save_snapshot(); free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
            E.cx = 0; E.cy = 0; E.row_offset = 0; E.col_offset = 0;
            return;
        } else if (c == '\r' || c == '\n') {
            // If suggestions are visible, accept the active suggestion first
            if (suggestions_visible()) {
                int was_filename = (suggestions_filename_start() >= 0);
                accept_active_suggestion();
                if (was_filename && E.command_len > 0) {
                    // execute command as if user pressed Enter (duplicate of below)
                    if (E.command_len == 1 && E.command_buf[0] == 'b') {
                        E.welcome_visible = 0;
                        E.browser_from_welcome = 1;
                        show_file_browser();
                    } else if (E.command_len == 1 && E.command_buf[0] == 'q') {
                        write(STDOUT_FILENO, "\x1b[2J", 4);
                        write(STDOUT_FILENO, "\x1b[H", 3);
                        disableRawMode();
                        exit(0);
                    } else if (strncmp(E.command_buf, "help", 4) == 0) {
                        E.welcome_visible = 0;
                        E.help_visible = 1;
                        E.help_scroll = 0;
                        E.help_sel = 0;
                        E.help_from_welcome = 1;
                    } else if (strncmp(E.command_buf, "open ", 5) == 0) {
                        E.welcome_visible = 0;
                        push_current_to_tab_list();
                        open_file_in_current_window_no_push(&E.command_buf[5]);
                    } else if (strncmp(E.command_buf, "opent ", 6) == 0) {
                        E.welcome_visible = 0;
                        open_file_in_new_tab(&E.command_buf[6]);
                    } else if (strncmp(E.command_buf, "run ", 4) == 0) {
                        E.welcome_visible = 0;
                        run_interactive(&E.command_buf[4]);
                    } else if (E.command_len >= 2 && strncmp(E.command_buf, "R ", 2) == 0) {
                        E.welcome_visible = 0;
                        run_interactive(&E.command_buf[2]);
                    }
                    E.command_buf[0] = '\0';
                    E.command_len = 0;
                }
                return;
            }
            // execute command
            if (E.command_len > 0) {
                if (E.command_len == 1 && E.command_buf[0] == 'b') {
                    E.welcome_visible = 0;
                    E.browser_from_welcome = 1;
                    show_file_browser();
                } else if (E.command_len == 1 && E.command_buf[0] == 'q') {
                    write(STDOUT_FILENO, "\x1b[2J", 4);
                    write(STDOUT_FILENO, "\x1b[H", 3);
                    disableRawMode();
                    exit(0);
                } else if (strncmp(E.command_buf, "help", 4) == 0) {
                    E.welcome_visible = 0;
                    E.help_visible = 1;
                    E.help_scroll = 0;
                    E.help_sel = 0;
                    E.help_from_welcome = 1;
                } else if (strncmp(E.command_buf, "open ", 5) == 0) {
                    E.welcome_visible = 0;
                    push_home_to_front();
                    switch_to_home();
                    open_file_in_current_window_no_push(&E.command_buf[5]);
                } else if (strncmp(E.command_buf, "opent ", 6) == 0) {
                    E.welcome_visible = 0;
                    open_file_in_new_tab(&E.command_buf[6]);
                } else if (strncmp(E.command_buf, "run ", 4) == 0) {
                    E.welcome_visible = 0;
                    run_interactive(&E.command_buf[4]);
                } else if (E.command_len >= 2 && strncmp(E.command_buf, "R ", 2) == 0) {
                    E.welcome_visible = 0;
                    run_interactive(&E.command_buf[2]);
                } else {
                    // execute general commands
                    execute_command(E.command_buf);
                }
            }
            E.command_buf[0] = '\0';
            E.command_len = 0;
            return;
        } else if (c == 127 || c == 8) { // backspace
            if (E.command_len > 0) {
                E.command_len--;
                E.command_buf[E.command_len] = '\0';
                // Update suggestions while user edits command on welcome page
                update_suggestions_from_command();
            }
            return;
        } else if (c >= 32 && c <= 126) { // printable
            if (E.command_len < (int)sizeof(E.command_buf) - 1) {
                E.command_buf[E.command_len++] = c;
                E.command_buf[E.command_len] = '\0';
                // Update suggestions while user types on the welcome page
                update_suggestions_from_command();
            }
            return;
        } else {
            // If suggestions are visible, allow navigation/acceptance with arrow keys, page keys, tab, enter, or esc
            if (suggestions_visible()) {
                if (suggestions_count() <= 0) { clear_active_suggestions(); return; }
                if (c == ARROW_DOWN) { suggestions_nav_down(); return; }
                if (c == ARROW_UP) { suggestions_nav_up(); return; }
                if (c == PAGE_DOWN) { suggestions_nav_page_down(); return; }
                if (c == PAGE_UP) { suggestions_nav_page_up(); return; }
                if (c == '\t') { accept_active_suggestion(); return; }
                if (c == 27) { clear_active_suggestions(); return; }
            }
            return; // ignore other keys
        }
    }

    // Handle lone Escape: toggle help or mode. We already parse escape sequences
    // in readKey(), so c==27 here is a lone ESC key.
    // Special case: if output pane is visible, ESC closes it
    if (E.output_visible && c == 27) { E.output_visible = 0; return; }
    if (c == 27) {
        if (suggestions_visible()) { clear_active_suggestions(); return; }
        if (E.help_visible) {
            E.help_visible = 0;
            if (E.help_from_welcome) {
                E.welcome_visible = 1;
                E.help_from_welcome = 0;
            }
        } else {
            // Toggle mode
            if (E.mode == MODE_VIEW) {
                E.mode = MODE_EDIT;
                // snapshot before editing
                save_snapshot();
                /* restore cursor color when entering edit mode */
                reset_cursor_color();
            } else {
                E.mode = MODE_VIEW;
                /* set a visible cursor color to indicate view mode (if supported) */
                set_cursor_color("#FFD700");
            }
            // Clear command buffer when leaving view mode
            E.command_len = 0;
            E.command_buf[0] = '\0';
        }
        return;
    }

    // If suggestions visible and in view mode, let ARROW/Enter/Tab/Esc control them
    if (suggestions_visible() && E.mode == MODE_VIEW) {
        if (suggestions_count() <= 0) { clear_active_suggestions(); }
        if (suggestions_count() > 0) {
            if (c == ARROW_DOWN) { suggestions_nav_down(); return; }
            if (c == ARROW_UP) { suggestions_nav_up(); return; }
            if (c == PAGE_DOWN) { suggestions_nav_page_down(); return; }
            if (c == PAGE_UP) { suggestions_nav_page_up(); return; }
            if (c == '\r' || c == '\n' || c == '\t') {
                int was_filename = (suggestions_filename_start() >= 0);
                accept_active_suggestion();
                if (was_filename && E.command_len > 0) {
                    // execute command in buffer
                    clear_active_suggestions();
                    E.command_buf[E.command_len] = '\0';
                    execute_command(E.command_buf);
                    E.command_len = 0;
                    E.command_buf[0] = '\0';
                }
                return;
            }
        }
        if (c == 27) { clear_active_suggestions(); return; }
    }

    // If output pane is visible, handle its keys
    if (E.output_visible) {
        int pageSize = E.screenrows - 4; if (pageSize < 1) pageSize = 1;
        if (c == 'q' || c == 27) { E.output_visible = 0; return; }
        if (c == ARROW_DOWN) { if (E.output_sel + 1 < E.output_n) { E.output_sel++; if (E.output_sel >= E.output_scroll + pageSize) E.output_scroll++; } return; }
        if (c == ARROW_UP) { if (E.output_sel > 0) { E.output_sel--; if (E.output_sel < E.output_scroll) E.output_scroll--; } return; }
        if (c == PAGE_DOWN) { E.output_scroll += pageSize; if (E.output_scroll > (E.output_n - pageSize)) E.output_scroll = (E.output_n > pageSize) ? (E.output_n - pageSize) : 0; if (E.output_sel < E.output_scroll) E.output_sel = E.output_scroll; return; }
        if (c == PAGE_UP) { E.output_scroll -= pageSize; if (E.output_scroll < 0) E.output_scroll = 0; if (E.output_sel > E.output_scroll + pageSize - 1) E.output_sel = E.output_scroll + pageSize - 1; return; }
        if (c == '\t') {
            if (E.output_mode == 1) {
                // man page: cycle to next header/section
                int start = E.output_sel + 1; if (start >= E.output_n) start = 0;
                int found = 0;
                for (int i = 0; i < E.output_n; i++) {
                    int idx = (start + i) % E.output_n;
                    if (is_man_header(E.output_raw_lines[idx])) { E.output_sel = idx; found = 1; break; }
                }
                if (!found && E.output_n > 0) E.output_sel = 0;
                if (E.output_sel < E.output_scroll) E.output_scroll = E.output_sel;
                else if (E.output_sel >= E.output_scroll + pageSize) E.output_scroll = E.output_sel - pageSize + 1;
                return;
            } else {
                // Tab: cycle to next error
                int start = E.output_sel + 1;
                if (start >= E.output_n) start = 0; // wrap around
                int found = 0;
                for (int i = 0; i < E.output_n; i++) {
                    int idx = (start + i) % E.output_n;
                    char path[512]; int lineno = 0, colno = 0;
                    if (parse_error_location(E.output_raw_lines[idx], path, sizeof(path), &lineno, &colno)) {
                        E.output_sel = idx;
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    // No errors found, select first line
                    if (E.output_n > 0) E.output_sel = 0;
                }
                if (E.output_sel < E.output_scroll) E.output_scroll = E.output_sel;
                else if (E.output_sel >= E.output_scroll + pageSize) E.output_scroll = E.output_sel - pageSize + 1;
                return;
            }
        }
        if (c == '\r' || c == '\n') {
            if (E.output_sel < 0 || E.output_sel >= E.output_n) { snprintf(E.msg, sizeof(E.msg), "No line selected"); E.msg_time = time(NULL); return; }
                char *line = E.output_raw_lines[E.output_sel]; char path[512]; int lineno = 0; int colno = 0;
                if (E.output_mode == 1) {
                    // If the selected line contains a man(SECTION) reference like printf(3), follow it
                    const char *p = strchr(line, '(');
                    if (p) {
                        // ensure there's a digit after '('
                        if (isdigit((unsigned char)p[1])) {
                            // backtrack to find token start
                            const char *q = p - 1; while (q > line && (isalnum((unsigned char)*q) || *q == '_' || *q == '+' || *q == '-')) q--; if (q > line) q++; int namelen = (int)(p - q);
                            if (namelen > 0 && namelen < 200) {
                                char topic[256]; int sl = namelen < (int)sizeof(topic)-1 ? namelen : (int)sizeof(topic)-1; memcpy(topic, q, sl); topic[sl] = '\0';
                                char runshim[512]; snprintf(runshim, sizeof(runshim), "__run_shell__:man %s | col -b", topic);
                                E.output_mode = 1; strncpy(E.output_man_topic, topic, sizeof(E.output_man_topic)-1); E.output_man_topic[sizeof(E.output_man_topic)-1] = '\0';
                                execute_command(runshim);
                                return;
                            }
                        }
                    }
                }
                if (parse_error_location(line, path, sizeof(path), &lineno, &colno)) {
                // Map temp build file back to original filename
                if (E.filename && strncmp(path, "/tmp/editor_build_temp_", 23) == 0) {
                    strncpy(path, E.filename, sizeof(path)-1);
                    path[sizeof(path)-1] = '\0';
                }
                // If the file is the currently open buffer, just seek there
                if (E.filename && E.filename[0] && strcmp(E.filename, path) == 0) {
                    editorSeekLine(lineno); E.output_visible = 0; return;
                }
                // If the file is already open in another tab, switch to that tab
                int found_tab = -1;
                if (Tabs) {
                    for (int t = 0; t < NumTabs; t++) {
                        if (!Tabs[t].name) continue;
                        if (strcmp(Tabs[t].name, path) == 0) { found_tab = t; break; }
                        char *bn = strrchr(Tabs[t].name, '/'); const char *bname = bn ? bn + 1 : Tabs[t].name;
                        if (strcmp(bname, path) == 0) { found_tab = t; break; }
                    }
                }
                if (found_tab >= 0) {
                    switch_to_tab(found_tab);
                    if (lineno > 0) editorSeekLine(lineno);
                    E.output_visible = 0; return;
                }
                // Not open: open in a new tab and seek
                open_file_in_new_tab(path);
                if (lineno > 0) editorSeekLine(lineno);
                E.output_visible = 0; return;
            } else {
                snprintf(E.msg, sizeof(E.msg), "No file:line found on this line"); E.msg_time = time(NULL); return;
            }
        }
        // any other keys ignored while output pane is open
        return;
    }

    /* Build/Run hotkeys removed: Build/Run now only execute when you type the command
       into the command buffer and press Enter (e.g., type "B" or "BR" then Enter). */

    // Navigation keys - work in both modes
    if (c == ARROW_UP) {
        /* defensive checks to prevent segfaults when buffer is empty or rows are missing */
        if (!E.rows || E.numrows <= 0) { editorScroll(); return; }
        if (E.cy > 0) {
            E.cy--;
            if (E.cy < 0) E.cy = 0;
            if (E.cy >= E.numrows) E.cy = E.numrows - 1;
            if (E.rows[E.cy]) {
                int rowlen = (int)strlen(E.rows[E.cy]);
                if (E.cx > rowlen) E.cx = rowlen;
            } else {
                E.cx = 0;
            }
        }
        clear_current_highlight();
        E.last_edit_kind = EDIT_KIND_NONE;
        editorScroll();
        return;
    }
    if (c == ARROW_DOWN) {
        if (!E.rows || E.numrows <= 0) { editorScroll(); return; }
        if (E.cy + 1 < E.numrows) {
            E.cy++;
            if (E.cy < 0) E.cy = 0;
            if (E.cy >= E.numrows) E.cy = E.numrows - 1;
            if (E.rows[E.cy]) {
                int rowlen = (int)strlen(E.rows[E.cy]);
                if (E.cx > rowlen) E.cx = rowlen;
            } else {
                E.cx = 0;
            }
        }
        clear_current_highlight();
        E.last_edit_kind = EDIT_KIND_NONE;
        editorScroll();
        return;
    }
    if (c == ARROW_LEFT) {
        if (E.cx > 0) {
            E.cx--;
        } else if (E.cy > 0) {
            E.cy--;
            E.cx = strlen(E.rows[E.cy]);
            E.last_edit_kind = EDIT_KIND_NONE;
        }
        clear_current_highlight();
        editorScroll();
        return;
    }
    // continue handling navigation keys
    if (c == ARROW_RIGHT) {
        int rowlen = (E.cy < E.numrows) ? (int)strlen(E.rows[E.cy]) : 0;
        if (E.cx < rowlen) {
            E.cx++;
        } else if (E.cy + 1 < E.numrows) {
            E.cy++;
            E.cx = 0;
            E.last_edit_kind = EDIT_KIND_NONE;
        }
        clear_current_highlight();
        editorScroll();
        return;
    }
    if (c == HOME_KEY) { E.cx = 0; E.last_edit_kind = EDIT_KIND_NONE; editorScroll(); return; }
    if (c == END_KEY) { if (E.cy < E.numrows) E.cx = strlen(E.rows[E.cy]); E.last_edit_kind = EDIT_KIND_NONE; editorScroll(); return; }
    if (c == PAGE_UP) {
        int times = E.screenrows - 2;
        while (times-- && E.cy > 0) E.cy--;
        int rowlen = strlen(E.rows[E.cy]);
        if (E.cx > rowlen) E.cx = rowlen;
        E.last_edit_kind = EDIT_KIND_NONE;
        editorScroll();
        return;
    }
    if (c == PAGE_DOWN) {
        int times = E.screenrows - 2;
        while (times-- && E.cy + 1 < E.numrows) E.cy++;
        int rowlen2 = strlen(E.rows[E.cy]);
        if (E.cx > rowlen2) E.cx = rowlen2;
        E.last_edit_kind = EDIT_KIND_NONE;
        editorScroll();
        return;
    }

    // Mode-aware handling
    if (E.mode == MODE_EDIT) {
        if (c == 127 || c == 8) { // backspace
            editorDelChar();
            editorScroll();
        } else if (c == '\r' || c == '\n') {
            // auto-indent/newline to be implemented later; currently simple insert
            editorInsertNewline();
            editorScroll();
        } else if (c == '\t') {
            // Tab: insert either real tab or configured number of spaces
            if (conf.use_tabs) {
                editorInsertChar('\t');
            } else {
                for (int k = 0; k < conf.indent_size; k++) editorInsertChar(' ');
            }
            editorScroll();
        } else if (isprint(c)) {
            // auto-dedent for closing brace when at line start
            if (c == '}') {
                char *row = E.rows[E.cy];
                int rlen = strlen(row);
                int onlyws = 1;
                for (int i = 0; i < E.cx; i++) { if (row[i] != ' ' && row[i] != '\t') { onlyws = 0; break; } }
                if (onlyws) {
                    // Find matching open brace by scanning backwards and tracking balance, ignoring braces in strings
                    int match_row = -1;
                    int balance = 0;
                    int in_string = 0;
                    for (int r = E.cy; r >= 0 && match_row == -1; r--) {
                        int endcol = (r == E.cy) ? E.cx - 1 : (int)strlen(E.rows[r]) - 1;
                        for (int col = endcol; col >= 0; col--) {
                            char ch = E.rows[r][col];
                            if (ch == '"' || ch == '\'') {
                                in_string = !in_string;
                                continue;
                            }
                            if (in_string) continue;
                            if (ch == '}') balance++;
                            else if (ch == '{') {
                                if (balance == 0) { match_row = r; break; }
                                balance--;
                            }
                        }
                    }
                    int new_indent;
                    if (match_row != -1) {
                        new_indent = compute_leading_spaces(E.rows[match_row]);
                    } else {
                        int cur_indent = compute_leading_spaces(row);
                        new_indent = cur_indent - conf.indent_size;
                        if (new_indent < 0) new_indent = 0;
                    }
                    char *ind = make_indent_string(new_indent);
                    if (ind) {
                        int first_non = 0; while (first_non < rlen && (row[first_non] == ' ' || row[first_non] == '\t')) first_non++;
                        int newlen = strlen(ind) + (rlen - first_non);
                        char *newrow = malloc(newlen + 1);
                        if (newrow) {
                            strcpy(newrow, ind);
                            strcpy(newrow + strlen(ind), row + first_non);
                            free(E.rows[E.cy]); E.rows[E.cy] = newrow;
                            E.cx = strlen(ind);
                        }
                        free(ind);
                    }
                }
                editorInsertChar('}');
                editorScroll();
            } else if (c == '(' || c == '[' || c == '"' || c == '\'') {
                // insert pair for parens, quotes, brackets
                editorInsertChar(c);
                char pair = (c == '(') ? ')' : (c == '[') ? ']' : c;
                editorInsertChar(pair);
                // move cursor back between them
                E.cx--;
            } else if (c == '{') {
                // VSCode-like behaviour: when typing '{' after a statement, auto-insert a newline,
                // an indented inner line, and a closing '}' aligned with the statement start.
                // Insert the '{', split the line, let editorInsertNewline compute inner indent,
                // then insert a closing '}' row below aligned to the statement.
                editorInsertChar('{');
                // split into new indented inner row
                editorInsertNewline();
                // compute indent of the statement line (the line with the opening '{')
                int stmt_row = E.cy - 1;
                if (stmt_row < 0) stmt_row = 0;
                int clos_indent = compute_leading_spaces(E.rows[stmt_row]);
                char *clos_ind = make_indent_string(clos_indent);
                if (clos_ind) {
                    size_t blen = strlen(clos_ind) + 2; // indent + '}' + NUL
                    char *clos_row = malloc(blen);
                    if (clos_row) {
                        strcpy(clos_row, clos_ind);
                        strcat(clos_row, "}");
                        editorInsertRow(E.cy + 1, clos_row);
                        free(clos_row);
                    }
                    free(clos_ind);
                }
                // position cursor on the indented inner line
                editorScroll();
            } else {
                editorInsertChar(c);
            }
        }
    } else { // MODE_VIEW
        // If help overlay visible
        if (E.help_visible) {
            if (c == 27) {
                E.help_visible = 0;
                if (E.help_from_welcome) { E.welcome_visible = 1; E.help_from_welcome = 0; }
                return;
            }
            int page = E.screenrows - 6; if (page < 1) page = 1;
            if (c == ARROW_UP) {
                if (E.help_sel > 0) E.help_sel--;
                if (E.help_sel < E.help_scroll) E.help_scroll = E.help_sel;
                return;
            }
            if (c == ARROW_DOWN) {
                E.help_sel++;
                if (E.help_sel >= E.help_scroll + page) E.help_scroll = E.help_sel - page + 1;
                return;
            }
            if (c == PAGE_UP || c == 'u') {
                E.help_sel -= page; if (E.help_sel < 0) E.help_sel = 0;
                if (E.help_sel < E.help_scroll) E.help_scroll = E.help_sel;
                return;
            }
            if (c == PAGE_DOWN || c == 'd') {
                E.help_sel += page; if (E.help_sel < 0) E.help_sel = 0; // clamp in draw
                if (E.help_sel >= E.help_scroll + page) E.help_scroll = E.help_sel - page + 1;
                return;
            }
            if (c == '\r' || c == '\n') {
                E.help_visible = 0; return;
            }
            return;
        }


        if (c == '\r' || c == '\n') {
            // execute command in buffer
            if (E.command_len > 0) {
                // null-terminate and process
                // clear suggestions first (so overlay doesn't persist)
                clear_active_suggestions();
                E.command_buf[E.command_len] = '\0';
                execute_command(E.command_buf);
            }
            E.command_len = 0;
            E.command_buf[0] = '\0';
            return;
        }
        if (c == 127 || c == 8) { // backspace in command buffer
            if (E.command_len > 0) {
                E.command_len--;
                E.command_buf[E.command_len] = '\0';
                // update suggestions when typing filename
                update_suggestions_from_command();
            }
            return;
        }
        if (c == 27) { // ESC toggles to edit mode
            E.mode = MODE_EDIT;
            return;
        }
        if (c == '\t') {
            // Autocomplete for filename in commands like "open" and "opent".
            // If buffer starts with open/opent, find filename part and show suggestions.
            const char *cmds[] = {"open", "opent"};
            for (int ci = 0; ci < (int)(sizeof(cmds)/sizeof(cmds[0])); ci++) {
                const char *kw = cmds[ci]; size_t kwlen = strlen(kw);
                if (E.command_len >= (int)kwlen && strncmp(E.command_buf, kw, kwlen) == 0) {
                    // ensure next char is space or end
                    if (E.command_len == (int)kwlen || E.command_buf[kwlen] == ' ') {
                        // find start of filename (skip keyword and spaces)
                        int pos = (int)kwlen; while (pos < E.command_len && E.command_buf[pos] == ' ') pos++;
                        // build pattern from pos to end
                        char pat[512] = {0}; int plen = 0;
                        if (pos < E.command_len) { plen = E.command_len - pos; if (plen > (int)sizeof(pat)-1) plen = (int)sizeof(pat)-1; memcpy(pat, &E.command_buf[pos], plen); pat[plen] = '\0'; }
                        int n = 0; int max_sugg = 8; char **matches = get_fuzzy_matches(".", pat, max_sugg, &n, 0, 0, 0);
                        if (n > 0) {
                            int picked = pick_from_matches((const char *const *)matches, n);
                            if (picked >= 0 && picked < n) {
                                // replace buffer content from pos to end with chosen match
                                int newlen = pos + (int)strlen(matches[picked]);
                                if (newlen + 1 < (int)sizeof(E.command_buf)) {
                                    // shift/replace
                                    memcpy(&E.command_buf[pos], matches[picked], strlen(matches[picked]));
                                    E.command_len = pos + (int)strlen(matches[picked]);
                                    E.command_buf[E.command_len] = '\0';
                                }
                            }
                            free_matches(matches, n);
                        }
                        break;
                    }
                }
            }
            return;
        }
        if (isprint(c)) {
            if (E.command_len + 1 < (int)sizeof(E.command_buf)) {
                E.command_buf[E.command_len++] = (char)c;
                E.command_buf[E.command_len] = '\0';
                // update suggestions when typing filename
                update_suggestions_from_command();
            }
            return;
        }
    }
}

