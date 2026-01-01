/* keypress.h - Keyboard input handling
 *
 * This module processes all keyboard input for the editor.
 * It handles:
 * - Mode switching (VIEW mode vs EDIT mode)
 * - Arrow keys, Page Up/Down, Home/End navigation
 * - Text insertion in EDIT mode
 * - Command entry when ':' is pressed in VIEW mode
 * - Special key combinations (Ctrl+S for save, etc.)
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - The editor has two modes: VIEW (navigation) and EDIT (typing)
 * - Keys are read as integers, with special keys having values > 127
 * - Terminal "raw mode" means we get each keypress immediately
 *   (normally terminal waits for Enter key)
 * - Ctrl+key combinations produce values 1-26 (Ctrl+A=1, Ctrl+Z=26)
 */

#ifndef KEYPRESS_H
#define KEYPRESS_H

/*
 * editorProcessKeypress - Handle one keyboard input event
 *
 * This function is called once per iteration of the main loop.
 * It reads a key (blocking until one is available), then:
 * 1. Checks for special keys (arrows, function keys, etc.)
 * 2. Checks the current mode (VIEW or EDIT)
 * 3. Dispatches to the appropriate handler
 *
 * In VIEW mode: navigation, commands, mode switching
 * In EDIT mode: text insertion, basic editing
 *
 * Some keys work in both modes (Ctrl+Q to quit, arrows to move).
 */
void editorProcessKeypress(void);

#endif /* KEYPRESS_H */
