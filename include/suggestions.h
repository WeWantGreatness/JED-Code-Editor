/*
 * suggestions.h - Fuzzy matching and suggestions overlay
 */

#ifndef SUGGESTIONS_H
#define SUGGESTIONS_H

/* Fuzzy scoring - returns -1 if not a subsequence, higher score is better */
int fuzzy_score(const char *name, const char *pat);

/* Get fuzzy matches for a pattern in a directory
 * Returns allocated array of strings (caller must free with free_string_array)
 * recursive: search subdirectories
 * executable_only: filter to executable files
 * search_directories: match directory names only */
char **get_fuzzy_matches(const char *dir, const char *pat, int max, int *out_n,
                         int recursive, int executable_only, int search_directories);

/* Normalize display path - removes leading "./" */
char *normalize_display_path(const char *p);

/* Open file and jump to line */
void open_file_and_seek(const char *fname, int lineno);

/* Free array of matches */
void free_matches(char **m, int n);

/* Suggestions overlay state management */
void clear_active_suggestions(void);
void update_suggestions_from_command(void);
void render_suggestions_overlay(void);
void accept_active_suggestion(void);

/* Active suggestion state accessors (for key handling) */
int suggestions_visible(void);
int suggestions_count(void);
int suggestions_selection(void);
void suggestions_set_selection(int sel);
int suggestions_page(void);
void suggestions_set_page(int page);
int suggestions_filename_start(void);
int suggestions_page_size(void);

/* Navigation helpers */
void suggestions_nav_down(void);
void suggestions_nav_up(void);
void suggestions_nav_page_down(void);
void suggestions_nav_page_up(void);

#endif /* SUGGESTIONS_H */
