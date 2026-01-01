#ifndef PICKER_H
#define PICKER_H

/* Blocking picker overlays used by build/setup flows. */

/* Returns selected index or -1 if cancelled. */
int pick_from_matches(const char *const *matches, int n);

/* Multi-select picker.
 * - out_flags is an array of length n.
 * - Returns count of selected items, or -1 if cancelled.
 */
int pick_multi_from_matches_with_desc(const char *const *labels, const char *const *descs, int n, int *out_flags);

#endif /* PICKER_H */
