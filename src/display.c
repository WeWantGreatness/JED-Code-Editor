/* display.c - Screen rendering and display functions
 *
 * Handles the main editor screen rendering, including status bar,
 * tab bar, line numbers, and content display.
 */

#include "jed.h"
#include "terminal.h"
#include "tabs.h"
#include "output.h"
#include "file_browser.h"
#include "buffer.h"
#include "config.h"
#include "suggestions.h"
#include "display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>
#include <ctype.h>

void editorScroll(void) {
    // compute visible content rows consistently with editorRefreshScreen
    // reserve 1 row for status; reserve an additional row if tab bar is shown
    int content_rows = E.screenrows - 1;
    if (conf.show_tab_bar) content_rows -= 1;
    if (content_rows < 1) content_rows = 1;
    if (E.cy < E.row_offset) {
        E.row_offset = E.cy;
    } else if (E.cy >= E.row_offset + content_rows) {
        E.row_offset = E.cy - content_rows + 1;
    }

    // Horizontal scrolling: ensure E.cx is within [col_offset, col_offset + avail - 1]
    int total_lines = (E.numrows > content_rows) ? E.numrows : content_rows;
    int ln_width = snprintf(NULL, 0, "%d", total_lines);
    if (ln_width < 1) ln_width = 1;
    int prefix_len = ln_width + 3;
    int avail = E.screencols - prefix_len;
    if (avail < 1) avail = 1;

    if (E.cx < E.col_offset) {
        E.col_offset = E.cx;
    } else if (E.cx >= E.col_offset + avail) {
        E.col_offset = E.cx - avail + 1;
    }
}

/* open_file_in_current_window_no_push, open_file_in_new_tab moved to file.c */

// Fetch a man page for `topic` as plain text (runs `man topic | col -b`).
// Returns an allocated string (caller must free) or NULL on error.
static char *get_man_page_text(const char *topic) {
    if (!topic || !*topic) return NULL;
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "man %s | col -b", topic);
    FILE *fp = popen(cmd, "r");
    if (!fp) return NULL;
    size_t cap = 4096; size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) { pclose(fp); return NULL; }
    buf[0] = '\0';
    char tmp[1024];
    while (fgets(tmp, sizeof(tmp), fp)) {
        size_t tlen = strlen(tmp);
        if (len + tlen + 1 >= cap) {
            size_t ncap = cap * 2;
            while (len + tlen + 1 >= ncap) ncap *= 2;
            char *n = realloc(buf, ncap);
            if (!n) { free(buf); pclose(fp); return NULL; }
            buf = n; cap = ncap;
        }
        memcpy(buf + len, tmp, tlen);
        len += tlen; buf[len] = '\0';
    }
    pclose(fp);
    return buf;
}

// Open a man page into a new tab (topic is the man name). If fetching fails,
// show an error message instead.
static void __attribute__((unused)) open_man_in_new_tab(const char *topic) {
    if (!topic || !*topic) { snprintf(E.msg, sizeof(E.msg), "man: topic required"); E.msg_time = time(NULL); return; }
    char *text = get_man_page_text(topic);
    if (!text) { snprintf(E.msg, sizeof(E.msg), "man: cannot fetch %s", topic); E.msg_time = time(NULL); return; }
    struct Tab t = {0};
    // name shown in tab bar
    char nbuf[256]; snprintf(nbuf, sizeof(nbuf), "man:%s", topic);
    t.name = strdup(nbuf);
    t.snapshot = strdup(text);
    t.saved_snapshot = NULL;
    t.cx = 0; t.cy = 0; t.row_offset = 0; t.col_offset = 0;
    free(text);
    int idx = append_tab(t);
    if (idx >= 0) switch_to_tab(idx);
    else { free_tab(&t); snprintf(E.msg, sizeof(E.msg), "man: cannot allocate tab"); E.msg_time = time(NULL); }
}

/* prompt_input, prompt_yesno, free_string_array moved to prompt.c */


void editorRefreshScreen(void) {
    // clear and redraw
    write(STDOUT_FILENO, "\x1b[?25l", 6); // hide cursor
    write(STDOUT_FILENO, "\x1b[H", 3); // move to top-left

    // If welcome page is visible, render it as a true full page (no status/tab/bar or buffer)
    if (E.welcome_visible) {
        write(STDOUT_FILENO, "\x1b[2J", 4); // clear screen
        write(STDOUT_FILENO, "\x1b[H", 3);  // move to top-left
        draw_welcome_overlay();
        // If suggestions are visible while on the welcome page, render them on top
        if (suggestions_visible()) { render_suggestions_overlay(); return; }
        return;
    }

    // Status bar (fixed top row)
    int content_rows = E.screenrows - 1; // reserve status
    if (content_rows < 1) content_rows = 1;

    // Optionally render a tab bar below the status row
    if (conf.show_tab_bar) {
        // build and render a simple tab bar: fixed order [1]home [2]stored0 [3]stored1...
        // format: [1]name[*] [2]name[*] ... where the active entry is reverse-video
        int remaining = E.screencols;
        // determine home name and unsaved
        const char *home_name;
        int home_unsaved = 0;
        if (CurTab == -1) {
            home_name = (E.filename && *E.filename) ? E.filename : "(No Name)";
            char *curss = serialize_buffer();
            if (curss) {
                if (!(E.saved_snapshot && strcmp(E.saved_snapshot, curss) == 0)) home_unsaved = 1;
                free(curss);
            }
        } else {
            home_name = (HaveHomeTab && HomeTab.name && *HomeTab.name) ? HomeTab.name : "(No Name)";
            if (HomeTab.saved_snapshot && HomeTab.snapshot) {
                home_unsaved = (strcmp(HomeTab.saved_snapshot, HomeTab.snapshot) != 0);
            } else if (HomeTab.saved_snapshot == NULL && HomeTab.snapshot) {
                home_unsaved = 1;
            }
        }
        int tab_index = 1;
        // render home (display-friendly)
        {
            char *home_display = normalize_display_path(home_name);
            int namelen = (int)strlen(home_display ? home_display : home_name);
            int bracket_len = 4 + (home_unsaved ? 1 : 0); // [1] or [*1]
            int blen = bracket_len + namelen + 1; // + space
            if (blen > remaining) {
                char pfx[32]; int pn = home_unsaved ? snprintf(pfx, sizeof(pfx), "[*1]") : snprintf(pfx, sizeof(pfx), "[1]");
                if (CurTab == -1) write(STDOUT_FILENO, "\x1b[7m", 4);
                if (pn > remaining) write(STDOUT_FILENO, pfx, remaining);
                else {
                    write(STDOUT_FILENO, pfx, pn);
                    int can = remaining - pn;
                    if (can > 0) write(STDOUT_FILENO, home_display ? home_display : "", can);
                }
                if (CurTab == -1) write(STDOUT_FILENO, "\x1b[m", 3);
                remaining = 0;
            } else {
                if (CurTab == -1) write(STDOUT_FILENO, "\x1b[7m", 4);
                write(STDOUT_FILENO, "[", 1);
                if (home_unsaved) write(STDOUT_FILENO, "\x1b[91m*\x1b[0m", 8);
                write(STDOUT_FILENO, "\x1b[93m", 5);
                write(STDOUT_FILENO, "1", 1);
                write(STDOUT_FILENO, "\x1b[0m", 4);
                write(STDOUT_FILENO, "]", 1);
                write(STDOUT_FILENO, home_display ? home_display : "", namelen);
                write(STDOUT_FILENO, " ", 1);
                if (CurTab == -1) write(STDOUT_FILENO, "\x1b[m", 3);
                remaining -= blen;
            }
            tab_index++; if (home_display) free(home_display);
        }
        // render stored tabs
        for (int t = 0; t < NumTabs && remaining > 0; t++) {
            const char *tname = (Tabs[t].name && *Tabs[t].name) ? Tabs[t].name : "(No Name)";
            char *t_display = normalize_display_path(tname);
            int namelen = (int)strlen(t_display ? t_display : tname);
            int unsaved = 0;
            if (t == CurTab) {
                char *curss = serialize_buffer();
                if (curss) {
                    if (!(E.saved_snapshot && strcmp(E.saved_snapshot, curss) == 0)) unsaved = 1;
                    free(curss);
                } else {
                    unsaved = 1;
                }
            } else {
                if (Tabs[t].saved_snapshot && Tabs[t].snapshot) {
                    unsaved = (strcmp(Tabs[t].saved_snapshot, Tabs[t].snapshot) != 0);
                } else if (Tabs[t].saved_snapshot == NULL && Tabs[t].snapshot) {
                    unsaved = 1;
                }
            }
            int num_digits = snprintf(NULL, 0, "%d", tab_index);
            int bracket_len = 2 + num_digits + 2 + (unsaved ? 1 : 0); // [ N ] or [ * N ]
            int blen = bracket_len + namelen + 1;
            if (blen > remaining) {
                char pfx[32]; int pn = unsaved ? snprintf(pfx, sizeof(pfx), "[*%d]", tab_index) : snprintf(pfx, sizeof(pfx), "[%d]", tab_index);
                if (t == CurTab) write(STDOUT_FILENO, "\x1b[7m", 4);
                if (pn > remaining) write(STDOUT_FILENO, pfx, remaining);
                else {
                    write(STDOUT_FILENO, pfx, pn);
                    int can = remaining - pn;
                    if (can > 0) write(STDOUT_FILENO, t_display ? t_display : "", can);
                }
                if (t == CurTab) write(STDOUT_FILENO, "\x1b[m", 3);
                remaining = 0;
                break;
            }
            if (t == CurTab) write(STDOUT_FILENO, "\x1b[7m", 4);
            write(STDOUT_FILENO, "[", 1);
            if (unsaved) write(STDOUT_FILENO, "\x1b[91m*\x1b[0m", 8);
            char numbuf[16]; int nn = snprintf(numbuf, sizeof(numbuf), "%d", tab_index);
            write(STDOUT_FILENO, "\x1b[93m", 5);
            write(STDOUT_FILENO, numbuf, nn);
            write(STDOUT_FILENO, "\x1b[0m", 4);
            write(STDOUT_FILENO, "]", 1);
            write(STDOUT_FILENO, t_display ? t_display : "", namelen);
            write(STDOUT_FILENO, " ", 1);
            if (t == CurTab) write(STDOUT_FILENO, "\x1b[m", 3);
            remaining -= blen;
            tab_index++;
            if (t_display) free(t_display);
        }
        // fill rest of line with spaces and newline
        for (int i = 0; i < remaining; i++) write(STDOUT_FILENO, " ", 1);
        write(STDOUT_FILENO, "\r\n", 2);
        // reduce content rows available by 1
        content_rows = E.screenrows - 2; if (content_rows < 1) content_rows = 1;
    }
    char status[256];
    /* show filename (or No Name) and saved/unsaved marker */
    const char *name = E.filename ? E.filename : "No Name";
    /* display-friendly name (strip leading './' if present) */
    char *display_name = NULL; if (name && name[0]) display_name = normalize_display_path(name);
    char save_mark[16] = "";
    if (!E.saved_snapshot) {
        snprintf(save_mark, sizeof(save_mark), " (unsaved)");
    } else {
        char *curss = serialize_buffer();
        if (curss) {
            if (strcmp(curss, E.saved_snapshot) == 0) snprintf(save_mark, sizeof(save_mark), " (saved)");
            else snprintf(save_mark, sizeof(save_mark), " (unsaved)");
            free(curss);
        } else {
            snprintf(save_mark, sizeof(save_mark), " (unsaved)");
        }
    }
    int nleft = snprintf(status, sizeof(status), "%s%s - %d lines", display_name ? display_name : name, save_mark, E.numrows);
    if (display_name) { free(display_name); display_name = NULL; }
    char rstatus[64];
    int visible = E.numrows - E.row_offset;
    if (visible > content_rows) visible = content_rows;
    if (visible < 0) visible = 0;
    int nr = snprintf(rstatus, sizeof(rstatus), "Ln %d, Col %d", E.cy + 1, E.cx + 1);
    /* if there's a recent transient message, show it on the right side for visibility */
    time_t now = time(NULL);
    if (E.msg_time && now - E.msg_time < 5) {
        nr = snprintf(rstatus, sizeof(rstatus), "%s", E.msg);
    }
    // compose status with padding to full width
    int total = E.screencols;
    if (nleft + nr >= total) {
        // truncate left if needed
        status[total - nr - 1] = '\0';
        nleft = (int)strlen(status);
    }
    // build mode text and optionally command buffer (displayed next to mode in view)
    const char *mode_base = (E.mode == MODE_VIEW) ? "VIEW MODE" : "EDIT MODE";
    char mode_text[2048];
    int mode_len = 0;
    if (E.mode == MODE_VIEW && E.command_len > 0) {
        // display command next to mode, prefixed with ':'
        snprintf(mode_text, sizeof(mode_text), "%s :%s", mode_base, E.command_buf);
    } else {
        snprintf(mode_text, sizeof(mode_text), "%s", mode_base);
    }
    mode_len = (int)strlen(mode_text);

    // available space between left and right
    int available = total - nleft - nr;
    if (available < 0) available = 0;

    int left_pad = 0, right_pad = 0;
    if (available > mode_len) {
        int extra = available - mode_len;
        left_pad = extra / 2;
        right_pad = extra - left_pad;
    } else {
        // not enough space to show full mode text; truncate
        mode_len = available;
    }

    write(STDOUT_FILENO, "\x1b[7m", 4);
    // left part
    write(STDOUT_FILENO, status, nleft);
    // left padding
    for (int i = 0; i < left_pad; i++) write(STDOUT_FILENO, " ", 1);
    // mode text (possibly truncated). If view mode with command, color the command portion.
    if (E.mode == MODE_VIEW && E.command_len > 0) {
        // find ':' position
        char *colpos = strchr(mode_text, ':');
        if (colpos != NULL) {
            int head_len = (int)(colpos - mode_text);
            if (head_len > mode_len) head_len = mode_len;
            // write mode base
            if (head_len > 0) write(STDOUT_FILENO, mode_text, head_len);
            // write command in reverse video + yellow (inside reverse video it's still visible)
            int cmd_len = mode_len - head_len;
            if (cmd_len > 0) {
                // color with bright ANSI yellow while still reverse-video
                write(STDOUT_FILENO, "\x1b[93m", 5);
                write(STDOUT_FILENO, colpos, cmd_len);
                write(STDOUT_FILENO, "\x1b[0m", 4);
            }
        } else {
            write(STDOUT_FILENO, mode_text, mode_len);
        }
    } else {
        if (mode_len > 0) write(STDOUT_FILENO, mode_text, mode_len);
    }

    // ensure reverse-video for right padding and right part
    write(STDOUT_FILENO, "\x1b[7m", 4);
    // right padding
    for (int i = 0; i < right_pad; i++) write(STDOUT_FILENO, " ", 1);
    // right part
    write(STDOUT_FILENO, rstatus, nr);
    write(STDOUT_FILENO, "\x1b[m", 3);
    write(STDOUT_FILENO, "\r\n", 2);


    // compute width for line numbers (based on visible content rows)
    int total_lines = (E.numrows > content_rows) ? E.numrows : content_rows;
    int ln_width = snprintf(NULL, 0, "%d", total_lines);
    if (ln_width < 1) ln_width = 1;
    int prefix_len = ln_width + 2; // "%*d) " -> number + ')' + space

    // make sure row_offset is valid
    if (E.row_offset < 0) E.row_offset = 0;
    if (E.row_offset > E.numrows) E.row_offset = E.numrows;

    for (int y = 0; y < content_rows; y++) {
        int filerow = y + E.row_offset;
        char linebuf[64];
        if (filerow < E.numrows) {
            // print compact colored line-number prefix (compact "NN) ")
            int is_current = (filerow == E.cy);
            int n = 0;
            if (is_current) {
                /* bold cyan for current line number */
                n = snprintf(linebuf, sizeof(linebuf), "\x1b[1m\x1b[96m%*d)\x1b[0m ", ln_width, filerow + 1);
            } else {
                /* dim gray for other line numbers */
                n = snprintf(linebuf, sizeof(linebuf), "\x1b[90m%*d)\x1b[0m ", ln_width, filerow + 1);
            }
            if (n > 0) write(STDOUT_FILENO, linebuf, (size_t)n);

            int avail = E.screencols - prefix_len;
            if (avail < 0) avail = 0;
            // respect horizontal offset
            int rlen = (int)strlen(E.rows[filerow]);
            int start = (E.col_offset < rlen) ? E.col_offset : rlen;
            int len = rlen - start;
            if (len > avail) len = avail;
            if (len > 0) {
                /* Render visible substring with syntax highlighting if available. */
                /* Make a temporary NUL-terminated buffer for the visible slice. */
                char tmpbuf[1024];
                char *render_ptr = NULL;
                if (len < (int)sizeof(tmpbuf)) {
                    memcpy(tmpbuf, E.rows[filerow] + start, len);
                    tmpbuf[len] = '\0';
                    render_ptr = tmpbuf;
                } else {
                    /* allocate for large lines */
                    render_ptr = malloc((size_t)len + 1);
                    if (!render_ptr) render_ptr = E.rows[filerow] + start; /* fallback */
                    else { memcpy(render_ptr, E.rows[filerow] + start, len); render_ptr[len] = '\0'; }
                }
                if (render_ptr) {
                    /* Always emit syntax-colored output for the visible slice so
                     * foreground colors are preserved. Overlays will then write a
                     * background-wrapped, colorized substring on top of this output. */
                    colorize_line(render_ptr);
                    fflush(stdout);
                }
                if (len >= (int)sizeof(tmpbuf) && render_ptr && render_ptr != E.rows[filerow] + start) free(render_ptr);
                /* Apply highlight if on current line */
                if (filerow == E.cy && E.current_highlight && *E.current_highlight) {
                    const char *line = E.rows[filerow];
                    const char *pat = E.current_highlight;
                    size_t pat_len = strlen(pat);
                    size_t line_len = strlen(line);
                    int screen_row = (conf.show_tab_bar ? 3 : 2) + y;

                    /* Decide pattern kind:
                     *  - single char: 'f'
                     *  - single char with occurrence: 'r2'
                     *  - two-char range (with optional trailing digits): 'pr' or 'pr2'
                     *  - literal substring: 'foo'
                     */
                    int is_range_pattern = 0;
                    int is_single_with_occ = 0;
                    int is_literal = 0;
                    if (pat_len == 1) {
                        /* single char */
                    } else if (pat_len >= 2 && isdigit((unsigned char)pat[1])) {
                        /* Could be 'r2' (single-with-occ) or 'aNb'/'aNbM' (range where first char has digits)
                         * parse digits after first char and decide.
                         */
                        size_t pidx = 1;
                        while (pidx < pat_len && isdigit((unsigned char)pat[pidx])) pidx++;
                        if (pidx >= pat_len) {
                            /* purely single-with-occurrence like 'r2' */
                            is_single_with_occ = 1;
                        } else {
                            /* there's another char after digits; treat as range or literal depending on trailing chars */
                            /* check if remaining form is single char optionally followed by digits */
                            if (pidx + 1 == pat_len) {
                                /* pattern aNb -> range with b */
                                is_range_pattern = 1;
                            } else {
                                /* check if the rest are digits (aNbM) */
                                int all_digits = 1;
                                for (size_t ii = pidx + 1; ii < pat_len; ii++) { if (!isdigit((unsigned char)pat[ii])) { all_digits = 0; break; } }
                                if (all_digits) is_range_pattern = 1; else is_literal = 1;
                            }
                        }
                    } else if (pat_len >= 2 && !isdigit((unsigned char)pat[1])) {
                        if (pat_len == 2) is_range_pattern = 1;
                        else {
                            /* check if chars 2..end are all digits => range-with-occurrence */
                            int all_digits = 1;
                            for (size_t ii = 2; ii < pat_len; ii++) { if (!isdigit((unsigned char)pat[ii])) { all_digits = 0; break; } }
                            if (all_digits) is_range_pattern = 1; else is_literal = 1;
                        }
                    }

                    if (is_range_pattern) {
                        /* parse pattern as: a (opt digits) b (opt digits) */
                        int idx = 0;
                        char a = pat[idx++]; long a_occ = 0;
                        while (idx < (int)pat_len && isdigit((unsigned char)pat[idx])) { a_occ = a_occ * 10 + (pat[idx] - '0'); if (a_occ > INT_MAX) a_occ = INT_MAX; idx++; }
                        if (idx >= (int)pat_len) {
                            /* malformed for range, fall back to literal */
                            /* handled by literal branch below */
                        } else {
                            char b = pat[idx++]; long b_occ = 0;
                            while (idx < (int)pat_len && isdigit((unsigned char)pat[idx])) { b_occ = b_occ * 10 + (pat[idx] - '0'); if (b_occ > INT_MAX) b_occ = INT_MAX; idx++; }
                            if (idx != (int)pat_len) {
                                /* trailing junk -> literal, handled below */
                            } else {
                                /* If user omitted the start-occurrence number but provided
                                 * an end-occurrence (e.g. "ee3"), treat the omitted start
                                 * as the first occurrence (a_occ == 1). */
                                if (a_occ == 0 && b_occ > 0) a_occ = 1;

                                /* Now handle range highlighting with combinations of a_occ and b_occ */
                                if (a_occ > 0 && b_occ > 0) {
                                    /* global occurrences: find nth a and mth b, ensure b after a */
                                    const char *p = line; long cnt = 0; const char *startp = NULL; const char *endp = NULL;
                                    while ((p = strchr_icase(p, a)) != NULL) { cnt++; if (cnt == a_occ) { startp = p; break; } p = p + 1; }
                                    if (startp) {
                                        p = line; cnt = 0;
                                        while ((p = strchr_icase(p, b)) != NULL) { cnt++; if (cnt == b_occ) { endp = p; break; } p = p + 1; }
                                        if (endp && endp >= startp) {
                                            size_t match_start = startp - line;
                                            size_t match_len = (endp - startp) + 1;
                                            size_t visible_match_start = (match_start < (size_t)start) ? (size_t)start : match_start;
                                            size_t visible_match_end = (match_start + match_len > (size_t)(start + len)) ? (size_t)(start + len) : (match_start + match_len);
                                            if (visible_match_start < visible_match_end) {
                                                size_t vis_offset_in_match = visible_match_start - match_start;
                                                size_t vis_len = visible_match_end - visible_match_start;
                                                int col = prefix_len + 1 + (int)(visible_match_start - (size_t)start);
                                                char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                                write(STDOUT_FILENO, buf, n);
                                                char *seg = colorize_segment(line, match_start + vis_offset_in_match, vis_len);
                                                if (seg) { write(STDOUT_FILENO, "\x1b[43m", 5); write(STDOUT_FILENO, seg, strlen(seg)); write(STDOUT_FILENO, "\x1b[49m", 5); free(seg); }
                                            }
                                        }
                                    }
                                } else if (a_occ > 0) {
                                    /* find nth a, then first b after it */
                                    const char *p = line; long cnt = 0; const char *startp = NULL;
                                    while ((p = strchr_icase(p, a)) != NULL) { cnt++; if (cnt == a_occ) { startp = p; break; } p = p + 1; }
                                    if (startp) {
                                        const char *q = strchr_icase(startp + 1, b);
                                        if (q) {
                                            size_t match_start = startp - line;
                                            size_t match_len = (q - startp) + 1;
                                            size_t visible_match_start = (match_start < (size_t)start) ? (size_t)start : match_start;
                                            size_t visible_match_end = (match_start + match_len > (size_t)(start + len)) ? (size_t)(start + len) : (match_start + match_len);
                                            if (visible_match_start < visible_match_end) {
                                                size_t vis_offset_in_match = visible_match_start - match_start;
                                                size_t vis_len = visible_match_end - visible_match_start;
                                                int col = prefix_len + 1 + (int)(visible_match_start - (size_t)start);
                                                char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                                write(STDOUT_FILENO, buf, n);
                                                char *seg = colorize_segment(line, match_start + vis_offset_in_match, vis_len);
                                                if (seg) { write(STDOUT_FILENO, "\x1b[43m", 5); write(STDOUT_FILENO, seg, strlen(seg)); write(STDOUT_FILENO, "\x1b[49m", 5); free(seg); }
                                            }
                                        }
                                    }
                                } else {
                                    /* iterate over each a and find b (or b_occ-th b) after it */
                                    const char *p = line;
                                    while ((p = strchr_icase(p, a)) != NULL) {
                                        const char *q = p + 1; int cnt = 0; const char *q0 = q;
                                        if (b_occ == 0) {
                                            const char *qb = strchr_icase(q, b);
                                            if (qb) {
                                                size_t match_start = p - line;
                                                size_t match_len = (qb - p) + 1;
                                                size_t visible_match_start = (match_start < (size_t)start) ? (size_t)start : match_start;
                                                size_t visible_match_end = (match_start + match_len > (size_t)(start + len)) ? (size_t)(start + len) : (match_start + match_len);
                                                if (visible_match_start < visible_match_end) {
                                                    size_t vis_offset_in_match = visible_match_start - match_start;
                                                    size_t vis_len = visible_match_end - visible_match_start;
                                                    int col = prefix_len + 1 + (int)(visible_match_start - (size_t)start);
                                                    char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                                    write(STDOUT_FILENO, buf, n);
                                                    char *seg = colorize_segment(line, match_start + vis_offset_in_match, vis_len);
                                                    if (seg) { write(STDOUT_FILENO, "\x1b[43m", 5); write(STDOUT_FILENO, seg, strlen(seg)); write(STDOUT_FILENO, "\x1b[49m", 5); free(seg); }
                                                }
                                                p = qb + 1; continue;
                                            }
                                        } else {
                                            while ((q0 = strchr_icase(q0, b)) != NULL) { cnt++; q0++; if (cnt == b_occ) break; }
                                            if (cnt == b_occ && q0) {
                                                const char *qb = q0 - 1;
                                                size_t match_start = p - line;
                                                size_t match_len = (qb - p) + 1;
                                                size_t visible_match_start = (match_start < (size_t)start) ? (size_t)start : match_start;
                                                size_t visible_match_end = (match_start + match_len > (size_t)(start + len)) ? (size_t)(start + len) : (match_start + match_len);
                                                if (visible_match_start < visible_match_end) {
                                                    size_t vis_offset_in_match = visible_match_start - match_start;
                                                    size_t vis_len = visible_match_end - visible_match_start;
                                                    int col = prefix_len + 1 + (int)(visible_match_start - (size_t)start);
                                                    char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                                    write(STDOUT_FILENO, buf, n);
                                                    char *seg = colorize_segment(line, match_start + vis_offset_in_match, vis_len);
                                                    if (seg) { write(STDOUT_FILENO, "\x1b[43m", 5); write(STDOUT_FILENO, seg, strlen(seg)); write(STDOUT_FILENO, "\x1b[49m", 5); free(seg); }
                                                }
                                                p = qb + 1; continue;
                                            }
                                        }
                                        p = p + 1;
                                    }
                                }
                            }
                        }
                    } else if (is_literal && pat_len >= 3) {
                        /* literal substring behavior (unchanged for longer patterns) */
                        const char *pos = line;
                        while ((pos = strstr_icase(pos, pat)) != NULL) {
                            size_t match_start = pos - line;
                            size_t match_len = pat_len;
                            size_t visible_match_start = (match_start < (size_t)start) ? (size_t)start : match_start;
                            size_t visible_match_end = (match_start + match_len > (size_t)(start + len)) ? (size_t)(start + len) : (match_start + match_len);
                            if (visible_match_start < visible_match_end) {
                                size_t vis_offset_in_match = visible_match_start - match_start;
                                size_t vis_len = visible_match_end - visible_match_start;
                                int col = prefix_len + 1 + (int)(visible_match_start - (size_t)start);
                                char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                write(STDOUT_FILENO, buf, n);
                                char *seg = colorize_segment(line, match_start + vis_offset_in_match, vis_len);
                                if (seg) {
                                    write(STDOUT_FILENO, "\x1b[43m", 5);
                                    write(STDOUT_FILENO, seg, strlen(seg));
                                    write(STDOUT_FILENO, "\x1b[49m", 5);
                                    free(seg);
                                }
                            }
                            pos += pat_len;
                            if (pos >= line + line_len) break;
                        }
                    } else if (is_single_with_occ) {
                        /* single char with occurrence, e.g. 'r2' -> highlight only the nth occurrence of the char */
                        char a = pat[0]; long occ = 0;
                        for (size_t ii = 1; ii < pat_len; ii++) { occ = occ * 10 + (pat[ii] - '0'); if (occ > INT_MAX) occ = INT_MAX; }
                        if (occ > 0) {
                            const char *p = line; long cnt = 0;
                            while ((p = strchr_icase(p, a)) != NULL) {
                                cnt++; if (cnt == occ) {
                                    size_t match_start = p - line;
                                    if (match_start >= (size_t)start && match_start < (size_t)(start + len)) {
                                        int col = prefix_len + 1 + (int)(match_start - (size_t)start);
                                        char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                        write(STDOUT_FILENO, buf, n);
                                        char *seg = colorize_segment(line, match_start, 1);
                                        if (seg) {
                                            write(STDOUT_FILENO, "\x1b[43m", 5);
                                            write(STDOUT_FILENO, seg, strlen(seg));
                                            write(STDOUT_FILENO, "\x1b[49m", 5);
                                            free(seg);
                                        }
                                    }
                                    break;
                                }
                                p = p + 1;
                            }
                        }
                    } else if (pat_len == 1) {
                        /* single-char highlight: highlight occurrences of that char */
                        char a = pat[0]; const char *p = line;
                        while ((p = strchr_icase(p, a)) != NULL) {
                            size_t match_start = p - line;
                            if (match_start >= (size_t)start && match_start < (size_t)(start + len)) {
                                int col = prefix_len + 1 + (int)(match_start - (size_t)start);
                                char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, col);
                                write(STDOUT_FILENO, buf, n);
                                char *seg = colorize_segment(line, match_start, 1);
                                if (seg) {
                                    write(STDOUT_FILENO, "\x1b[43m", 5);
                                    write(STDOUT_FILENO, seg, strlen(seg));
                                    write(STDOUT_FILENO, "\x1b[49m", 5);
                                    free(seg);
                                }
                            }
                            p++;
                        }
                    }
                    /* Do NOT reposition cursor here; final cursor placement happens after drawing. */
                }
                if (filerow == E.cy && E.current_highlight && *E.current_highlight) {
                    // move cursor to end of line to prevent \x1b[K from clearing the rest after overlay
                    int screen_row = (conf.show_tab_bar ? 3 : 2) + y;
                    int end_col = prefix_len + 1 + len;
                    // ensure attributes are reset before repositioning the cursor
                    write(STDOUT_FILENO, "\x1b[0m", 4);
                    char buf[64]; int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", screen_row, end_col);
                    if (n > 0) write(STDOUT_FILENO, buf, n);
                }
            }
        } else {
            // print line number for blank rows
            int n = snprintf(linebuf, sizeof(linebuf), "\x1b[90m%*d)\x1b[0m ", ln_width, filerow + 1);
            if (n > 0) write(STDOUT_FILENO, linebuf, (size_t)n);
        }

        write(STDOUT_FILENO, "\x1b[K", 3); // clear to end of line
        if (y < content_rows - 1) write(STDOUT_FILENO, "\r\n", 2);
    }

    // If help is visible, draw it full-page and return
    if (E.help_visible) {
        draw_help_page();
        return;
    }

    // If output pane is visible, render it full-page and return
    if (E.output_visible) {
        // Ensure we're showing the latest on-disk log when rendering output pane
        output_load_last_log();
        // clear and draw full page
        write(STDOUT_FILENO, "\x1b[2J", 4);
        write(STDOUT_FILENO, "\x1b[H", 3);
        // header
        char hdr[256]; int hn = snprintf(hdr, sizeof(hdr), "Output (%d lines)", E.output_n);
        char buf[512]; int pn = snprintf(buf, sizeof(buf), "\x1b[1;37m%s\x1b[0m", hdr);
        if (pn>0) write(STDOUT_FILENO, buf, (size_t)pn);
        // list available rows
        int pageSize = E.screenrows - 4; if (pageSize < 1) pageSize = 1;
        int start = E.output_scroll; if (start < 0) start = 0; if (start > E.output_n - 1) start = (E.output_n > 0) ? E.output_n - 1 : 0;
        int end = start + pageSize; if (end > E.output_n) end = E.output_n;
        for (int i = start; i < end; i++) {
            int ln = 2 + (i - start);
            char idxbuf[64]; int in = snprintf(idxbuf, sizeof(idxbuf), "\x1b[%d;1H", ln);
            if (in>0) write(STDOUT_FILENO, idxbuf, (size_t)in);
            if (i == E.output_sel) write(STDOUT_FILENO, "\x1b[7m", 4);
            // print line (truncate to screen width)
            const char *l = E.output_lines[i]; if (!l) l = "";
            int w = E.screencols; int len = (int)strlen(l); if (len > w) len = w;
            write(STDOUT_FILENO, l, (size_t)len);
            // clear rest
            char clr[32]; int cn = snprintf(clr, sizeof(clr), "\x1b[%d;%dH\x1b[K", ln, len + 1);
            if (cn>0) write(STDOUT_FILENO, clr, (size_t)cn);
            if (i == E.output_sel) write(STDOUT_FILENO, "\x1b[m", 3);
        }
        // footer with instructions (context-sensitive for man pages)
        if (E.output_mode == 1) {
            int fn = snprintf(buf, sizeof(buf), "\x1b[%d;1H\x1b[1;91m(q/ESC)\x1b[0m \x1b[1;96mclose\x1b[0m | \x1b[1;92mEnter\x1b[0m \x1b[1;96m: open man reference\x1b[0m | \x1b[1;94mTab\x1b[0m \x1b[1;96m: cycle sections\x1b[0m | \x1b[1;93mPgUp/PgDn\x1b[0m \x1b[1;96m: scroll\x1b[m", E.screenrows);
            if (fn>0) write(STDOUT_FILENO, buf, (size_t)fn);
        } else {
            int fn = snprintf(buf, sizeof(buf), "\x1b[%d;1H\x1b[1;91m(q/ESC)\x1b[0m \x1b[1;96mclose\x1b[0m | \x1b[1;92mEnter\x1b[0m \x1b[1;96m: jump to file/line\x1b[0m | \x1b[1;94mTab\x1b[0m \x1b[1;96m: cycle errors\x1b[0m | \x1b[1;93mPgUp/PgDn\x1b[0m \x1b[1;96m: scroll\x1b[m", E.screenrows);
            if (fn>0) write(STDOUT_FILENO, buf, (size_t)fn);
        }
        return;
    }

    // Render suggestions overlay (if any) on top of the editor
    if (suggestions_visible()) {
        render_suggestions_overlay();
        return; // overlay drawn, skip further drawing to avoid artifacts
    }

    // If prompt overlay visible, draw it full-page
    if (E.prompt_visible) {
        write(STDOUT_FILENO, "\x1b[2J", 4); // clear screen
        write(STDOUT_FILENO, "\x1b[H", 3);  // move to top-left
        // draw message
        int msg_vis = visible_len(E.prompt_message);
        int msg_row = E.screenrows / 2 - 2;
        char buf[512]; int pn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH\x1b[37m%s\x1b[0m", msg_row, (E.screencols - msg_vis) / 2, E.prompt_message);
        if (pn > 0) write(STDOUT_FILENO, buf, (size_t)pn);
        // draw options
        int opt_vis = visible_len(E.prompt_options);
        int opt_row = msg_row + 2;
        pn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH\x1b[37m%s\x1b[0m", opt_row, (E.screencols - opt_vis) / 2, E.prompt_options);
        if (pn > 0) write(STDOUT_FILENO, buf, (size_t)pn);
        // position cursor out of way
        pn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", E.screenrows, E.screencols);
        if (pn > 0) write(STDOUT_FILENO, buf, (size_t)pn);
        return;
    }

    // (welcome page handled earlier as full-page; skip drawing here)
    if (E.welcome_visible) return;

    // If file browser overlay visible, draw it on top and return
    // (drawn by show_file_browser when active)
    // if (E.browser_visible) { draw_file_browser(); return; }


    // position cursor (account for line-number prefix and horizontal offset)
    char buf[64];
    int base_row = conf.show_tab_bar ? 3 : 2;
    int screen_r = (E.cy - E.row_offset) + base_row; // base_row accounts for status (+tab if enabled)
    if (screen_r < base_row) screen_r = base_row;
    if (screen_r > E.screenrows) screen_r = E.screenrows;
    int c = E.cx - E.col_offset + 1 + prefix_len; // 1-indexed column plus prefix, minus offset
    if (c < prefix_len + 1) c = prefix_len + 1;
    if (c > E.screencols) c = E.screencols;

    /* VIEW mode visual indicator: draw a bold, bright 'v' just above the cursor
       to make the view-mode cursor state more obvious. This overlays one
       character at the same column on the previous row when possible. Use
       bright yellow for high contrast. */
    if (E.mode == MODE_VIEW) {
        int vsr = screen_r - 1; /* superscript row */
        if (vsr >= base_row) {
            char ov[64]; int on = snprintf(ov, sizeof(ov), "\x1b[%d;%dH\x1b[1m\x1b[93mv\x1b[0m", vsr, c);
            if (on > 0) write(STDOUT_FILENO, ov, (size_t)on);
        }
    }
    int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dH\x1b[?25h", screen_r, c);
    if (n > 0) write(STDOUT_FILENO, buf, (size_t)n);
}
