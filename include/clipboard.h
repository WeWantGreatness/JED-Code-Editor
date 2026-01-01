/* clipboard.h - Clipboard operations (copy, paste, system clipboard integration) */

#ifndef CLIPBOARD_H
#define CLIPBOARD_H

#include <stddef.h>

/* Forward declaration of the Editor structure */
struct Editor;

/* System clipboard integration */
void clipboard_push_system(const char *text);
char *clipboard_pull_system(void);

/* Copy operations */
void clipboard_copy_line(struct Editor *ed, int line_num);
void clipboard_copy_lines(struct Editor *ed, int *line_list, int count);

/* Paste operations */
void clipboard_paste_at_line(struct Editor *ed, int line_num);
void clipboard_paste_at_line_front(struct Editor *ed, int line_num);
void clipboard_paste_at_cursor(struct Editor *ed);

/* Helper functions */
char *clipboard_trim_leading_whitespace(const char *str);

#endif /* CLIPBOARD_H */
