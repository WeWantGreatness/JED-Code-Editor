#ifndef FILE_BROWSER_H
#define FILE_BROWSER_H

/* File browser overlay for navigating and selecting files */

/* Show the interactive file browser overlay */
void show_file_browser(void);

/* Directory entry utilities */
int alphasort_entries(const void *a, const void *b);
char **dir_entries(const char *dir, int *out_n);
char **recursive_dir_entries(const char *dir, int *out_n);
char **collect_dir_paths(const char *base, int max_depth, int *out_n);

#endif /* FILE_BROWSER_H */
