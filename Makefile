# For packaging we prefer /usr; allow overriding but default to /usr for deb packages
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man/man1

CC = gcc
# _GNU_SOURCE ensures prototypes for POSIX/GNU extensions (e.g., strdup, strcasestr)
# when compiling with -std=c99.

# Warning policy
# - Default is intentionally strict: "all warnings" + extra diagnostics.
# - Override if needed:
#     make WARN_LEVEL=base
#     make WARN_LEVEL=none
WARN_LEVEL ?= extra

WARNFLAGS_base  = -Wall -Wextra
WARNFLAGS_extra = -Wpedantic -Wshadow -Wformat=2 -Wundef -Wpointer-arith -Wcast-qual -Wwrite-strings \
			 -Wswitch-enum -Wvla -Wstrict-prototypes -Wmissing-prototypes -Wmissing-declarations \
			 -Wold-style-definition -Wdouble-promotion -Wnull-dereference -Wlogical-op -Wjump-misses-init

ifeq ($(WARN_LEVEL),none)
WARNFLAGS =
else ifeq ($(WARN_LEVEL),base)
WARNFLAGS = $(WARNFLAGS_base)
else
WARNFLAGS = $(WARNFLAGS_base) $(WARNFLAGS_extra)
endif

CFLAGS = -D_GNU_SOURCE -std=c99 $(WARNFLAGS) -O2 -Iinclude -I.
LDFLAGS =

# Debug-friendly build (symbols + no optimization)
ifdef DEBUG
CFLAGS := $(filter-out -O2,$(CFLAGS))
CFLAGS += -O0 -g3
endif

# AddressSanitizer build (use with DEBUG=1 for best stack traces)
ifdef ASAN
CFLAGS += -fsanitize=address -fno-omit-frame-pointer
LDFLAGS += -fsanitize=address
endif
# Suppress warnings during development builds when requested by developer.
# Add -w to silence all warnings so only errors are shown.
ifdef SILENCE_WARNINGS
CFLAGS += -w
endif
TARGET = editor_min

# Source files
SRC_DIR = src
SRC = $(SRC_DIR)/editor_min.c \
      $(SRC_DIR)/edit.c \
      $(SRC_DIR)/buffer.c \
      $(SRC_DIR)/config.c \
      $(SRC_DIR)/prompt.c \
      $(SRC_DIR)/file.c \
      $(SRC_DIR)/command.c \
      $(SRC_DIR)/display.c \
      $(SRC_DIR)/keypress.c \
      $(SRC_DIR)/undo.c \
      $(SRC_DIR)/clipboard.c \
      $(SRC_DIR)/terminal.c \
      $(SRC_DIR)/tabs.c \
      $(SRC_DIR)/output.c \
      $(SRC_DIR)/lang.c \
	$(SRC_DIR)/ui_utils.c \
	$(SRC_DIR)/picker.c \
	$(SRC_DIR)/overlays.c \
      $(SRC_DIR)/file_browser.c \
      $(SRC_DIR)/build.c \
      $(SRC_DIR)/suggestions.c \
      $(SRC_DIR)/search.c \
      $(SRC_DIR)/highlight.c \
      $(SRC_DIR)/include_classifier.c \
      keyword_highlight/generated_index.c

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $(TARGET) $(SRC)

install: $(TARGET)
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/jed"
	$(MAKE) install-man PREFIX=$(PREFIX) DESTDIR="$(DESTDIR)"

install-man:
	install -d "$(DESTDIR)$(MANDIR)"
	install -m 0644 man/jed.1 "$(DESTDIR)$(MANDIR)/jed.1"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/jed"
	rm -f "$(DESTDIR)$(MANDIR)/jed.1.gz"

clean:
	rm -f $(TARGET)

package:
	@echo "Building .deb using dpkg-buildpackage (requires debhelper/debian tools)"
	@dpkg-buildpackage -b -us -uc || (echo "dpkg-buildpackage failed; ensure build deps are installed"; exit 1)

simulate-purge:
	@tmpdir=$$(mktemp -d); \
	echo "Simulating purge in $$tmpdir"; \
	mkdir -p $$tmpdir/var/lib/jed $$tmpdir/var/log/jed; \
	touch $$tmpdir/var/lib/jed/foo $$tmpdir/var/log/jed/log; \
	ls -la $$tmpdir/var || true; \
	JED_TEST_ROOT=$$tmpdir debian/postrm purge; \
	echo "After purge:"; ls -la $$tmpdir/var || true; \
	rm -rf $$tmpdir; \


.PHONY: all install install-man uninstall clean
