/* edit.h - Text editing operations (insert, delete, newline)
 *
 * This module contains the core text editing functions. These are
 * called when the user types in EDIT mode. Each function modifies
 * the buffer (E.rows) and records changes for undo.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - int c for a character: In C, characters are integers (ASCII values)
 * - char* is a pointer to a string (array of characters ending in '\0')
 * - Functions that return char* usually require you to free() the memory
 * - void means the function doesn't return a value
 */

#ifndef EDIT_H
#define EDIT_H

/*
 * editorInsertChar - Insert a single character at cursor position
 *
 * @param c: The character to insert (as ASCII integer, e.g., 'a' = 97)
 *
 * This handles inserting into the middle of a line by:
 * 1. Allocating a new larger string
 * 2. Copying characters before cursor
 * 3. Inserting the new character
 * 4. Copying characters after cursor
 * 5. Freeing the old string
 */
void editorInsertChar(int c);

/*
 * editorInsertNewline - Break line at cursor (Enter key)
 *
 * Splits the current line into two lines at cursor position.
 * If auto-indent is enabled, copies leading whitespace to new line.
 */
void editorInsertNewline(void);

/*
 * editorDelChar - Delete character before cursor (Backspace)
 *
 * If cursor is at start of line, joins with previous line.
 * Otherwise, removes one character and shifts rest of line left.
 */
void editorDelChar(void);

/*
 * compute_leading_spaces - Count indentation at start of line
 *
 * @param s: The line to examine
 * @return: Number of spaces (tabs count as indent_size spaces)
 *
 * Used for auto-indent feature.
 */
int compute_leading_spaces(const char *s);

/*
 * make_indent_string - Create whitespace string for indentation
 *
 * @param indent_spaces: How many spaces worth of indent to create
 * @return: Newly allocated string (caller must free!)
 *
 * If use_tabs is enabled, creates tabs; otherwise creates spaces.
 */
char *make_indent_string(int indent_spaces);

#endif /* EDIT_H */
