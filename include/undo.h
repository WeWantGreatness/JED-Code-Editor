/* undo.h - Undo/redo history management */

#ifndef UNDO_H
#define UNDO_H

/* Maximum history snapshots to keep */
#define HISTORY_LIMIT 1000

/* Edit kinds for grouping consecutive edits */
#define EDIT_KIND_NONE 0
#define EDIT_KIND_INSERT 1
#define EDIT_KIND_DELETE 2
#define EDIT_KIND_NEWLINE 3

/* Time window for grouping edits (milliseconds) */
#define EDIT_GROUP_MS 1200

/* Snapshot management */
void save_snapshot(void);

/* Batch mode - prevents per-character snapshots */
void begin_batch(void);
void end_batch(void);

/* Maybe take snapshot based on edit kind and timing */
void maybe_snapshot(int kind);

/* Undo/redo commands */
void undo_cmd(void);
void redo_cmd(void);

#endif /* UNDO_H */
