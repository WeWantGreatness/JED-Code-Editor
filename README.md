# JED - Jamal's Enhanced Editor

A fast, lightweight terminal-based modal text editor written in C. Inspired by Vim's modal editing philosophy with a focus on simplicity and extensibility.

![License](https://img.shields.io/badge/license-MIT-blue.svg)
![Language](https://img.shields.io/badge/language-C99-orange.svg)
![Platform](https://img.shields.io/badge/platform-Linux-lightgrey.svg)

## Features

- **Modal Editing** - VIEW mode for navigation, EDIT mode for typing
- **Syntax Highlighting** - Support for 200+ languages
- **Fuzzy File Search** - Type `open` + pattern to find files recursively
- **Multi-Tab Support** - Work with multiple files simultaneously
- **Undo/Redo** - Full undo history with Ctrl+Z / Ctrl+R
- **System Clipboard** - X11 and Wayland clipboard integration
- **Build Integration** - Detect and run build systems (Make, CMake, etc.)
- **File Browser** - Navigate directories with `b` command
- **Auto-Indent** - Smart indentation for code
- **Configurable** - Customize via `~/.config/jed/jedrc`

## Quick Start

```bash
# Build
make

# Run
./editor_min [filename]

# Install system-wide
sudo make install
```

## Basic Usage

| Key | Action |
|-----|--------|
| `i` | Enter EDIT mode |
| `Esc` | Return to VIEW mode |
| `:` | Enter command mode |
| `j/k` | Move down/up |
| `h/l` | Move left/right |
| `:w` or `:s` | Save file |
| `:q` | Quit |
| `:open <file>` | Open file (fuzzy search) |
| `b` | Open file browser |
| `Ctrl+Z` | Undo |
| `Ctrl+R` | Redo |

Type `help` in command mode for full documentation.

## Project Structure

This is the **refactored** branch with a modular codebase:

```
jed/
├── src/                    # Source files (.c)
│   ├── editor_min.c        # Main entry point, initialization
│   ├── command.c           # Command interpreter (~1640 lines)
│   ├── display.c           # Screen rendering (~760 lines)
│   ├── keypress.c          # Keyboard handling (~760 lines)
│   ├── edit.c              # Text editing operations
│   ├── buffer.c            # Buffer management
│   ├── file.c              # File I/O
│   ├── terminal.c          # Terminal raw mode, input
│   ├── tabs.c              # Multi-tab support
│   ├── undo.c              # Undo/redo system
│   ├── clipboard.c         # System clipboard
│   ├── highlight.c         # Syntax highlighting
│   ├── suggestions.c       # Fuzzy matching
│   ├── build.c             # Build system integration
│   └── ...
├── include/                # Header files (.h)
│   ├── jed.h               # Main shared header
│   ├── command.h           # Command declarations
│   ├── display.h           # Display declarations
│   └── ...
├── keyword_highlight/      # Language keyword definitions
├── ARCHITECTURE.md         # Detailed architecture guide
├── Makefile                # Build configuration
└── README.md               # This file
```

See [ARCHITECTURE.md](ARCHITECTURE.md) for detailed documentation of each module.

## Building

### Requirements

- GCC or Clang with C99 support
- Linux (uses POSIX APIs)
- Optional: X11 or Wayland for clipboard support

### Build Options

```bash
# Standard build
make

# Debug build (for development)
make DEBUG=1

# Build with AddressSanitizer (memory checking)
make ASAN=1 DEBUG=1

# Suppress warnings during development
make SILENCE_WARNINGS=1

# Clean build
make clean && make
```

### Static Analysis

```bash
# Install cppcheck
sudo apt install cppcheck

# Run static analysis
cppcheck --enable=all -Iinclude -I. src/*.c
```

## Configuration

Create `~/.config/jed/jedrc`:

```
# Tab settings
indent_size 4
use_tabs 0

# UI options
show_tab_bar 1
```

## Contributing

1. Fork the repository
2. Create a feature branch
3. Make your changes
4. Run static analysis and tests
5. Submit a pull request

## License

MIT License - see [LICENSE](LICENSE) for details.

## Author

Jamal - [GitHub](https://github.com/yourusername)
