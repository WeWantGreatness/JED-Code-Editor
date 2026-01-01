/* terminal.c - Terminal control, raw mode, and keyboard input
 *
 * This module handles:
 * - Raw mode enable/disable (canonical → raw terminal mode)
 * - Terminal window size detection
 * - Keyboard input reading (including CSI escape sequences)
 * - Signal handlers (SIGWINCH, SIGTERM, etc.)
 * - Cursor color control
 */

#define _DEFAULT_SOURCE
#include "terminal.h"
#include "jed.h"
#include "clipboard.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <signal.h>
#include <ctype.h>

/* Track whether raw mode was initialized */
static int __raw_inited = 0;

/* Flag set by SIGWINCH handler */
int winch_received = 0;

/* ============================================================================
 * Raw Mode Control
 * ============================================================================ */

void disableRawMode(void) {
    /* restore primary screen buffer so previous terminal scrollback isn't visible */
    write(STDOUT_FILENO, "\x1b[?1049l", 8);
    if (__raw_inited) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &E.orig_termios);
        __raw_inited = 0;
    }
}

void enableRawMode(void) {
    if (!__raw_inited) {
        if (tcgetattr(STDIN_FILENO, &E.orig_termios) == -1) die("tcgetattr");
        atexit(disableRawMode);
        __raw_inited = 1;
    }

    struct termios raw = E.orig_termios;
    raw.c_iflag &= ~(ICRNL | IXON | ISTRIP | INPCK | BRKINT);
    raw.c_oflag &= ~(OPOST);
    raw.c_lflag &= ~(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_cflag |= (CS8);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) die("tcsetattr");
    /* set cursor to blinking bar style */
    write(STDOUT_FILENO, "\x1b[5 q", 5);
    /* switch to alternate screen buffer so editor session doesn't pollute scrollback */
    write(STDOUT_FILENO, "\x1b[?1049h", 8);
}

/* ============================================================================
 * Signal Handlers
 * ============================================================================ */

void handle_terminate_signal(int sig) {
    disableRawMode();
    /* restore default handler and re-raise so process terminates as usual */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_DFL;
    sigaction(sig, &sa, NULL);
    raise(sig);
}

void handle_sigwinch(int sig) {
    (void)sig;
    winch_received = 1;
}

/* ============================================================================
 * Window Size
 * ============================================================================ */

void getWindowSize(void) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
        E.screenrows = 24;
        E.screencols = 80;
    } else {
        E.screenrows = ws.ws_row;
        E.screencols = ws.ws_col;
    }
}

/* ============================================================================
 * Cursor Color
 * ============================================================================ */

void set_cursor_color(const char *hex) {
    if (!hex) return;
    char seq[64];
    int n = snprintf(seq, sizeof(seq), "\x1b]12;%s\x07", hex);
    if (n > 0) write(STDOUT_FILENO, seq, (size_t)n);
}

void reset_cursor_color(void) {
    /* send OSC 112 to request default (not universally supported) */
    write(STDOUT_FILENO, "\x1b]112\x07", sizeof("\x1b]112\x07") - 1);
}

/* ============================================================================
 * Keyboard Input
 * ============================================================================ */

int readKey(void) {
    char c;
    ssize_t nread = read(STDIN_FILENO, &c, 1);
    if (nread <= 0) return -1;
    
    if (c == 27) { /* escape sequence */
        /* Wait briefly to see if there's more bytes (CSI sequence) */
        fd_set rdset;
        struct timeval tv;
        FD_ZERO(&rdset);
        FD_SET(STDIN_FILENO, &rdset);
        tv.tv_sec = 0;
        tv.tv_usec = 100000; /* 100ms */
        int r = select(STDIN_FILENO + 1, &rdset, NULL, NULL, &tv);
        if (r <= 0) {
            return 27; /* lone ESC */
        }
        
        char buf[64];
        if (read(STDIN_FILENO, &buf[0], 1) <= 0) return 27;
        if (read(STDIN_FILENO, &buf[1], 1) <= 0) buf[1] = '\0';

        if (buf[0] == '[') {
            /* Read an integer parameter sequence ending with '~' or a single-letter CSI. */
            if (isdigit((unsigned char)buf[1])) {
                /* Read numeric parameter(s) one byte at a time */
                char num[16];
                int ni = 0;
                char ch = buf[1];
                
                while (1) {
                    if (ch == '~') break;
                    if (ni + 1 < (int)sizeof(num) && isdigit((unsigned char)ch)) num[ni++] = ch;
                    if (read(STDIN_FILENO, &ch, 1) <= 0) { ch = '\0'; break; }
                }
                num[ni] = '\0';
                int code = atoi(num);
                
                if (code == 200) {
                    /* Bracketed paste start: read until ESC [ 201 ~ */
                    char *pbuf = NULL;
                    size_t psz = 0;
                    
                    while (1) {
                        char x;
                        if (read(STDIN_FILENO, &x, 1) <= 0) break;
                        
                        if (x == 27) {
                            char s1 = '\0';
                            if (read(STDIN_FILENO, &s1, 1) <= 0) {
                                size_t npsz = psz + 1;
                                char *tmp = realloc(pbuf, npsz + 1);
                                if (!tmp) { free(pbuf); pbuf = NULL; break; }
                                pbuf = tmp;
                                pbuf[psz++] = 27;
                                pbuf[psz] = '\0';
                                break;
                            }
                            
                            if (s1 == '[') {
                                char n2[8];
                                int n2i = 0;
                                char ch2 = '\0';
                                
                                while (1) {
                                    if (read(STDIN_FILENO, &ch2, 1) <= 0) break;
                                    if (ch2 == '~') break;
                                    if (n2i + 1 < (int)sizeof(n2)) n2[n2i++] = ch2;
                                }
                                n2[n2i] = '\0';
                                
                                if (ch2 == '~' && atoi(n2) == 201) {
                                    break; /* end of paste */
                                } else {
                                    size_t add = 2 + n2i + 1;
                                    size_t npsz = psz + add;
                                    char *tmp = realloc(pbuf, npsz + 1);
                                    if (!tmp) { free(pbuf); pbuf = NULL; break; }
                                    pbuf = tmp;
                                    pbuf[psz++] = 27;
                                    pbuf[psz++] = '[';
                                    for (int t = 0; t < n2i; t++) pbuf[psz++] = n2[t];
                                    if (ch2 != '~') pbuf[psz++] = ch2;
                                    pbuf[psz] = '\0';
                                    continue;
                                }
                            } else {
                                size_t npsz = psz + 2;
                                char *tmp = realloc(pbuf, npsz + 1);
                                if (!tmp) { free(pbuf); pbuf = NULL; break; }
                                pbuf = tmp;
                                pbuf[psz++] = 27;
                                pbuf[psz++] = s1;
                                pbuf[psz] = '\0';
                                continue;
                            }
                        } else {
                            size_t npsz = psz + 1;
                            char *tmp = realloc(pbuf, npsz + 1);
                            if (!tmp) { free(pbuf); pbuf = NULL; break; }
                            pbuf = tmp;
                            pbuf[psz++] = x;
                            pbuf[psz] = '\0';
                        }
                    }
                    
                    if (pbuf && psz > 0) {
                        free(E.clipboard);
                        E.clipboard = pbuf;
                        pbuf = NULL;
                        psz = 0;
                        clipboard_paste_at_cursor(&E);
                    } else {
                        free(pbuf);
                    }
                    return -1; /* consumed the paste */
                }
                
                /* Map common numeric CSI codes to keys */
                switch (code) {
                    case 1: case 7: return HOME_KEY;
                    case 3: return DEL_KEY;
                    case 4: case 8: return END_KEY;
                    case 5: return PAGE_UP;
                    case 6: return PAGE_DOWN;
                    default: break;
                }
            } else {
                switch (buf[1]) {
                    case 'A': return ARROW_UP;
                    case 'B': return ARROW_DOWN;
                    case 'C': return ARROW_RIGHT;
                    case 'D': return ARROW_LEFT;
                }
            }
        } else if (buf[0] == 'O') {
            switch (buf[1]) {
                case 'H': return HOME_KEY;
                case 'F': return END_KEY;
            }
        }
        return 27;
    }
    return (int)(unsigned char)c;
}
