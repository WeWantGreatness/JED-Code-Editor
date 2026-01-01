/* buffer.h - Buffer and row management operations
 *
 * The "buffer" is the in-memory representation of the file being edited.
 * It's stored as E.rows (array of strings) and E.numrows (count).
 * This module manages adding, removing, and serializing rows.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - char** is "pointer to pointer to char" - i.e., array of strings
 * - Each row is a separate malloc'd string
 * - Serialization converts the array to one big string with newlines
 * - Always free() memory when you're done with it!
 */

#ifndef BUFFER_H
#define BUFFER_H

/*
 * editorAppendRow - Add a new line at the end of the buffer
 *
 * @param s: The text for the new line (will be copied)
 *
 * Grows E.rows array by one and copies the string.
 */
void editorAppendRow(const char *s);

/*
 * editorInsertRow - Insert a new line at a specific position
 *
 * @param at: Line number (0-indexed) where to insert
 * @param s: The text for the new line (will be copied)
 *
 * Shifts all lines from `at` onwards down by one.
 */
void editorInsertRow(int at, const char *s);

/*
 * editorFreeRows - Free all memory used by the buffer
 *
 * Called when closing a file or switching buffers.
 * Frees each row string, then the rows array itself.
 */
void editorFreeRows(void);

/*
 * serialize_buffer - Convert buffer to single string
 *
 * @return: Newly allocated string with all lines joined by newlines
 *
 * IMPORTANT: Caller must free() the returned string!
 * Used for saving files and comparing with saved_snapshot.
 */
char *serialize_buffer(void);

/*
 * load_buffer_from_string - Parse a string into buffer rows
 *
 * @param s: String with newline-separated lines
 *
 * Clears current buffer and loads new content.
 * Used when opening files or restoring from tabs.
 */
void load_buffer_from_string(const char *s);

/*
 * is_unsaved - Check if buffer has unsaved changes
 *
 * @return: 1 if there are unsaved changes, 0 if saved
 *
 * Compares current buffer against saved_snapshot.
 */
int is_unsaved(void);

#endif /* BUFFER_H */
