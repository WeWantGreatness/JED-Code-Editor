/* display.h - Screen rendering and display functions
 *
 * This module handles all screen rendering for the editor. It draws:
 * - The status bar (top of screen with filename, mode, position)
 * - The tab bar (if multiple files are open)
 * - Line numbers
 * - The actual text content with syntax highlighting
 * - The message bar (bottom, for status messages)
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - Terminal output uses "escape sequences" like "\x1b[H" to control cursor
 * - \x1b is the ESC character (27 in decimal, 0x1b in hex)
 * - ANSI escape codes control colors, cursor position, clearing screen
 * - void functions don't return a value
 * - void in parentheses (void) means "no parameters" in C
 */

#ifndef DISPLAY_H
#define DISPLAY_H

/*
 * editorScroll - Adjust viewport to keep cursor visible
 *
 * When the cursor moves off-screen (above or below visible area),
 * this function adjusts E.row_offset and E.col_offset so the
 * cursor is always visible. Called before every screen refresh.
 */
void editorScroll(void);

/*
 * editorRefreshScreen - Redraw the entire screen
 *
 * This is the main rendering function called in the main loop.
 * It clears the screen, draws all UI elements, and positions
 * the cursor. Uses ANSI escape codes for terminal control.
 *
 * Rendering order:
 * 1. Hide cursor (prevents flicker)
 * 2. Move cursor to top-left
 * 3. Draw status bar
 * 4. Draw tab bar (if enabled)
 * 5. Draw each visible line with line numbers
 * 6. Draw message bar
 * 7. Position cursor at edit location
 * 8. Show cursor
 */
void editorRefreshScreen(void);

#endif /* DISPLAY_H */
