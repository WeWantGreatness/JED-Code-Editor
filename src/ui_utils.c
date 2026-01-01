#include "ui_utils.h"

int visible_len(const char *s) {
    int v = 0;
    for (const char *p = s; *p; ) {
        if (*p == '\x1b' && p[1] == '[') {
            p += 2;
            while (*p && ((*p >= '0' && *p <= '9') || *p == ';')) p++;
            if (*p == 'm') p++;
            continue;
        }
        v++;
        p++;
    }
    return v;
}
