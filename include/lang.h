#ifndef LANG_H
#define LANG_H

/* Language identification for build system */
typedef enum {
    LANG_NONE = 0,
    LANG_C,
    LANG_CPP,
    LANG_PYTHON,
    LANG_JAVA,
    LANG_CSHARP,
    LANG_JAVASCRIPT,
    LANG_GO,
    LANG_RUST,
    LANG_ZIG,
    LANG_LUA,
    LANG_BASH,
    LANG_RUBY,
    LANG_PERL,
    LANG_PHP
} Language;

/* Language definition structure */
typedef struct {
    const char *name;
    const char **extensions;
    int ext_count;
    const char **build_tools;
    int build_tool_count;
    const char **run_tools;
    int run_tool_count;
    const char *build_template;
    const char *run_template;
    int has_flags;
} LangDef;

/* Language definitions array (defined in lang.c) */
extern const LangDef lang_defs[];
extern const int lang_defs_count;

/* Detect language from filename extension */
Language detect_language(const char *filename);

/* Detect available tool from list of alternatives */
int detect_tool(const char **tools, int count, char *found_tool, int tool_len);

/* Parse flags from tool --help output */
int parse_flags_from_help(const char *tool, char ***flags_out, int *count_out);

#endif /* LANG_H */
