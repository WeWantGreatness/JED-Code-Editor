#ifndef UI_UTILS_H
#define UI_UTILS_H

/* UI helper functions shared across modules */

/* Returns printable length of a string, ignoring ANSI color escape sequences. */
int visible_len(const char *s);

#endif /* UI_UTILS_H */
