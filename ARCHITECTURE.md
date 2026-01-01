# JED Editor - Architecture Guide

This document describes the modular structure of the JED editor codebase. Use this as a reference when adding features or debugging.

---

## C Primer for New Developers

If you're new to C, here are the key concepts used throughout this codebase:

### Memory Management
```c
// malloc() allocates memory - YOU must free() it later!
char *str = malloc(100);  // Allocate 100 bytes
// ... use str ...
free(str);                // Don't forget this!

// Common pattern: function returns malloc'd memory
char *result = some_function();
if (result) {             // Always check for NULL!
    printf("%s\n", result);
    free(result);         // Caller's responsibility
}
```

### Pointers
```c
int x = 42;
int *ptr = &x;      // ptr "points to" x (stores x's address)
*ptr = 100;         // Dereference: changes x to 100

char *str = "hello";  // Pointer to first character
char **arr;           // Pointer to pointer = array of strings
```

### The Global Editor State
```c
struct Editor E;    // Global variable holding all editor state
E.cx, E.cy          // Cursor position
E.numrows           // Number of lines in buffer
E.rows              // Array of line strings (char**)
E.filename          // Current file path
E.mode              // VIEW or EDIT mode
```

### Header Files (.h) vs Source Files (.c)
- **Header files**: Declare what functions exist (like a menu)
- **Source files**: Define what functions do (the actual code)
- `#include "header.h"` copies the header into your .c file
- This lets multiple .c files share the same declarations

### Common Patterns in This Codebase
```c
// Error checking
if (!ptr) return;           // If ptr is NULL, exit function

// String operations
strlen(s)                   // Get length of string
strcmp(a, b)                // Compare strings (0 = equal)
strcpy(dst, src)            // Copy string
strdup(s)                   // Duplicate string (malloc'd!)

// Terminal escape codes
"\x1b[H"                    // Move cursor to top-left
"\x1b[2J"                   // Clear screen
"\x1b[31m"                  // Red text
"\x1b[0m"                   // Reset colors
```

---

## Directory Structure

```
jed/
├── include/           # Header files (.h)
├── src/               # Source files (.c)
├── keyword_highlight/ # Language keyword definitions (auto-generated)
├── config/            # Runtime configuration (created at runtime)
├── man/               # Man page documentation
└── debian/            # Debian packaging files
```

---

## Module Reference

### Core / Main

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/editor_min.c` | ~470 | Main entry point, initialization, main loop | Startup behavior, initialization order |
| `src/command.c` | ~1,640 | Command interpreter, execute_command, command helpers | Adding new commands, changing command syntax |
| `src/display.c` | ~760 | Screen rendering, status bar, tab bar, line display | Display changes, UI rendering |
| `src/keypress.c` | ~760 | Keyboard input handling, mode switching, key dispatch | Adding keybindings, mode handling |
| `include/command.h` | - | Command execution declarations | - |
| `include/display.h` | - | Display function declarations | - |
| `include/keypress.h` | - | Keypress handling declarations | - |

### Terminal & Input

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/terminal.c` | 260 | Raw mode, keyboard input (`readKey`), signal handlers, window resize | Changing key handling, adding new key sequences |
| `include/terminal.h` | - | Terminal function declarations | - |

### Text Operations

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/edit.c` | 180 | Character insert/delete, newline with auto-indent | Adding editing commands, changing indent behavior |
| `src/buffer.c` | 105 | Buffer/row management, serialization | Adding buffer operations, changing row storage |
| `src/undo.c` | 176 | Undo/redo history stack | Changing undo granularity, adding undo metadata |
| `src/clipboard.c` | 570 | System clipboard integration (X11/Wayland), internal clipboard | Adding new clipboard formats, fixing platform issues |
| `include/edit.h` | - | Text editing function declarations | - |
| `include/buffer.h` | - | Buffer management function declarations | - |
| `include/undo.h` | - | Undo function declarations | - |
| `include/clipboard.h` | - | Clipboard function declarations | - |

### Configuration & Prompts

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/config.c` | 65 | Configuration file loading, `JedConfig` structure | Adding config options, changing defaults |
| `src/prompt.c` | 60 | User input prompts (yes/no, text input) | Adding new prompt types |
| `include/config.h` | - | Configuration structure and function declarations | - |
| `include/prompt.h` | - | Prompt function declarations | - |

### File I/O

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/file.c` | 130 | File save/open operations, swap file management | Adding file operations, changing save behavior |
| `include/file.h` | - | File I/O function declarations | - |

### UI Components

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/tabs.c` | 218 | Multi-file tab management, tab switching | Adding tab features (pinning, grouping) |
| `src/output.c` | 254 | Build output pane, error parsing, log display | Adding output filters, changing display format |
| `src/file_browser.c` | 416 | File browser overlay, directory navigation | Adding file operations, changing browser UI |
| `include/tabs.h` | - | Tab function declarations | - |
| `include/output.h` | - | Output pane function declarations | - |
| `include/file_browser.h` | - | File browser function declarations | - |

### Build System

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/build.c` | 828 | Build system detection, compiler probing, interactive setup, run commands | Adding new build systems, languages, compiler options |
| `src/lang.c` | 103 | Language definitions, tool detection, templates | Adding new language support |
| `include/build.h` | - | Build system types and function declarations | - |
| `include/lang.h` | - | Language definitions and detection functions | - |

### Syntax Highlighting

| File | Lines | Purpose | When to modify |
|------|-------|---------|----------------|
| `src/highlight.c` | 490 | Syntax highlighting engine, keyword matching | Adding highlighting features, changing colors |
| `src/include_classifier.c` | 722 | C/C++ include analysis and classification | Improving include detection |
| `keyword_highlight/` | - | Auto-generated keyword files per language | Run generator scripts to update |
| `include/highlight.h` | - | Highlight function declarations | - |
| `include/include_classifier.h` | - | Include classifier declarations | - |

### Shared Header

| File | Purpose |
|------|---------|
| `include/jed.h` | Main shared header - includes all modules, defines `struct Editor`, declares shared functions |

---

## Key Data Structures

### `struct Editor E` (defined in `jed.h`)

The global editor state. Key fields:

| Field | Type | Purpose |
|-------|------|---------|
| `cx`, `cy` | int | Cursor position (column, row) |
| `numrows` | int | Number of lines in buffer |
| `rows` | char** | Array of line strings |
| `filename` | char* | Current file path |
| `mode` | EditorMode | VIEW or EDIT mode |
| `command_buf` | char[256] | Current command input |
| `output_visible` | int | Whether output pane is shown |
| `msg` | char[4096] | Status message |

### `struct Tab` (defined in `tabs.h`)

Per-tab state for multi-file editing.

### `BuildConfig` (defined in `build.h`)

Build configuration with build/run commands.

---

## Adding a New Feature

### New Overlay/Popup
1. Add rendering function to `src/editor_min.c` (near `draw_help_page`, `draw_welcome_overlay`)
2. Add visibility flag to `struct Editor` in `include/jed.h`
3. Handle in `editorRefreshScreen()`

### New Command
1. Add case in `execute_command()` in `src/command.c`
2. Document in help (update `draw_help_page`)

### New Language Support
1. Add language definition in `src/lang.c` (`lang_defs` array)
2. Generate keywords in `keyword_highlight/`
3. Add file extension mapping in `set_language_from_filename()`

### New Build System
1. Add enum value in `include/build.h` (`BuildSystem`)
2. Add detection in `detect_build_system()` in `src/build.c`
3. Add command generation logic in `handle_build_run()`

---

## Build Commands

```bash
# Standard build
make

# Build with warnings suppressed (development)
SILENCE_WARNINGS=1 make

# Clean build
make clean && make

# Install
sudo make install
```

---

## Extracted Modules Summary

The following modules have been extracted from the original monolithic `editor_min.c`:

| Module | Lines | Contents |
|--------|-------|----------|
| `edit.c` | ~180 | Character/line editing operations |
| `buffer.c` | ~110 | Buffer/row management and serialization |
| `config.c` | ~65 | Configuration loading |
| `prompt.c` | ~55 | User input prompts |
| `file.c` | ~140 | File save/open operations |
| `command.c` | ~1,640 | Command interpreter and helpers |
| `display.c` | ~760 | Screen rendering and display |
| `keypress.c` | ~760 | Keyboard input handling |

The remaining `editor_min.c` (~470 lines) contains only:
- Main entry point and initialization
- Signal handlers
- Helper function declarations
- Main loop

---

## Dependencies Between Modules

```
jed.h (shared header)
  ├── terminal.h   (no deps)
  ├── undo.h       (no deps)
  ├── tabs.h       (needs undo.h)
  ├── output.h     (no deps)
  ├── lang.h       (no deps)
  ├── build.h      (needs lang.h)
  ├── clipboard.h  (needs terminal.h)
  ├── file_browser.h (needs jed.h functions)
  ├── edit.h       (needs undo.h)
  ├── buffer.h     (no deps)
  ├── config.h     (no deps)
  ├── prompt.h     (needs terminal.h)
  ├── file.h       (needs buffer.h, tabs.h)
  ├── command.h    (needs most modules)
  ├── display.h    (needs tabs, output, file_browser)
  └── keypress.h   (needs most modules)
```

Most modules depend on `jed.h` for access to `struct Editor E` and shared utility functions.
