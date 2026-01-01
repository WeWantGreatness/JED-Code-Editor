/*
 * build.h - Build system detection and execution
 */

#ifndef BUILD_H
#define BUILD_H

#include <time.h>

/* Build system types */
typedef enum { BS_NONE=0, BS_MAKE=1, BS_CMAKE=2, BS_CARGO=3 } BuildSystem;

/* Per-project build configuration */
typedef struct {
    char buildfile[256];
    char build_cmd[2048];
    char run_cmd[2048];
    time_t saved_at;
} BuildConfig;

/* Build system detection */
BuildSystem detect_build_system(char *outpath, int outpath_len);
char **get_make_targets(int *out_n);

/* Build configuration persistence */
int load_build_config(BuildConfig *cfg);
int save_build_config(const BuildConfig *cfg);

/* Compiler detection and probing */
void detect_compiler(int is_cxx, char *out, int outlen);
int probe_flag_supported(const char *compiler, int is_cxx, const char *flag);
char **detect_supported_standards(const char *compiler, int is_cxx, int *out_n);

/* Interactive setup */
int interactive_setup(BuildConfig *outcfg);

/* Build/run handlers */
void handle_build_run(int do_run_after);
void handle_run_only(int allow_interactive, const char *arg);

/* Utility */
int find_in_path(const char *name, char *out, int outlen);
int tool_available(const char *tool);
int run_interactive(const char *fname);

#endif /* BUILD_H */
