/* file.h - File operations (save, open, etc.)
 *
 * This module handles reading and writing files to/from disk.
 * It also manages the "saved snapshot" which tracks if there
 * are unsaved changes.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - File I/O uses fopen(), fread(), fwrite(), fclose()
 * - Always check if fopen() returned NULL (file might not exist)
 * - Files are opened in modes: "r" (read), "w" (write), "a" (append)
 * - Remember to fclose() files to flush writes to disk!
 */

#ifndef FILE_H
#define FILE_H

/*
 * save_to_file - Write buffer contents to a file
 *
 * @param fname: Filename to save to, or NULL to use current filename
 *
 * Steps:
 * 1. Serialize buffer to single string
 * 2. Open file for writing (creates or overwrites)
 * 3. Write string to file
 * 4. Close file
 * 5. Update saved_snapshot so we know file is "clean"
 *
 * Shows error message if save fails.
 */
void save_to_file(const char *fname);

/*
 * open_file_in_current_window_no_push - Open file replacing current buffer
 *
 * @param fname: Path to the file to open
 *
 * Loads the file into the current editing buffer.
 * If file doesn't exist, asks user if they want to create it.
 * Does NOT save current buffer to a tab first.
 */
void open_file_in_current_window_no_push(const char *fname);

/*
 * open_file_in_new_tab - Open file in a new tab
 *
 * @param fname: Path to the file to open
 *
 * Creates a new tab, loads the file content into it,
 * and switches to that tab. Current file stays in its tab.
 */
void open_file_in_new_tab(const char *fname);

#endif /* FILE_H */
