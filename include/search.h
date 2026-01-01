/*
 * search.h - Search and pattern matching
 */

#ifndef SEARCH_H
#define SEARCH_H

/* Run search (rg/grep) and return results formatted as "path:lineno: snippet"
 * Returns allocated array of strings (caller must free with free_string_array) */
char **run_search(const char *query, int max, int *out_n);

#endif /* SEARCH_H */
