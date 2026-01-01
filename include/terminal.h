/* terminal.h - Terminal control and keyboard input */

#ifndef TERMINAL_H
#define TERMINAL_H

/* Special key codes */
#define ARROW_LEFT 1000
#define ARROW_RIGHT 1001
#define ARROW_UP 1002
#define ARROW_DOWN 1003
#define HOME_KEY 1004
#define END_KEY 1005
#define PAGE_UP 1006
#define PAGE_DOWN 1007
#define DEL_KEY 1008

/* Flag set by SIGWINCH handler - check this in main loop */
extern int winch_received;

/* Raw mode control */
void enableRawMode(void);
void disableRawMode(void);

/* Signal handlers */
void handle_terminate_signal(int sig);
void handle_sigwinch(int sig);

/* Window size */
void getWindowSize(void);

/* Cursor color */
void set_cursor_color(const char *hex);
void reset_cursor_color(void);

/* Keyboard input - returns key code or -1 */
int readKey(void);

#endif /* TERMINAL_H */
