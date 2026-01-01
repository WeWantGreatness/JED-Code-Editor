#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "jed.h"
#include "terminal.h"
#include "ui_utils.h"

// Blocking picker (used by Tab-triggered flow). Returns selected index or -1 if cancelled.
int pick_from_matches(const char *const *matches, int n) {
    if (!matches || n <= 0) return -1;
    int sel = 0;
    while (1) {
        if (winch_received) { getWindowSize(); editorRefreshScreen(); winch_received = 0; }
        // compute max visible length (account for ANSI sequences)
        int maxlen = 0; for (int i = 0; i < n; i++) { int l = visible_len(matches[i]); if (l > maxlen) maxlen = l; }
        int colw = maxlen + 6; if (colw < 18) colw = 18; // minimum column width
        int cols = E.screencols / colw; if (cols < 1) cols = 1; if (cols > n) cols = n;
        int rows = (n + cols - 1) / cols;
        int boxw = cols * colw; if (boxw > E.screencols) boxw = E.screencols;
        int boxh = rows + 4; if (boxh > E.screenrows) boxh = E.screenrows;
        int sx = (E.screencols - boxw) / 2; int sy = (E.screenrows - boxh) / 2;
        // clear the full screen to avoid overlay artifacts from previous popups
        write(STDOUT_FILENO, "\x1b[2J", 4); // clear entire screen
        write(STDOUT_FILENO, "\x1b[H", 3);    // move to top-left
        // draw box background (clear box region explicitly for clarity)
        for (int y = 0; y < boxh; y++) {
            char buf[128]; int ln = sy + y + 1;
            int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln, sx + 1);
            if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
            for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, " ", 1);
        }
        // title (bold white) + small hint (dim)
        char title[128]; snprintf(title, sizeof(title), "\x1b[1;97mSelect an option\x1b[0m \x1b[90m(use arrows, Enter to select, q to cancel)\x1b[0m");
        int col = sx + 2; int ln = sy + 1; char linebuf[256]; int pn = snprintf(linebuf, sizeof(linebuf), "\x1b[%d;%dH%s", ln, col, title); if (pn>0) write(STDOUT_FILENO, linebuf, (size_t)pn);
        // draw items in columns (column-major ordering for balanced display)
        for (int r = 0; r < rows; r++) {
            int ln2 = sy + 2 + r;
            for (int c = 0; c < cols; c++) {
                int idx = r + c * rows; if (idx >= n) continue;
                int colstart = sx + 2 + c * colw;
                char buf[1024]; int rn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln2, colstart);
                if (rn > 0) write(STDOUT_FILENO, buf, (size_t)rn);
                int isSel = (idx == sel);
                if (isSel) write(STDOUT_FILENO, "\x1b[7m", 4); // reverse for selection
                // number (cyan) then item (yellow/green for dirs)
                char numbuf[32]; snprintf(numbuf, sizeof(numbuf), "\x1b[96m%2d)\x1b[0m ", idx+1);
                write(STDOUT_FILENO, numbuf, strlen(numbuf));
                int is_dir = (matches[idx][strlen(matches[idx]) - 1] == '/');
                if (is_dir) write(STDOUT_FILENO, "\x1b[92m", 5);
                else write(STDOUT_FILENO, "\x1b[37m", 5);
                write(STDOUT_FILENO, matches[idx], strlen(matches[idx]));
                write(STDOUT_FILENO, "\x1b[0m", 4);
                // pad to column width
                int pad = colw - 4 - visible_len(matches[idx]); if (pad > 0) { for (int p = 0; p < pad; p++) write(STDOUT_FILENO, " ", 1); }
                if (isSel) write(STDOUT_FILENO, "\x1b[m", 3);
            }
        }
        // footer: show index hint
        int foot_ln = sy + boxh - 1; int foot_col = sx + 2;
        char foot[128]; int fp = snprintf(foot, sizeof(foot), "\x1b[%d;%dH\x1b[90mPress number to jump directly, arrows to move, Enter to pick\x1b[0m", foot_ln, foot_col);
        if (fp > 0) write(STDOUT_FILENO, foot, (size_t)fp);
        // position cursor out of way
        char cur[64]; int m = snprintf(cur, sizeof(cur), "\x1b[%d;%dH", sy + boxh, sx + 1); if (m>0) write(STDOUT_FILENO, cur, (size_t)m);
        // read key
        int k = readKey(); if (k == -1) continue;
        if (k >= '1' && k <= '9') {
            int v = k - '0'; if (v >= 1 && v <= n) return v - 1; continue;
        }
        if (k == ARROW_DOWN) {
            // move down by one row (wrap)
            int r = sel % rows; int c = sel / rows; r = (r + 1) % rows; int newsel = r + c * rows; if (newsel >= n) newsel = sel; sel = newsel; continue;
        }
        if (k == ARROW_UP) {
            int r = sel % rows; int c = sel / rows; r = (r - 1 + rows) % rows; int newsel = r + c * rows; if (newsel >= n) newsel = sel; sel = newsel; continue;
        }
        if (k == ARROW_LEFT) {
            int r = sel % rows; int c = sel / rows; c = (c - 1 + cols) % cols; int newsel = r + c * rows; if (newsel < n) sel = newsel; continue;
        }
        if (k == ARROW_RIGHT) {
            int r = sel % rows; int c = sel / rows; c = (c + 1) % cols; int newsel = r + c * rows; if (newsel < n) sel = newsel; continue;
        }
        if (k == '\r' || k == '\n' || k == '\t') {
            // restore screen and refresh before returning
            write(STDOUT_FILENO, "\x1b[2J", 4); write(STDOUT_FILENO, "\x1b[H", 3); editorRefreshScreen();
            return sel;
        }
        if (k == 27 || k == 'q' || k == 'Q') { return -1; }
    }
}

int pick_multi_from_matches_with_desc(const char *const *labels, const char *const *descs, int n, int *out_flags) {
    if (!labels || n <= 0 || !out_flags) return -1;
    for (int i = 0; i < n; i++) out_flags[i] = 0;
    int sel = 0;
    while (1) {
        if (winch_received) { getWindowSize(); editorRefreshScreen(); winch_received = 0; }
        int maxlabel = 0; int maxdesc = 0;
        for (int i = 0; i < n; i++) {
            int lv = visible_len(labels[i]);
            if (lv > maxlabel) maxlabel = lv;
            if (descs && descs[i]) {
                int dv = visible_len(descs[i]);
                if (dv > maxdesc) maxdesc = dv;
            }
        }
        int colw = maxlabel + maxdesc + 12; if (colw < 40) colw = 40; if (colw > E.screencols - 4) colw = E.screencols - 4;
        int rows = (n < (E.screenrows - 6)) ? n : (E.screenrows - 6);
        int boxh = rows + 4; int boxw = colw; int sx = (E.screencols - boxw) / 2; int sy = (E.screenrows - boxh) / 2;
        write(STDOUT_FILENO, "\x1b[2J", 4);
        write(STDOUT_FILENO, "\x1b[H", 3);
        for (int y = 0; y < boxh; y++) {
            char buf[128]; int ln = sy + y + 1;
            int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln, sx + 1);
            if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
            for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, " ", 1);
        }
        char title[256]; snprintf(title, sizeof(title), "\x1b[1;97mSelect options (Space to toggle, Enter to accept)\x1b[0m");
        int col = sx + 2; int ln = sy + 1;
        char linebuf[256]; int pn = snprintf(linebuf, sizeof(linebuf), "\x1b[%d;%dH%s", ln, col, title);
        if (pn > 0) write(STDOUT_FILENO, linebuf, (size_t)pn);

        int start = 0; if (sel >= rows) start = sel - rows + 1;
        int end = start + rows; if (end > n) end = n;
        for (int i = start; i < end; i++) {
            int ln2 = sy + 2 + (i - start);
            int col2 = sx + 2;
            char buf[1024]; int rn = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln2, col2);
            if (rn > 0) write(STDOUT_FILENO, buf, (size_t)rn);
            int isSel = (i == sel);
            if (isSel) write(STDOUT_FILENO, "\x1b[7m", 4);
            if (out_flags[i]) write(STDOUT_FILENO, "[\x1b[92mx\x1b[0m] ", 9);
            else write(STDOUT_FILENO, "[ ] ", 3);
            char labbuf[512]; snprintf(labbuf, sizeof(labbuf), "\x1b[96m%s\x1b[0m", labels[i]);
            write(STDOUT_FILENO, labbuf, strlen(labbuf));
            int pad = 2 + maxlabel - visible_len(labels[i]);
            for (int p = 0; p < pad; p++) write(STDOUT_FILENO, " ", 1);
            if (descs && descs[i]) {
                char descbuf[512]; snprintf(descbuf, sizeof(descbuf), "\x1b[90m%s\x1b[0m", descs[i]);
                write(STDOUT_FILENO, descbuf, strlen(descbuf));
            }
            if (isSel) write(STDOUT_FILENO, "\x1b[m", 3);
        }
        int foot_ln = sy + boxh - 1; int foot_col = sx + 2;
        char foot[128]; int fp = snprintf(foot, sizeof(foot), "\x1b[%d;%dH\x1b[90mSpace toggles • Enter accepts • Esc cancels\x1b[0m", foot_ln, foot_col);
        if (fp > 0) write(STDOUT_FILENO, foot, (size_t)fp);
        char cur[64]; int m = snprintf(cur, sizeof(cur), "\x1b[%d;%dH", sy + boxh, sx + 1);
        if (m > 0) write(STDOUT_FILENO, cur, (size_t)m);

        int k = readKey();
        if (k == -1) continue;
        if (k == ARROW_DOWN) {
            if (sel + 1 < n) sel++;
            if (sel >= end) {
                start++; end++;
                if (end > n) { end = n; start = end - rows; if (start < 0) start = 0; }
            }
            continue;
        }
        if (k == ARROW_UP) {
            if (sel > 0) sel--;
            if (sel < start) {
                start--; if (start < 0) start = 0;
                end = start + rows; if (end > n) end = n;
            }
            continue;
        }
        if (k == ' ') { out_flags[sel] = !out_flags[sel]; continue; }
        if (k == '\r' || k == '\n') {
            int cnt = 0; for (int i = 0; i < n; i++) if (out_flags[i]) cnt++;
            write(STDOUT_FILENO, "\x1b[2J", 4); write(STDOUT_FILENO, "\x1b[H", 3); editorRefreshScreen();
            return cnt;
        }
        if (k == 27 || k == 'q' || k == 'Q') { return -1; }
    }
}
