/* prompt.h - User input prompts (yes/no, text input, etc.)
 *
 * This module provides modal dialog functions that block until
 * the user provides input. Used for "Save as", "Open file",
 * "Are you sure?" type interactions.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - "Blocking" means the function waits (doesn't return) until done
 * - Functions returning char* allocate memory - you must free() it!
 * - NULL is a special pointer value meaning "nothing" or "error"
 * - Checking for NULL before using a pointer prevents crashes
 */

#ifndef PROMPT_H
#define PROMPT_H

/*
 * prompt_input - Ask user to type some text
 *
 * @param prompt: The message to show (e.g., "Enter filename:")
 * @return: User's input as a new string, or NULL if cancelled
 *
 * IMPORTANT: Caller must free() the returned string when done!
 *
 * Example usage:
 *   char *name = prompt_input("Enter name:");
 *   if (name) {
 *       printf("Hello, %s!\n", name);
 *       free(name);  // Don't forget this!
 *   }
 */
char *prompt_input(const char *prompt);

/*
 * prompt_yesno - Ask user a yes/no question
 *
 * @param msg: The question to ask (e.g., "Save changes?")
 * @return: 1 if user said yes, 0 if no or cancelled
 *
 * Waits for user to press 'y', 'n', Enter, or Escape.
 */
int prompt_yesno(const char *msg);

/*
 * free_string_array - Free an array of strings
 *
 * @param a: The array of strings to free
 * @param n: Number of strings in the array
 *
 * Helper function to properly free char** arrays.
 * Frees each string, then frees the array itself.
 */
void free_string_array(char **a, int n);

#endif /* PROMPT_H */
