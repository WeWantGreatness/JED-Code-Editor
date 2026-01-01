#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "jed.h"
#include "ui_utils.h"

void draw_help_page(void) {
    // Full-screen help page with scrolling and selection
    write(STDOUT_FILENO, "\x1b[2J", 4);
    write(STDOUT_FILENO, "\x1b[H", 3);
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
        "\x1b[93mcl<N>\x1b[0m                      Copy line(s) N or range",
        "\x1b[93mp\x1b[0m                          Paste at cursor",
        "\x1b[93mpl<N>\x1b[0m                      Paste at line N",
        "\x1b[93mplf<N>\x1b[0m                     Paste at front of line N",
        "\x1b[93mdall\x1b[0m                       Delete all lines",
        "\x1b[93mdl<N>\x1b[0m                      Clear text on line N (remove if empty)",
        "\x1b[93mdl<Range>\x1b[0m                  Clear text on range (remove empty lines)",
        "\x1b[93mdl<N>w\x1b[0m                     Delete last N words",
        "\x1b[93mdf<N>w\x1b[0m                     Delete first N words",
        "",
        "\x1b[96mNavigation\x1b[0m",
        "\x1b[93mjl<N>\x1b[0m                      Jump to front of line N",
        "\x1b[93mjml<N>\x1b[0m                     Jump to middle of line N",
        "\x1b[93mjel<N>\x1b[0m                     Jump to end of line N",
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

    int content_h = E.screenrows - 4;
    if (content_h > n) content_h = n;

    if (E.help_sel < 0) E.help_sel = 0;
    if (E.help_sel >= n) E.help_sel = (n > 0) ? n - 1 : 0;

    if (E.help_scroll < 0) E.help_scroll = 0;
    int max_scroll = n - content_h;
    if (max_scroll < 0) max_scroll = 0;
    if (E.help_scroll > max_scroll) E.help_scroll = max_scroll;

    if (E.help_sel < E.help_scroll) E.help_scroll = E.help_sel;
    else if (E.help_sel >= E.help_scroll + content_h) E.help_scroll = E.help_sel - content_h + 1;

    int maxlen = 0;
    for (int i = 0; i < n; i++) {
        int l = (int)strlen(lines[i]);
        if (l > maxlen) maxlen = l;
    }
    int boxw = maxlen + 4;
    if (boxw > E.screencols) boxw = E.screencols;

    int title_row = 1;
    char title_buf[128];
    int tn = snprintf(title_buf, sizeof(title_buf), "\x1b[%d;%dH\x1b[1;96mHelp - Use arrows to navigate, Enter/Esc to close\x1b[0m", title_row, (E.screencols - 50) / 2);
    if (tn > 0) write(STDOUT_FILENO, title_buf, (size_t)tn);

    for (int i = 0; i < content_h; i++) {
        int line_idx = E.help_scroll + i;
        if (line_idx >= n) break;
        int ln = title_row + 1 + i + 1;
        int col = (E.screencols - boxw) / 2 + 2;
        char buf[128];
        int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", ln, col);
        if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
        const char *line = lines[line_idx];
        int len = (int)strlen(line);
        int avail = boxw - 4; if (avail < 0) avail = 0;
        int towrite = (len > avail) ? avail : len;
        int is_header = (len > 0 && line[len-1] == ':');
        int is_sel = (line_idx == E.help_sel);
        if (is_sel) write(STDOUT_FILENO, "\x1b[7m", 4);
        if (is_header) write(STDOUT_FILENO, "\x1b[96m", 5);
        if (towrite > 0) write(STDOUT_FILENO, line, (size_t)towrite);
        if (is_header) write(STDOUT_FILENO, "\x1b[0m", 4);
        if (is_sel) write(STDOUT_FILENO, "\x1b[0m", 4);
        int pad = avail - towrite;
        for (int p = 0; p < pad; p++) write(STDOUT_FILENO, " ", 1);
    }

    int footer_row = E.screenrows;
    char footer_buf[128];
    int fn = snprintf(footer_buf, sizeof(footer_buf), "\x1b[%d;1H\x1b[90mLine %d/%d - Press Enter or Esc to close\x1b[0m", footer_row, E.help_sel + 1, n);
    if (fn > 0) write(STDOUT_FILENO, footer_buf, (size_t)fn);
}

void draw_welcome_overlay(void) {
    const char *lines[] = {
        "\x1b[1;96mWelcome to JED\x1b[0m",
        "\x1b[1;94mJamal Enhanced Editor\x1b[0m",
        "",
        "\x1b[37mA small, fast terminal modal editor.\x1b[0m",
        "",
        "Type \x1b[1;33m'help'\x1b[0m for helpful tips.",
        "Press \x1b[1;32mESC\x1b[0m to begin editing.",
        "",
        "\x1b[93mTips:\x1b[0m",
        "Type \x1b[1;33m'b'\x1b[0m to open the file browser.",
        "Type \x1b[1;33m'open <filename>'\x1b[0m to open a file \x1b[1;33m(creates new if it doesn't exist)\x1b[0m.",
    };
    int n = sizeof(lines) / sizeof(lines[0]);

    int maxvis = 0;
    for (int i = 0; i < n; i++) {
        int vl = visible_len(lines[i]);
        if (vl > maxvis) maxvis = vl;
    }

    int boxw = maxvis + 8;
    if (boxw > E.screencols - 4) boxw = E.screencols - 4;
    if (boxw < 40) boxw = 40;

    int sy = (E.screenrows / 2) - (n / 2);
    if (sy < 1) sy = 1;

    int pad_left = (E.screencols - boxw) / 2;
    if (pad_left < 0) pad_left = 0;

    char divbuf[256];
    int dlen = snprintf(divbuf, sizeof(divbuf), "\x1b[%d;%dH", sy - 1, pad_left + 1);
    if (dlen > 0) write(STDOUT_FILENO, divbuf, (size_t)dlen);
    for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, "-", 1);

    for (int i = 0; i < n; i++) {
        const char *line = lines[i];
        int vl = visible_len(line);
        int col = (E.screencols - vl) / 2;
        if (col < 1) col = 1;
        char buf[128];
        int written = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", sy + i, col);
        if (written > 0) write(STDOUT_FILENO, buf, (size_t)written);
        write(STDOUT_FILENO, line, strlen(line));
        int pad = (E.screencols - (col + vl - 1));
        if (pad > 0) { for (int p = 0; p < pad; p++) write(STDOUT_FILENO, " ", 1); }
    }

    int bd = snprintf(divbuf, sizeof(divbuf), "\x1b[%d;%dH", sy + n, pad_left + 1);
    if (bd > 0) write(STDOUT_FILENO, divbuf, (size_t)bd);
    for (int x = 0; x < boxw; x++) write(STDOUT_FILENO, "-", 1);

    int cmd_row = E.screenrows;
    char buf[32];
    snprintf(buf, sizeof(buf), "\x1b[%d;1H\x1b[K\x1b[1;37m:", cmd_row);
    write(STDOUT_FILENO, buf, strlen(buf));
    if (E.command_len > 0) write(STDOUT_FILENO, E.command_buf, E.command_len);
    write(STDOUT_FILENO, "\x1b[0m", 4);
    snprintf(buf, sizeof(buf), "\x1b[%d;%dH", cmd_row, 2 + E.command_len);
    write(STDOUT_FILENO, buf, strlen(buf));
}
