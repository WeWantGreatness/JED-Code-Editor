#ifndef OUTPUT_H
#define OUTPUT_H

/* Output pane management and error parsing */

/* Clear the output pane content */
void output_clear(void);

/* Append a colorized line to the output pane */
void output_append_colored_line(const char *rawline);

/* Load last build/man log from disk */
void output_load_last_log(void);

/* Write a raw line to the on-disk build log */
void output_write_raw_to_log(const char *line);

/* Parse error location from a line (path:line:col format) */
int parse_error_location(const char *line, char *path, int pathlen, int *lineno, int *colno);

/* Detect if a line is a man page section header */
int is_man_header(const char *line);

/* Strip ANSI escape sequences from a string */
int strip_ansi(const char *in, char *out, int outlen);

#endif /* OUTPUT_H */
