/* command.h - Command execution and parsing
 *
 * This module provides the main command interpreter for the editor's command mode.
 * When the user presses ':' in VIEW mode, they can type commands like "j10" (jump
 * to line 10), "s" (save), "q" (quit), etc. This module parses and executes them.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - Functions declared here are "exported" - other .c files can call them
 * - The actual code (implementation) is in src/command.c
 * - #ifndef/#define/#endif is an "include guard" preventing double-inclusion
 * - const char* means "pointer to characters that won't be modified"
 */

#ifndef COMMAND_H
#define COMMAND_H

/*
 * execute_command - Parse and run a command string
 *
 * @param cmd: The command string to execute (e.g., "j10", "s", "q")
 * @return: 0 on success, non-zero on error
 *
 * Commands can be chained with spaces. Examples:
 *   "j10"       - jump to line 10
 *   "d5"        - delete line 5  
 *   "s"         - save file
 *   "q"         - quit
 *   "1-5,7 d"   - delete lines 1-5 and 7
 */
int execute_command(const char *cmd);

/*
 * Case-insensitive string search helpers
 * These are like strchr() and strstr() from <string.h> but ignore case.
 * Used by the highlight/search commands.
 */
const char *strchr_icase(const char *s, char c);
const char *strstr_icase(const char *hay, const char *needle);

/*
 * parse_number_at - Extract a number from a string at given position
 *
 * @param s: The string to parse
 * @param pidx: Pointer to current index (updated after parsing)
 * @return: The parsed number, or -1 if no digits found
 */
int parse_number_at(const char *s, int *pidx);

/*
 * parse_line_list - Parse a line specification like "1-5,7,9"
 *
 * @param s: The string to parse
 * @param pidx: Pointer to current index (updated after parsing)
 * @param out: Output pointer - will be set to malloc'd array of line numbers
 * @param outc: Output count - number of lines in the array
 * @return: 0 on success
 *
 * NOTE: Caller must free(*out) when done!
 */
int parse_line_list(const char *s, int *pidx, int **out, int *outc);

/*
 * clear_current_highlight - Remove any active search highlighting
 *
 * Called when the user wants to clear the yellow highlight from
 * a previous search operation.
 */
void clear_current_highlight(void);

#endif /* COMMAND_H */
