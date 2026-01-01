/*
 * lang.c - Language definitions for jed build system
 * 
 * Provides language detection and tool discovery for multi-language builds.
 */

#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "lang.h"

/* Language definitions table */
const LangDef lang_defs[] = {
    { "C", (const char*[]){"c"}, 1, (const char*[]){"gcc", "clang", "cc"}, 3, NULL, 0, "%s %s -o %s %s", "./%s", 1 },
    { "C++", (const char*[]){"cpp", "cc", "cxx"}, 3, (const char*[]){"g++", "clang++", "c++"}, 3, NULL, 0, "%s %s -o %s %s", "./%s", 1 },
    { "Python", (const char*[]){"py"}, 1, NULL, 0, (const char*[]){"python3", "python"}, 2, "", "python3 %s", 0 },
    { "Java", (const char*[]){"java"}, 1, (const char*[]){"javac"}, 1, (const char*[]){"java"}, 1, "javac %s", "java %s", 1 },
    { "C#", (const char*[]){"cs"}, 1, (const char*[]){"mcs"}, 1, (const char*[]){"mono"}, 1, "mcs %s -out:%s", "mono %s", 1 },
    { "JavaScript", (const char*[]){"js"}, 1, NULL, 0, (const char*[]){"node"}, 1, "", "node %s", 0 },
    { "Go", (const char*[]){"go"}, 1, (const char*[]){"go"}, 1, NULL, 0, "go build %s -o %s %s", "./%s", 1 },
    { "Rust", (const char*[]){"rs"}, 1, (const char*[]){"rustc"}, 1, NULL, 0, "rustc %s -o %s %s", "./%s", 1 },
    { "Zig", (const char*[]){"zig"}, 1, (const char*[]){"zig"}, 1, NULL, 0, "zig build-exe %s -femit-bin=%s", "./%s", 1 },
    { "Lua", (const char*[]){"lua"}, 1, NULL, 0, (const char*[]){"lua"}, 1, "", "lua %s", 0 },
    { "Bash", (const char*[]){"sh"}, 1, NULL, 0, (const char*[]){"bash"}, 1, "", "bash %s", 0 },
    { "Ruby", (const char*[]){"rb"}, 1, NULL, 0, (const char*[]){"ruby"}, 1, "", "ruby %s", 0 },
    { "Perl", (const char*[]){"pl"}, 1, NULL, 0, (const char*[]){"perl"}, 1, "", "perl %s", 0 },
    { "PHP", (const char*[]){"php"}, 1, NULL, 0, (const char*[]){"php"}, 1, "", "php %s", 0 }
};

const int lang_defs_count = sizeof(lang_defs) / sizeof(lang_defs[0]);

Language detect_language(const char *filename) {
    if (!filename) return LANG_NONE;
    const char *ext = strrchr(filename, '.');
    if (!ext) return LANG_NONE;
    ext++; /* skip '.' */
    for (int i = 0; i < lang_defs_count; i++) {
        for (int j = 0; j < lang_defs[i].ext_count; j++) {
            if (strcmp(ext, lang_defs[i].extensions[j]) == 0) return (Language)(i + 1);
        }
    }
    return LANG_NONE;
}

int detect_tool(const char **tools, int count, char *found_tool, int tool_len) {
    for (int i = 0; i < count; i++) {
        char cmd[512]; snprintf(cmd, sizeof(cmd), "which %s >/dev/null 2>&1", tools[i]);
        if (system(cmd) == 0) {
            strncpy(found_tool, tools[i], tool_len - 1);
            found_tool[tool_len - 1] = '\0';
            return 1;
        }
    }
    return 0;
}

int parse_flags_from_help(const char *tool, char ***flags_out, int *count_out) {
    *flags_out = NULL;
    *count_out = 0;
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "%s --help 2>&1 | head -50", tool);
    FILE *fp = popen(cmd, "r");
    if (!fp) return 0;
    char line[1024];
    while (fgets(line, sizeof(line), fp) && *count_out < 50) {
        char *p = line;
        while (*p) {
            if (*p == '-' && (isalnum(p[1]) || p[1] == '-')) {
                char flag[64] = {0};
                int i = 0;
                while (*p && !isspace(*p) && *p != ',' && *p != '|' && i < 63) {
                    flag[i++] = *p++;
                }
                flag[i] = '\0';
                if (strlen(flag) > 1) {
                    int have = 0;
                    for (int j = 0; j < *count_out; j++) {
                        if (strcmp((*flags_out)[j], flag) == 0) {
                            have = 1;
                            break;
                        }
                    }
                    if (!have) {
                        char **n = realloc(*flags_out, sizeof(char*) * (*count_out + 1));
                        if (n) {
                            *flags_out = n;
                            (*flags_out)[*count_out] = strdup(flag);
                            (*count_out)++;
                        }
                    }
                }
            } else {
                p++;
            }
        }
    }
    pclose(fp);
    return *count_out > 0;
}
