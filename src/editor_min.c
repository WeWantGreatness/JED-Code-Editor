#define _DEFAULT_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/select.h>
#include <time.h>
#include <sys/time.h>
#include <pty.h>
#include <signal.h>
#include <dirent.h>
#include <strings.h>  /* for strcasestr */

#include <sys/stat.h>
#include <unistd.h>

/* Syntax highlighting and include classification */
#include "highlight.h"
#include "include_classifier.h"
#include "jed.h"
#include "file_browser.h"
#include "overlays.h"
#include "picker.h"
#include "ui_utils.h"
#include "clipboard.h"
#include <limits.h>


/* Main editor state - defined here, declared extern in jed.h */
struct Editor E;

/* Signal flag for include cache updates from background classifier */
static volatile sig_atomic_t include_update_received = 0;
static void handle_include_update_signal(int sig) {
    (void)sig;
    include_update_received = 1;
}


void die(const char *s) {
    perror(s);
    exit(1);
}

// Forward declarations used by embedded terminal and file browser
void editorRefreshScreen(void);
int alphasort_entries(const void *a, const void *b);
void open_file_in_new_tab(const char *fname);

// Forward declarations for functions used by tab module
char *serialize_buffer(void);
void load_buffer_from_string(const char *s);
void editorScroll(void);

void set_language_from_filename(const char *fname) {
    const char *lang = NULL;
    const char *ext = strrchr(fname, '.');
    if (ext) {
        if (strcasecmp(ext, ".c") == 0 || strcasecmp(ext, ".h") == 0) lang = "c";
        else if (strcasecmp(ext, ".cpp") == 0 || strcasecmp(ext, ".cc") == 0 || strcasecmp(ext, ".cxx") == 0 || strcasecmp(ext, ".hpp") == 0) lang = "cpp";
        else if (strcasecmp(ext, ".py") == 0) lang = "python";
        else if (strcasecmp(ext, ".js") == 0) lang = "javascript";
        else if (strcasecmp(ext, ".jsx") == 0) lang = "javascriptreact";
        else if (strcasecmp(ext, ".ts") == 0) lang = "typescript";
        else if (strcasecmp(ext, ".tsx") == 0) lang = "typescriptreact";
        else if (strcasecmp(ext, ".java") == 0) lang = "java";
        else if (strcasecmp(ext, ".go") == 0) lang = "go";
        else if (strcasecmp(ext, ".rs") == 0) lang = "rust";
        else if (strcasecmp(ext, ".rb") == 0) lang = "ruby";
        else if (strcasecmp(ext, ".php") == 0) lang = "php";
        else if (strcasecmp(ext, ".html") == 0 || strcasecmp(ext, ".htm") == 0) lang = "html";
        else if (strcasecmp(ext, ".css") == 0) lang = "css";
        else if (strcasecmp(ext, ".json") == 0) lang = "json";
        else if (strcasecmp(ext, ".xml") == 0) lang = "xml";
        else if (strcasecmp(ext, ".yml") == 0 || strcasecmp(ext, ".yaml") == 0) lang = "yaml";
        else if (strcasecmp(ext, ".toml") == 0) lang = "toml";
        else if (strcasecmp(ext, ".md") == 0) lang = "markdown";
        else if (strcasecmp(ext, ".sh") == 0 || strcasecmp(ext, ".bash") == 0) lang = "bash";
        else if (strcasecmp(ext, ".zsh") == 0) lang = "zsh";
        else if (strcasecmp(ext, ".ps1") == 0) lang = "ps1";
        else if (strcasecmp(ext, ".swift") == 0) lang = "swift";
        else if (strcasecmp(ext, ".kt") == 0) lang = "kotlin";
        else if (strcasecmp(ext, ".cs") == 0) lang = "cs";
        else if (strcasecmp(ext, ".lua") == 0) lang = "lua";
        else if (strcasecmp(ext, ".r") == 0) lang = "r";
        else if (strcasecmp(ext, ".sql") == 0) lang = "sql";
        else if (strcasecmp(ext, ".pl") == 0 || strcasecmp(ext, ".pm") == 0) lang = "perl";
        else if (strcasecmp(ext, ".ps") == 0) lang = NULL;
    }
    if (lang) set_language(lang);
}

// Run an embedded shell using forkpty; temporarily restore terminal mode so shell behaves normally
void run_embedded_terminal(void) {
    const char *shell = getenv("SHELL"); if (!shell) shell = "/bin/sh";

    // ensure terminal is in raw mode so we can forward keystrokes to the PTY master
    enableRawMode();

    int masterfd; pid_t pid = forkpty(&masterfd, NULL, NULL, NULL);
    if (pid == -1) {
        snprintf(E.msg, sizeof(E.msg), "forkpty failed: %s", strerror(errno)); E.msg_time = time(NULL);
        enableRawMode();
        return;
    }
    if (pid == 0) {
        // child: exec shell (this replaces the child)
        execlp(shell, shell, (char *)NULL);
        _exit(127);
    }

    // parent: mirror window size to pty
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) ioctl(masterfd, TIOCSWINSZ, &ws);

    // we'll forward control bytes (Ctrl-C, Ctrl-Z, Ctrl-]) to the child directly

    // forwarding loop: stdin -> masterfd, masterfd -> stdout
    int flags_master = fcntl(masterfd, F_GETFL, 0);
    fcntl(masterfd, F_SETFL, flags_master | O_NONBLOCK);
    int flags_stdin = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags_stdin & ~O_NONBLOCK);

    char ibuf[4096], obuf[4096];
    int child_exited = 0;
    while (!child_exited) {
        fd_set rfds;
        FD_ZERO(&rfds);
        if (winch_received) {
            struct winsize _ws;
            if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &_ws) == 0) ioctl(masterfd, TIOCSWINSZ, &_ws);
            getWindowSize();
            editorScroll();
            winch_received = 0;
        }
        FD_SET(masterfd, &rfds);
        FD_SET(STDIN_FILENO, &rfds);
        int maxfd = (masterfd > STDIN_FILENO) ? masterfd : STDIN_FILENO;
        int rv = select(maxfd + 1, &rfds, NULL, NULL, NULL);
        if (rv < 0) {
            if (errno == EINTR) {
                // check child status
                int st;
                pid_t w = waitpid(pid, &st, WNOHANG);
                if (w == pid) { child_exited = 1; break; }
                continue;
            }
            break;
        }
        if (FD_ISSET(masterfd, &rfds)) {
            ssize_t r = read(masterfd, obuf, sizeof(obuf));
            if (r > 0) write(STDOUT_FILENO, obuf, (size_t)r);
            else if (r == 0) { // EOF from child pty
                int st; waitpid(pid, &st, 0); child_exited = 1; break;
            }
        }
        if (FD_ISSET(STDIN_FILENO, &rfds)) {
            ssize_t r = read(STDIN_FILENO, ibuf, sizeof(ibuf));
            if (r > 0) {
                // handle special control bytes individually, forward others
                for (ssize_t bi = 0; bi < r; bi++) {
                    unsigned char b = (unsigned char)ibuf[bi];
                    if (b == 29) { // Ctrl-] escape: kill child and return
                        kill(pid, SIGTERM);
                        int st; waitpid(pid, &st, 0); child_exited = 1; break;
                    } else if (b == 3) { // Ctrl-C
                        kill(pid, SIGINT);
                    } else if (b == 26) { // Ctrl-Z
                        kill(pid, SIGTSTP);
                    } else {
                        ssize_t w = write(masterfd, &b, 1);
                        (void)w;
                    }
                }
                if (child_exited) break;
            } else if (r == 0) {
                // EOF on real stdin (Ctrl-D at start): close master to send EOF to child
                close(masterfd);
                int st; waitpid(pid, &st, 0); child_exited = 1; break;
            }
        }
        // check if child exited without us noticing
        int st; pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) { child_exited = 1; break; }
    }

    // ensure child is reaped
    waitpid(pid, NULL, 0);

    // restore editor raw mode and redraw
    enableRawMode();
    editorRefreshScreen();
    snprintf(E.msg, sizeof(E.msg), "Returned from embedded terminal"); E.msg_time = time(NULL);
}

// Run a command in a PTY, capturing output to logfile and pane, allowing interactive input
int run_command_in_pty(const char *shell_cmd, FILE *out) {
    // temporarily disable raw mode to allow normal terminal behavior
    disableRawMode();



    // clear the screen before running the command to avoid leftover text
    write(STDOUT_FILENO, "\x1b[2J\x1b[H", 7);

    int masterfd;
    pid_t pid = forkpty(&masterfd, NULL, NULL, NULL);
    if (pid == -1) {
        enableRawMode();
        return -1;
    }
    if (pid == 0) {
        // child: execute the command
        execlp("/bin/sh", "sh", "-c", shell_cmd, (char *)NULL);
        _exit(127);
    }

    // parent: mirror window size to pty
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) ioctl(masterfd, TIOCSWINSZ, &ws);

    // set masterfd non-blocking
    int flags_master = fcntl(masterfd, F_GETFL, 0);
    fcntl(masterfd, F_SETFL, flags_master | O_NONBLOCK);
    // set stdin blocking
    int flags_stdin = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags_stdin & ~O_NONBLOCK);

    char buf[1024];
    char output_buf[4096];
    int buf_pos = 0;
    int child_exited = 0;
    int exitcode = 0;

    while (!child_exited) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(masterfd, &rfds);
        FD_SET(STDIN_FILENO, &rfds);
        int maxfd = (masterfd > STDIN_FILENO) ? masterfd : STDIN_FILENO;
        int rv = select(maxfd + 1, &rfds, NULL, NULL, NULL);
        if (rv < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (FD_ISSET(masterfd, &rfds)) {
            ssize_t r = read(masterfd, buf, sizeof(buf));
            if (r > 0) {
                // write to terminal
                write(STDOUT_FILENO, buf, (size_t)r);
                // write to log
                fwrite(buf, 1, (size_t)r, out);
                fflush(out);
                // buffer for pane
                for (ssize_t i = 0; i < r; i++) {
                    if (buf[i] == '\n' || buf_pos >= (int)sizeof(output_buf) - 1) {
                        output_buf[buf_pos] = '\0';
                        output_append_colored_line(output_buf);
                        buf_pos = 0;
                    } else {
                        output_buf[buf_pos++] = buf[i];
                    }
                }
            } else if (r == 0) {
                child_exited = 1;
            }
        }
        if (FD_ISSET(STDIN_FILENO, &rfds)) {
            ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
            if (r > 0) {
                write(masterfd, buf, (size_t)r);
            } else if (r == 0) {
                close(masterfd);
                child_exited = 1;
            }
        }
        // check if child exited
        int st;
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) {
            exitcode = WEXITSTATUS(st);
            child_exited = 1;
        }
    }

    // flush any remaining output
    if (buf_pos > 0) {
        output_buf[buf_pos] = '\0';
        output_append_colored_line(output_buf);
    }

    // ensure child is reaped
    waitpid(pid, NULL, 0);

    // restore editor raw mode and redraw
    enableRawMode();
    editorRefreshScreen();

    return exitcode;
}

/* Buffer operations (editorAppendRow, editorInsertRow, editorFreeRows, 
   serialize_buffer, is_unsaved, load_buffer_from_string) moved to buffer.c */

/* Configuration (conf, load_config) moved to config.c */

/* forward declarations for functions used by the executor */
/* execute_command and helper functions moved to command.c */
/* editorInsertChar, editorInsertNewline, editorDelChar moved to edit.c */


/* editorScroll, get_man_page_text, open_man_in_new_tab, editorRefreshScreen moved to display.c */

/* editorProcessKeypress moved to keypress.c */
static void initEditor(void) {
    // load user config early
    load_config();

    E.cx = 0; E.cy = 0; E.numrows = 0; E.rows = NULL; E.row_offset = 0; E.col_offset = 0;
    E.mode = MODE_VIEW;
    E.command_len = 0;
    E.command_buf[0] = '\0';
    E.current_highlight = NULL;
    E.help_visible = 0;
    E.help_scroll = 0;
    E.help_sel = 0;
    E.history = NULL;
    E.history_count = 0;
    E.history_idx = -1;
    E.clipboard = NULL;
    E.batching = 0;
    E.saved_snapshot = NULL;
    E.filename = NULL;
    E.last_edit_kind = EDIT_KIND_NONE;
    E.last_edit_time_ms = 0;
    getWindowSize();
    // start with one empty line
    editorAppendRow("");
    // initial snapshot
    save_snapshot();
    // consider this initial state as saved (no unsaved changes)
    free(E.saved_snapshot);
    E.saved_snapshot = serialize_buffer();
    // show welcome page until user begins or opens a file
    E.welcome_visible = 1;
}

int main(int argc, char **argv) {
    /* Ensure terminals that honor COLORTERM/TERM get the correct hints
       so the editor emits truecolor/256-color sequences reliably even
       when the user hasn't exported them. We only set values when
       they're not already present to avoid stomping user configs. */
    if (!getenv("COLORTERM")) setenv("COLORTERM", "truecolor", 1);
    {
        const char *t = getenv("TERM");
        if (!t || (strstr(t, "256") == NULL && strstr(t, "-256color") == NULL)) {
            /* prefer xterm-256color as a reasonable default */
            setenv("TERM", "xterm-256color", 1);
        }
    }
    enableRawMode();

    /* register terminate signals to ensure terminal is restored */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_terminate_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
    /* handle terminal resize */
    struct sigaction ws;
    memset(&ws, 0, sizeof(ws));
    ws.sa_handler = handle_sigwinch;
    sigaction(SIGWINCH, &ws, NULL);
    /* include update signal (from background classifier worker) */
    struct sigaction us;
    memset(&us, 0, sizeof(us));
    us.sa_handler = handle_include_update_signal;
    sigaction(SIGUSR1, &us, NULL);

    initEditor();

    // If a filename is provided on the command line, open or create it
    if (argc > 1 && argv[1]) {
        const char *fn = argv[1];
        FILE *f = fopen(fn, "r");
        if (!f) {
            // create empty buffer and set filename (file not created on disk until save)
            free(E.filename);
            E.filename = strdup(fn);
            set_language_from_filename(fn);
            editorFreeRows(); editorAppendRow("");
            save_snapshot();
            free(E.saved_snapshot); E.saved_snapshot = NULL;
            snprintf(E.msg, sizeof(E.msg), "New file %s", fn); E.msg_time = time(NULL);
        } else {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f); fseek(f, 0, SEEK_SET);
            char *buf = malloc(sz + 1);
            if (buf) {
                fread(buf, 1, sz, f);
                buf[sz] = '\0';
                load_buffer_from_string(buf);
                free(buf);
                free(E.filename);
                E.filename = strdup(fn);
                /* ensure cursor starts at the beginning after opening a file */
                E.cy = 0; E.cx = 0; E.row_offset = 0; E.col_offset = 0; editorScroll();
                    /* detect language from filename extension and set highlighting */
                    const char *lang2 = NULL;
                    const char *ext2 = strrchr(fn, '.');
                    if (ext2) {
                        if (strcasecmp(ext2, ".c") == 0 || strcasecmp(ext2, ".h") == 0) lang2 = "c";
                        else if (strcasecmp(ext2, ".cpp") == 0 || strcasecmp(ext2, ".cc") == 0 || strcasecmp(ext2, ".cxx") == 0 || strcasecmp(ext2, ".hpp") == 0) lang2 = "cpp";
                        else if (strcasecmp(ext2, ".py") == 0) lang2 = "python";
                        else if (strcasecmp(ext2, ".js") == 0) lang2 = "javascript";
                        else if (strcasecmp(ext2, ".jsx") == 0) lang2 = "javascriptreact";
                        else if (strcasecmp(ext2, ".ts") == 0) lang2 = "typescript";
                        else if (strcasecmp(ext2, ".tsx") == 0) lang2 = "typescriptreact";
                        else if (strcasecmp(ext2, ".java") == 0) lang2 = "java";
                        else if (strcasecmp(ext2, ".go") == 0) lang2 = "go";
                        else if (strcasecmp(ext2, ".rs") == 0) lang2 = "rust";
                        else if (strcasecmp(ext2, ".rb") == 0) lang2 = "ruby";
                        else if (strcasecmp(ext2, ".php") == 0) lang2 = "php";
                        else if (strcasecmp(ext2, ".html") == 0 || strcasecmp(ext2, ".htm") == 0) lang2 = "html";
                        else if (strcasecmp(ext2, ".css") == 0) lang2 = "css";
                        else if (strcasecmp(ext2, ".json") == 0) lang2 = "json";
                        else if (strcasecmp(ext2, ".xml") == 0) lang2 = "xml";
                        else if (strcasecmp(ext2, ".yml") == 0 || strcasecmp(ext2, ".yaml") == 0) lang2 = "yaml";
                        else if (strcasecmp(ext2, ".toml") == 0) lang2 = "toml";
                        else if (strcasecmp(ext2, ".md") == 0) lang2 = "markdown";
                        else if (strcasecmp(ext2, ".sh") == 0 || strcasecmp(ext2, ".bash") == 0) lang2 = "bash";
                        else if (strcasecmp(ext2, ".zsh") == 0) lang2 = "zsh";
                        else if (strcasecmp(ext2, ".ps1") == 0) lang2 = "ps1";
                        else if (strcasecmp(ext2, ".swift") == 0) lang2 = "swift";
                        else if (strcasecmp(ext2, ".kt") == 0) lang2 = "kotlin";
                        else if (strcasecmp(ext2, ".cs") == 0) lang2 = "cs";
                        else if (strcasecmp(ext2, ".lua") == 0) lang2 = "lua";
                        else if (strcasecmp(ext2, ".r") == 0) lang2 = "r";
                        else if (strcasecmp(ext2, ".sql") == 0) lang2 = "sql";
                        else if (strcasecmp(ext2, ".pl") == 0 || strcasecmp(ext2, ".pm") == 0) lang2 = "perl";
                    }
                    if (lang2) set_language(lang2);
                save_snapshot();
                free(E.saved_snapshot); E.saved_snapshot = serialize_buffer();
                snprintf(E.msg, sizeof(E.msg), "Opened %s", fn); E.msg_time = time(NULL);
            }
            fclose(f);
        }
    }

    while (1) {
        if (winch_received) { getWindowSize(); editorScroll(); winch_received = 0; }
        if (include_update_received) { include_update_received = 0; snprintf(E.msg, sizeof(E.msg), "Include cache updated"); E.msg_time = time(NULL); }
        editorRefreshScreen();
        editorProcessKeypress();
    }
    editorFreeRows();
    return 0;
}

