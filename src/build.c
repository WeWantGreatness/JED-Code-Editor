/*
 * build.c - Build system detection and execution
 */

#define _DEFAULT_SOURCE
#include "jed.h"
#include "build.h"
#include "lang.h"
#include <errno.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

/* External editor state */
extern struct Editor E;

/* detect available build system in CWD */
BuildSystem detect_build_system(char *outpath, int outpath_len) {
    char cwd[512]; getcwd(cwd, sizeof(cwd));
    (void)cwd;
    if (access("Makefile", F_OK) == 0) { if (outpath) strncpy(outpath, "Makefile", outpath_len); return BS_MAKE; }
    if (access("CMakeLists.txt", F_OK) == 0) { if (outpath) strncpy(outpath, "CMakeLists.txt", outpath_len); return BS_CMAKE; }
    if (access("Cargo.toml", F_OK) == 0) { if (outpath) strncpy(outpath, "Cargo.toml", outpath_len); return BS_CARGO; }
    return BS_NONE;
}

/* parse Makefile for simple targets: lines of form "name:" */
char **get_make_targets(int *out_n) {
    *out_n = 0; FILE *f = fopen("Makefile", "r"); if (!f) return NULL;
    char line[512]; char **arr = NULL; int cnt = 0;
    while (fgets(line, sizeof(line), f)) {
        int i = 0; while (line[i] == ' ' || line[i] == '\t') i++;
        char *c = strchr(&line[i], ':'); if (!c) continue;
        int len = (int)(c - &line[i]); if (len <= 0 || len > 128) continue;
        int ok = 1; for (int j = 0; j < len; j++) { char ch = line[i+j]; if (!(isalnum((unsigned char)ch) || ch=='_' || ch=='.' || ch=='-' )) { ok = 0; break; } }
        if (!ok) continue;
        char tmp[256]; int sl = len < (int)sizeof(tmp)-1 ? len : (int)sizeof(tmp)-1; memcpy(tmp, &line[i], sl); tmp[sl] = '\0';
        if (strcmp(tmp, ".PHONY") == 0) continue;
        char **nar = realloc(arr, sizeof(char*) * (cnt + 1)); if (!nar) break; arr = nar; arr[cnt++] = strdup(tmp);
        if (cnt >= 200) break;
    }
    fclose(f);
    *out_n = cnt; return arr;
}

/* helper: extract a JSON string value for a simple flat JSON file */
static int json_get_str(const char *buf, const char *key, char *out, int outlen) {
    if (!buf || !key || !out) return 0;
    char *p = strstr(buf, key);
    if (!p) return 0;
    p = strchr(p, ':');
    if (!p) return 0;
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != '"') return 0;
    p++;
    int i = 0;
    while (*p && *p != '"' && i < outlen - 1) {
        if (*p == '\\' && *(p+1)) { p++; out[i++] = *p++; }
        else out[i++] = *p++;
    }
    out[i] = '\0';
    return 1;
}

int load_build_config(BuildConfig *cfg) {
    if (!cfg) return 0;
    FILE *f = fopen("config/build.json", "r"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return 0; }
    fread(buf, 1, sz, f); buf[sz] = '\0'; fclose(f);
    memset(cfg, 0, sizeof(*cfg));
    json_get_str(buf, "\"buildfile\"", cfg->buildfile, sizeof(cfg->buildfile));
    json_get_str(buf, "\"build_cmd\"", cfg->build_cmd, sizeof(cfg->build_cmd));
    json_get_str(buf, "\"run_cmd\"", cfg->run_cmd, sizeof(cfg->run_cmd));
    struct stat st; if (stat("config/build.json", &st) == 0) cfg->saved_at = st.st_mtime; else cfg->saved_at = time(NULL);
    free(buf);
    return 1;
}

int save_build_config(const BuildConfig *cfg) {
    if (!cfg) return 0;
    mkdir("config", 0755);
    FILE *f = fopen("config/build.json", "w"); if (!f) return 0;
    fprintf(f, "{\n");
    fprintf(f, "  \"buildfile\": \"%s\",\n", cfg->buildfile[0] ? cfg->buildfile : "");
    fprintf(f, "  \"build_cmd\": \"%s\",\n", cfg->build_cmd[0] ? cfg->build_cmd : "");
    fprintf(f, "  \"run_cmd\": \"%s\",\n", cfg->run_cmd[0] ? cfg->run_cmd : "");
    fprintf(f, "  \"saved_at\": %ld\n", (long)time(NULL));
    fprintf(f, "}\n");
    fclose(f);
    return 1;
}

/* helper: find an executable by name in $PATH */
int find_in_path(const char *name, char *out, int outlen) {
    if (!name || !out) return 0;
    char *path = getenv("PATH"); if (!path) return 0;
    char *p = strdup(path);
    char *tok = strtok(p, ":");
    while (tok) {
        char fnbuf[512]; int n = snprintf(fnbuf, sizeof(fnbuf), "%s/%s", tok, name);
        if (n > 0 && n < (int)sizeof(fnbuf)) {
            if (access(fnbuf, X_OK) == 0) { strncpy(out, fnbuf, outlen-1); out[outlen-1] = '\0'; free(p); return 1; }
        }
        tok = strtok(NULL, ":");
    }
    free(p);
    return 0;
}

/* detect default compiler name/path for C or C++ */
void detect_compiler(int is_cxx, char *out, int outlen) {
    if (!out || outlen <= 0) return;
    out[0] = '\0';
    const char *env = getenv(is_cxx ? "CXX" : "CC");
    if (env && env[0]) {
        if (strchr(env, '/')) { if (access(env, X_OK) == 0) { strncpy(out, env, outlen-1); out[outlen-1] = '\0'; return; } }
        else {
            char full[512]; if (find_in_path(env, full, sizeof(full))) { strncpy(out, env, outlen-1); out[outlen-1] = '\0'; return; }
        }
    }
    const char *cands[] = { is_cxx ? "c++" : "cc", is_cxx ? "g++" : "gcc", is_cxx ? "clang++" : "clang", NULL };
    for (int i = 0; cands[i]; i++) {
        char full[512]; if (find_in_path(cands[i], full, sizeof(full))) { strncpy(out, cands[i], outlen-1); out[outlen-1] = '\0'; return; }
    }
    strncpy(out, is_cxx ? "c++" : "cc", outlen-1); out[outlen-1] = '\0';
}

/* Probe whether the given compiler accepts a specific -std option */
static int probe_compile_check(const char *compiler, int is_cxx, const char *stdname) {
    if (!compiler || !stdname) return 0;
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "printf 'int main() { return 0; }' | %s -x %s - -std=%s -fsyntax-only -o /dev/null 2>/dev/null", compiler, is_cxx ? "c++" : "c", stdname);
    int st = system(cmd);
    return (st == 0);
}

/* Probe whether the given compiler accepts an arbitrary flag */
int probe_flag_supported(const char *compiler, int is_cxx, const char *flag) {
    if (!compiler || !flag) return 0;
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "printf 'int main() { return 0; }' | %s -x %s - %s -o /dev/null 2>/dev/null", compiler, is_cxx ? "c++" : "c", flag);
    int st = system(cmd);
    return (st == 0);
}

/* Detect supported -std options */
char **detect_supported_standards(const char *compiler, int is_cxx, int *out_n) {
    *out_n = 0; if (!compiler) return NULL;
    const char *c_stds[] = {"c89","c99","c11","c17","c2x", NULL};
    const char *cpp_stds[] = {"c++98","c++03","c++11","c++14","c++17","c++20","c++23", NULL};
    const char **cand = is_cxx ? cpp_stds : c_stds;
    char **res = NULL; int cnt = 0;
    for (int i = 0; cand[i]; i++) {
        if (probe_compile_check(compiler, is_cxx, cand[i])) {
            char *s = strdup(cand[i]); if (!s) continue;
            char **n = realloc(res, sizeof(char*) * (cnt + 1)); if (!n) { free(s); break; }
            res = n; res[cnt++] = s;
        }
    }
    *out_n = cnt; return res;
}

/* check if a tool is available in PATH */
int tool_available(const char *tool) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "command -v %s > /dev/null 2>&1", tool);
    return system(cmd) == 0;
}

/* run an executable directly (for 'run' command, skips build detection) */
int run_interactive(const char *fname) {
    char cmd[4096];
    const char *ext = strrchr(fname, '.');
    char base[512];
    strncpy(base, fname, sizeof(base)-1);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    char *slash = strrchr(base, '/');
    char *bname = slash ? slash + 1 : base;
    char exe[2048];
    snprintf(exe, sizeof(exe), "./%s", bname);
    if (ext) {
        if (strcmp(ext, ".py") == 0) {
            snprintf(cmd, sizeof(cmd), "python3 '%s'", fname);
        } else if (strcmp(ext, ".sh") == 0) {
            snprintf(cmd, sizeof(cmd), "bash '%s'", fname);
        } else if (strcmp(ext, ".pl") == 0) {
            snprintf(cmd, sizeof(cmd), "perl '%s'", fname);
        } else if (strcmp(ext, ".rb") == 0) {
            snprintf(cmd, sizeof(cmd), "ruby '%s'", fname);
        } else if (strcmp(ext, ".js") == 0) {
            snprintf(cmd, sizeof(cmd), "node '%s'", fname);
        } else if (strcmp(ext, ".java") == 0) {
            char classfile[2048];
            snprintf(classfile, sizeof(classfile), "%s.class", bname);
            struct stat st_src, st_class;
            int need_compile = 1;
            if (stat(fname, &st_src) == 0 && stat(classfile, &st_class) == 0) {
                if (st_class.st_mtime >= st_src.st_mtime) need_compile = 0;
            }
            if (need_compile) {
                if (!tool_available("javac")) {
                    char msg[2048];
                    snprintf(msg, sizeof(msg), "Tool not found. Install javac or enter manually?");
                    if (prompt_yesno(msg)) {
                        snprintf(E.msg, sizeof(E.msg), "Install javac first");
                        E.msg_time = time(NULL);
                        return -1;
                    } else {
                        char *manual = prompt_input("Enter compile command (e.g., javac file.java): ");
                        if (manual && manual[0]) {
                            char runcmd[4096];
                            snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", manual);
                            int rc = execute_command(runcmd);
                            free(manual);
                            if (rc != 0) return rc;
                        } else {
                            if (manual) free(manual);
                            return -1;
                        }
                    }
                } else {
                    char compile_cmd[1024];
                    snprintf(compile_cmd, sizeof(compile_cmd), "PATH=\"$PATH\" javac '%s'", fname);
                    char runcmd[4096];
                    snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", compile_cmd);
                    int compile_exit = execute_command(runcmd);
                    if (compile_exit != 0) {
                        return compile_exit;
                    }
                }
            }
            snprintf(cmd, sizeof(cmd), "java %s", bname);
        } else if (strcmp(ext, ".rs") == 0) {
            struct stat st_src, st_exe;
            int need_compile = 1;
            if (stat(fname, &st_src) == 0 && stat(exe, &st_exe) == 0) {
                if (st_exe.st_mtime >= st_src.st_mtime) need_compile = 0;
            }
            if (need_compile) {
                if (!tool_available("rustc")) {
                    char msg[2048];
                    snprintf(msg, sizeof(msg), "Tool not found. Install rustc or enter manually?");
                    if (prompt_yesno(msg)) {
                        snprintf(E.msg, sizeof(E.msg), "Install rustc first");
                        E.msg_time = time(NULL);
                        return -1;
                    } else {
                        char *manual = prompt_input("Enter compile command (e.g., rustc file.rs -o exe): ");
                        if (manual && manual[0]) {
                            char runcmd[4096];
                            snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", manual);
                            int rc = execute_command(runcmd);
                            free(manual);
                            if (rc != 0) return rc;
                        } else {
                            if (manual) free(manual);
                            return -1;
                        }
                    }
                } else {
                    char compile_cmd[1024];
                    snprintf(compile_cmd, sizeof(compile_cmd), "PATH=\"$PATH\" rustc '%s' -o '%s'", fname, bname);
                    char runcmd[4096];
                    snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", compile_cmd);
                    int compile_exit = execute_command(runcmd);
                    if (compile_exit != 0) {
                        return compile_exit;
                    }
                }
            }
            snprintf(cmd, sizeof(cmd), "'%s'", exe);
        } else if (strcmp(ext, ".c") == 0) {
            struct stat st_src, st_exe;
            int need_compile = 1;
            if (stat(fname, &st_src) == 0 && stat(exe, &st_exe) == 0) {
                if (st_exe.st_mtime >= st_src.st_mtime) need_compile = 0;
            }
            if (need_compile) {
                if (!tool_available("gcc")) {
                    char msg[2048];
                    snprintf(msg, sizeof(msg), "Tool not found. Install gcc or enter manually?");
                    if (prompt_yesno(msg)) {
                        snprintf(E.msg, sizeof(E.msg), "Install gcc first");
                        E.msg_time = time(NULL);
                        return -1;
                    } else {
                        char *manual = prompt_input("Enter compile command (e.g., gcc file.c -o exe): ");
                        if (manual && manual[0]) {
                            char runcmd[4096];
                            snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", manual);
                            int rc = execute_command(runcmd);
                            free(manual);
                            if (rc != 0) return rc;
                        } else {
                            if (manual) free(manual);
                            return -1;
                        }
                    }
                } else {
                    char compile_cmd[1024];
                    snprintf(compile_cmd, sizeof(compile_cmd), "PATH=\"$PATH\" gcc '%s' -o '%s'", fname, bname);
                    char runcmd[4096];
                    snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", compile_cmd);
                    int compile_exit = execute_command(runcmd);
                    if (compile_exit != 0) {
                        return compile_exit;
                    }
                }
            }
            snprintf(cmd, sizeof(cmd), "'%s'", exe);
        } else if (strcmp(ext, ".cpp") == 0 || strcmp(ext, ".cc") == 0 || strcmp(ext, ".cxx") == 0) {
            struct stat st_src, st_exe;
            int need_compile = 1;
            if (stat(fname, &st_src) == 0 && stat(exe, &st_exe) == 0) {
                if (st_exe.st_mtime >= st_src.st_mtime) need_compile = 0;
            }
            if (need_compile) {
                if (!tool_available("g++")) {
                    char msg[2048];
                    snprintf(msg, sizeof(msg), "Tool not found. Install g++ or enter manually?");
                    if (prompt_yesno(msg)) {
                        snprintf(E.msg, sizeof(E.msg), "Install g++ first");
                        E.msg_time = time(NULL);
                        return -1;
                    } else {
                        char *manual = prompt_input("Enter compile command (e.g., g++ file.cpp -o exe): ");
                        if (manual && manual[0]) {
                            char runcmd[4096];
                            snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", manual);
                            int rc = execute_command(runcmd);
                            free(manual);
                            if (rc != 0) return rc;
                        } else {
                            if (manual) free(manual);
                            return -1;
                        }
                    }
                } else {
                    char compile_cmd[1024];
                    snprintf(compile_cmd, sizeof(compile_cmd), "PATH=\"$PATH\" g++ '%s' -o '%s'", fname, bname);
                    char runcmd[4096];
                    snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", compile_cmd);
                    int compile_exit = execute_command(runcmd);
                    if (compile_exit != 0) {
                        return compile_exit;
                    }
                }
            }
            snprintf(cmd, sizeof(cmd), "'%s'", exe);
        } else {
            snprintf(cmd, sizeof(cmd), "'%s'", exe);
        }
    } else {
        snprintf(cmd, sizeof(cmd), "'%s'", exe);
    }
    char runcmd[8192];
    snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", cmd);
    return execute_command(runcmd);
}

/* interactive setup for projects without a detected build system */
int interactive_setup(BuildConfig *outcfg) {
    if (!outcfg) return 0;
    char **cands = NULL; int nc = 0;
    DIR *d = opendir("."); if (!d) { snprintf(E.msg, sizeof(E.msg), "Cannot open cwd: %s", strerror(errno)); E.msg_time = time(NULL); return 0; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        struct stat st; if (stat(de->d_name, &st) != 0) continue;
        if (!S_ISREG(st.st_mode)) continue;
        const char *ext = strrchr(de->d_name, '.');
        if (!ext) continue;
        if (strcmp(ext, ".c") == 0 || strcmp(ext, ".cpp") == 0 || strcmp(ext, ".rs") == 0 || strcmp(ext, ".go") == 0 || strcmp(ext, ".py") == 0 || strcmp(ext, ".java") == 0 || strcmp(ext, ".js") == 0) {
            char **n = realloc(cands, sizeof(char*) * (nc + 1)); if (!n) continue; cands = n; cands[nc++] = strdup(de->d_name);
        }
    }
    closedir(d);
    if (nc == 0) { snprintf(E.msg, sizeof(E.msg), "No candidate source files found"); E.msg_time = time(NULL); return 0; }
    int idx = pick_from_matches((const char *const *)cands, nc);
    if (idx < 0) { free_string_array(cands, nc); return 0; }
    char *src = strdup(cands[idx]); free_string_array(cands, nc);
    memset(outcfg, 0, sizeof(*outcfg)); strncpy(outcfg->buildfile, src, sizeof(outcfg->buildfile)-1);
    int lang = detect_language(src);
    char exe_default[128]; snprintf(exe_default, sizeof(exe_default), "%s", src);
    char *dotx = strrchr(exe_default, '.'); if (dotx) *dotx = '\0';
    char exe_name[256]; exe_name[0] = '\0';
    if (lang == LANG_NONE) {
        char *b = prompt_input("Enter build command (empty to skip): "); if (b) { strncpy(outcfg->build_cmd, b, sizeof(outcfg->build_cmd)-1); free(b); }
        char *r = prompt_input("Enter run command (empty to skip): "); if (r) { strncpy(outcfg->run_cmd, r, sizeof(outcfg->run_cmd)-1); free(r); }
    } else {
        const LangDef *ld = &lang_defs[lang - 1];
        if (lang == LANG_C || lang == LANG_CPP) {
        int is_cxx = (lang == LANG_CPP);
        char compiler_name[256] = {0}; detect_compiler(is_cxx, compiler_name, sizeof(compiler_name));
        char probe_msg[512]; snprintf(probe_msg, sizeof(probe_msg), "Use detected compiler %s?", compiler_name);
        if (!prompt_yesno(probe_msg)) {
            char *in = prompt_input("Enter compiler (name or path): "); if (!in) { free(src); return 0; } strncpy(compiler_name, in, sizeof(compiler_name)-1); free(in);
        }
        int std_n = 0; char **stds = detect_supported_standards(compiler_name, is_cxx, &std_n);
        int std_idx = -1;
        if (std_n > 0) {
            std_idx = pick_from_matches((const char *const *)stds, std_n);
            if (std_idx < 0) { for (int ii=0; ii<std_n; ii++) free(stds[ii]); free(stds); free(src); return 0; }
        } else {
            const char *defaults[] = { is_cxx ? "c++17" : "c99", is_cxx ? "c++20" : "c11", is_cxx ? "c++23" : "c2x", NULL };
            int di = 0; while (defaults[di]) di++;
            char **dlist = malloc(sizeof(char*) * di);
            for (int i = 0; i < di; i++) dlist[i] = strdup(defaults[i]);
            std_idx = pick_from_matches((const char *const *)dlist, di);
            if (std_idx < 0) { for (int i = 0; i < di; i++) free(dlist[i]); free(dlist); free(src); return 0; }
            stds = dlist; std_n = di;
        }
        const char *chosen_std = stds[std_idx];
        const char *warn_opts[] = {"-Wall","-Wextra","-Werror","-Wpedantic"};
        const char *warn_descs[] = {"Enable common warnings","Additional useful warnings","Treat warnings as errors","Extra pedantic checks"};
        int warn_count = 4;
        char *wlabels[8]; char *wdescs[8]; int wcnt = 0; int wflags[8] = {0};
        for (int i = 0; i < warn_count; i++) {
            if (probe_flag_supported(compiler_name, is_cxx, warn_opts[i])) {
                wlabels[wcnt] = strdup(warn_opts[i]); wdescs[wcnt] = strdup(warn_descs[i]); wcnt++;
            }
        }
        if (wcnt == 0) {
            for (int i = 0; i < warn_count && i < 8; i++) { wlabels[wcnt] = strdup(warn_opts[i]); wdescs[wcnt] = strdup(warn_descs[i]); wcnt++; }
        }
        for (int i = 0; i < wcnt; i++) { if (strcmp(wlabels[i], "-Wall") == 0 || strcmp(wlabels[i], "-Wextra") == 0) wflags[i] = 1; }
        int sel = pick_multi_from_matches_with_desc((const char *const *)wlabels, (const char *const *)wdescs, wcnt, wflags);
        if (sel < 0) {
            for (int i=0;i<wcnt;i++) { free(wlabels[i]); free(wdescs[i]); }
            for (int ii = 0; ii < std_n; ii++) free(stds[ii]);
            free(stds);
            free(src);
            return 0;
        }
        char warnstr[256] = {0}; for (int i=0;i<wcnt;i++) if (wflags[i]) { if (warnstr[0]) strncat(warnstr, " ", sizeof(warnstr)-strlen(warnstr)-1); strncat(warnstr, wlabels[i], sizeof(warnstr)-strlen(warnstr)-1); }
        for (int i=0;i<wcnt;i++) { free(wlabels[i]); free(wdescs[i]); }
        const char *opt_opts[] = {"-O0","-O1","-O2","-O3"};
        int optc = 4;
        int opti = pick_from_matches(opt_opts, optc);
        if (opti < 0) opti = 2;
        const char *optflag = opt_opts[opti];
        const char *extra_opts[] = {"-g","-fsanitize=address","-march=native","-pthread","-lm","Custom..."}; int extra_cand = 6;
        char *elabels[8]; char *edescs[8]; int ecnt = 0; int eflags[8] = {0};
        const char *extra_descs[] = {"Include debug symbols","AddressSanitizer (memory checks)","CPU-specific tuning","Enable pthreads","Link math library","Type custom flags"};
        for (int i = 0; i < extra_cand - 1; i++) {
            if (probe_flag_supported(compiler_name, is_cxx, extra_opts[i])) {
                elabels[ecnt] = strdup(extra_opts[i]); edescs[ecnt] = strdup(extra_descs[i]); ecnt++;
            }
        }
        elabels[ecnt] = strdup("Custom..."); edescs[ecnt] = strdup("Type custom flags (space-separated)"); ecnt++;
        int ecount = pick_multi_from_matches_with_desc((const char *const *)elabels, (const char *const *)edescs, ecnt, eflags);
        char extrabuf[256] = {0};
        if (ecount > 0) {
            for (int i=0;i<ecnt;i++) {
                if (!eflags[i]) continue;
                if (strcmp(elabels[i], "Custom...") == 0) {
                    char *custom = prompt_input("Custom extra flags (space-separated, optional): ");
                    if (custom && custom[0]) { strncat(extrabuf, custom, sizeof(extrabuf)-strlen(extrabuf)-1); strncat(extrabuf, " ", sizeof(extrabuf)-strlen(extrabuf)-1); }
                    if (custom) free(custom);
                } else {
                    strncat(extrabuf, elabels[i], sizeof(extrabuf)-strlen(extrabuf)-1);
                    strncat(extrabuf, " ", sizeof(extrabuf)-strlen(extrabuf)-1);
                }
            }
        }
        for (int i=0;i<ecnt;i++) { free(elabels[i]); free(edescs[i]); }
        char *en = prompt_input("Executable name (leave empty for default): "); if (en) { if (en[0]) strncpy(exe_name, en, sizeof(exe_name)-1); free(en); }
        if (!exe_name[0]) strncpy(exe_name, exe_default, sizeof(exe_name)-1);
        char buildbuf[1024] = {0}; snprintf(buildbuf, sizeof(buildbuf), "%s -std=%s %s %s -o %s %s", compiler_name, chosen_std, warnstr, optflag, exe_name, src);
        if (extrabuf[0]) { strncat(buildbuf, " ", sizeof(buildbuf)-strlen(buildbuf)-1); strncat(buildbuf, extrabuf, sizeof(buildbuf)-strlen(buildbuf)-1); }
        strncpy(outcfg->build_cmd, buildbuf, sizeof(outcfg->build_cmd)-1);
        snprintf(outcfg->run_cmd, sizeof(outcfg->run_cmd), "./%s", exe_name);
        for (int ii = 0; ii < std_n; ii++) { free(stds[ii]); }
        free(stds); stds = NULL;
    } else {
        char build_tool[256] = {0};
        char run_tool[256] = {0};
        if (ld->build_tools) {
            detect_tool(ld->build_tools, ld->build_tool_count, build_tool, sizeof(build_tool));
        }
        if (ld->run_tools) {
            detect_tool(ld->run_tools, ld->run_tool_count, run_tool, sizeof(run_tool));
        }
        if (!build_tool[0] && !run_tool[0]) {
            char msg[2048];
            const char **tools = ld->build_tools ? ld->build_tools : ld->run_tools;
            int tcount = ld->build_tools ? ld->build_tool_count : ld->run_tool_count;
            if (tcount > 0) {
                snprintf(msg, sizeof(msg), "Tool not found. Install %s or enter manually?", tools[0]);
            } else {
                strcpy(msg, "No tool available for this language. Enter commands manually?");
            }
            if (!prompt_yesno(msg)) {
                char *b = prompt_input("Enter build command (empty to skip): "); if (b) { strncpy(outcfg->build_cmd, b, sizeof(outcfg->build_cmd)-1); free(b); }
                char *r = prompt_input("Enter run command (empty to skip): "); if (r) { strncpy(outcfg->run_cmd, r, sizeof(outcfg->run_cmd)-1); free(r); }
            } else {
                if (tcount > 0) {
                    snprintf(E.msg, sizeof(E.msg), "Install %s first", tools[0]);
                } else {
                    snprintf(E.msg, sizeof(E.msg), "No tool for %s", ld->name);
                }
                E.msg_time = time(NULL);
                free(src);
                return 0;
            }
        } else {
            if (ld->build_template[0]) {
                char *en = prompt_input("Executable name (leave empty for default): "); if (en) { if (en[0]) strncpy(exe_name, en, sizeof(exe_name)-1); free(en); }
                if (!exe_name[0]) strncpy(exe_name, exe_default, sizeof(exe_name)-1);
            }
            char flagstr[1024] = {0};
            if (ld->has_flags && build_tool[0]) {
                char **flags = NULL;
                int nflags = 0;
                if (parse_flags_from_help(build_tool, &flags, &nflags)) {
                    if (nflags > 0) {
                        char **descs = calloc(nflags, sizeof(char*));
                        for (int i = 0; i < nflags; i++) descs[i] = strdup("");
                        int fflags[64] = {0};
                        int sel2 = pick_multi_from_matches_with_desc((const char *const *)flags, (const char *const *)descs, nflags, fflags);
                        for (int i = 0; i < nflags; i++) free(descs[i]);
                        free(descs);
                        if (sel2 < 0) {
                            free_string_array(flags, nflags);
                            free(src);
                            return 0;
                        }
                        for (int i = 0; i < nflags; i++) {
                            if (fflags[i]) {
                                if (flagstr[0]) strncat(flagstr, " ", sizeof(flagstr)-strlen(flagstr)-1);
                                strncat(flagstr, flags[i], sizeof(flagstr)-strlen(flagstr)-1);
                            }
                        }
                    }
                }
                free_string_array(flags, nflags);
            }
            if (ld->build_template[0]) {
                char buildbuf[1024] = {0};
                if (strcmp(ld->name, "Java") == 0) {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, build_tool, src);
                } else if (strcmp(ld->name, "Go") == 0) {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, build_tool, flagstr, exe_name, src);
                } else if (strcmp(ld->name, "Zig") == 0) {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, build_tool, src, exe_name);
                } else if (strcmp(ld->name, "C#") == 0) {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, build_tool, src, exe_name);
                } else if (strcmp(ld->name, "Rust") == 0) {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, src, exe_name, flagstr);
                } else {
                    snprintf(buildbuf, sizeof(buildbuf), ld->build_template, build_tool, src, exe_name, flagstr);
                }
                strncpy(outcfg->build_cmd, buildbuf, sizeof(outcfg->build_cmd)-1);
            }
            if (ld->run_template[0]) {
                char runbuf[256] = {0};
                char *tool_for_run = run_tool[0] ? run_tool : build_tool;
                if (strcmp(ld->name, "Java") == 0) {
                    char class[128];
                    char temp[256];
                    strcpy(temp, src);
                    char *dotj = strrchr(temp, '.');
                    if (dotj) *dotj = '\0';
                    char *slashj = strrchr(temp, '/');
                    if (slashj) strcpy(class, slashj+1);
                    else strcpy(class, temp);
                    snprintf(runbuf, sizeof(runbuf), ld->run_template, tool_for_run, class);
                } else if (strstr(ld->run_template, "%s %s")) {
                    snprintf(runbuf, sizeof(runbuf), ld->run_template, tool_for_run, src);
                } else {
                    snprintf(runbuf, sizeof(runbuf), ld->run_template, exe_name);
                }
                strncpy(outcfg->run_cmd, runbuf, sizeof(outcfg->run_cmd)-1);
            }
        }
    }
}

    if (prompt_yesno("Save this configuration for future builds?")) {
        save_build_config(outcfg);
        snprintf(E.msg, sizeof(E.msg), "Saved build config"); E.msg_time = time(NULL);
    }

    free(src);
    return 1;
}

void handle_build_run(int do_run_after) {
    (void)unlink("config/last_build.log");

    char path[256] = {0}; BuildSystem bs = detect_build_system(path, sizeof(path));
    if (bs != BS_NONE) {
        const char *opts[] = {"Use build system", "Setup for current file", "Run current file directly"};
        int optc = 3;
        int idx = pick_from_matches(opts, optc);
        if (idx < 0) { snprintf(E.msg, sizeof(E.msg), "Cancelled"); E.msg_time = time(NULL); return; }
        if (idx == 0) {
            char q[512]; snprintf(q, sizeof(q), "Edit %s?", path);
            if (prompt_yesno(q)) {
                char *selcmd = NULL;
                if (bs == BS_MAKE) {
                    int tn=0; char **t = get_make_targets(&tn);
                    if (tn>0) {
                        int idx2 = pick_from_matches((const char *const *)t, tn);
                        if (idx2 >= 0) { selcmd = malloc(256); snprintf(selcmd, 256, "make %s", t[idx2]); }
                        free_string_array(t, tn);
                    }
                } else if (bs == BS_CARGO) {
                    const char *opts2[] = {"build","run","test","clean"}; int optc2 = 4;
                    int idx2 = pick_from_matches(opts2, optc2);
                    if (idx2 >= 0) { selcmd = malloc(256); snprintf(selcmd, 256, "cargo %s", opts2[idx2]); }
                } else if (bs == BS_CMAKE) {
                    const char *opts2[] = {"build","clean","test"}; int optc2 = 3;
                    int idx2 = pick_from_matches(opts2, optc2);
                    if (idx2 >= 0) { if (strcmp(opts2[idx2], "build") == 0) snprintf((selcmd=malloc(256)),256, "cmake --build ."); else snprintf((selcmd=malloc(256)),256, "cmake --build . --target %s", opts2[idx2]); }
                }
                if (!selcmd) {
                    char *in = prompt_input("Enter custom command (empty to cancel): "); if (in) { selcmd = in; } 
                }
                if (selcmd) {
                    strncpy(E.post_edit_cmd, selcmd, sizeof(E.post_edit_cmd)-1); E.post_edit_cmd[sizeof(E.post_edit_cmd)-1] = '\0';
                    E.awaiting_buildfile_save = 1; free(selcmd);
                    open_file_in_current_window_no_push(path);
                    return;
                } else {
                    snprintf(E.msg, sizeof(E.msg), "No command selected"); E.msg_time = time(NULL); return;
                }
            } else {
                char *cmd = NULL;
                if (bs == BS_MAKE) {
                    int tn=0; char **t = get_make_targets(&tn);
                    if (tn>0) {
                        int idx2 = pick_from_matches((const char *const *)t, tn);
                        if (idx2 >= 0) { cmd = malloc(256); snprintf(cmd, 256, "make %s", t[idx2]); }
                        free_string_array(t, tn);
                    }
                } else if (bs == BS_CARGO) {
                    const char *opts2[] = {"build","run","test","clean"}; int optc2 = 4;
                    int idx2 = pick_from_matches(opts2, optc2);
                    if (idx2 >= 0) { cmd = malloc(256); snprintf(cmd, 256, "cargo %s", opts2[idx2]); }
                } else if (bs == BS_CMAKE) {
                    const char *opts2[] = {"build","clean","test"}; int optc2 = 3;
                    int idx2 = pick_from_matches(opts2, optc2);
                    if (idx2 >= 0) { cmd = malloc(256); if (strcmp(opts2[idx2], "build") == 0) snprintf(cmd,256, "cmake --build ."); else snprintf(cmd,256, "cmake --build . --target %s", opts2[idx2]); }
                }
                if (!cmd) { char *in = prompt_input("Enter custom command (empty to cancel): "); if (in) { cmd = in; } }
                if (cmd) {
                    char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", cmd);
                    int st = execute_command(runcmd);
                    if (do_run_after) {
                        if (!strstr(cmd, "run")) {
                            BuildConfig cfg2 = {0}; if (load_build_config(&cfg2) && cfg2.run_cmd[0] && st == 0) {
                                char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", cfg2.run_cmd); execute_command(rc);
                            }
                        }
                    }
                    free(cmd);
                    return;
                } else { snprintf(E.msg, sizeof(E.msg), "Command cancelled"); E.msg_time = time(NULL); return; }
            }
        } else if (idx == 1) {
            if (E.filename && E.filename[0]) {
                BuildConfig nc = {0};
                strncpy(nc.buildfile, E.filename, sizeof(nc.buildfile)-1);
                if (interactive_setup(&nc)) {
                    int st = 0;
                    if (nc.build_cmd[0]) { char bcmd[4096]; snprintf(bcmd, sizeof(bcmd), "__run_shell__:%s", nc.build_cmd); st = execute_command(bcmd); }
                    if (do_run_after && nc.run_cmd[0]) {
                        if (st == 0) {
                            char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", nc.run_cmd); execute_command(rc);
                        } else {
                            char emsg[256]; snprintf(emsg, sizeof(emsg), "Run skipped: build failed (exit %d)", st);
                            output_append_colored_line(emsg);
                            output_write_raw_to_log(emsg);
                            E.output_visible = 1; E.output_scroll = 0; E.output_sel = 0; editorRefreshScreen();
                        }
                    }
                    return;
                } else {
                    snprintf(E.msg, sizeof(E.msg), "Setup cancelled"); E.msg_time = time(NULL);
                }
            } else {
                snprintf(E.msg, sizeof(E.msg), "No current file"); E.msg_time = time(NULL);
            }
        } else if (idx == 2) {
            if (E.filename && E.filename[0]) {
                int rc = run_interactive(E.filename);
                if (rc == 0) return;
                else if (rc != -1) { snprintf(E.msg, sizeof(E.msg), "Run finished (exit %d)", rc); E.msg_time = time(NULL); }
            } else {
                snprintf(E.msg, sizeof(E.msg), "No current file"); E.msg_time = time(NULL);
            }
        }
    } else {
        BuildConfig cfg = {0};
        if (load_build_config(&cfg)) {
            if (prompt_yesno("Saved build config found. Use it?")) {
                if (cfg.build_cmd[0]) {
                    char runcmd[4096]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", cfg.build_cmd);
                    int st = execute_command(runcmd);
                    if (do_run_after && cfg.run_cmd[0]) {
                        if (st == 0) {
                            char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", cfg.run_cmd); execute_command(rc);
                        } else {
                            char emsg[256]; snprintf(emsg, sizeof(emsg), "Run skipped: build failed (exit %d)", st);
                            output_append_colored_line(emsg);
                            output_write_raw_to_log(emsg);
                            E.output_visible = 1; E.output_scroll = 0; E.output_sel = 0; editorRefreshScreen();
                        }
                    }
                    return;
                }
            }
        }
        if (prompt_yesno("No build system found. Run interactive setup?")) {
            BuildConfig nc = {0};
            if (interactive_setup(&nc)) {
                int st = 0;
                if (nc.build_cmd[0]) { char bcmd[4096]; snprintf(bcmd, sizeof(bcmd), "__run_shell__:%s", nc.build_cmd); st = execute_command(bcmd); }
                if (do_run_after && nc.run_cmd[0]) {
                    if (st == 0) {
                        char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", nc.run_cmd); execute_command(rc);
                    } else {
                        char emsg[256]; snprintf(emsg, sizeof(emsg), "Run skipped: build failed (exit %d)", st);
                        output_append_colored_line(emsg);
                        output_write_raw_to_log(emsg);
                        E.output_visible = 1; E.output_scroll = 0; E.output_sel = 0; editorRefreshScreen();
                    }
                }
                return;
            } else {
                snprintf(E.msg, sizeof(E.msg), "Interactive setup cancelled"); E.msg_time = time(NULL);
            }
        }
    }
}

void handle_run_only(int allow_interactive, const char *arg) {
    if (arg && arg[0]) {
        int rc = run_interactive(arg);
        if (rc == 0) return;
        if (rc == -1) { snprintf(E.msg, sizeof(E.msg), "Failed to run %s", arg); E.msg_time = time(NULL); return; }
        snprintf(E.msg, sizeof(E.msg), "Run finished (exit %d)", rc); E.msg_time = time(NULL); return;
    }

    char path[256] = {0}; BuildSystem bs = detect_build_system(path, sizeof(path));
    if (bs != BS_NONE) {
        char *cmd = NULL;
        if (bs == BS_MAKE) {
            int tn=0; char **t = get_make_targets(&tn);
            int found = -1; for (int i=0;i<tn;i++) if (strcmp(t[i], "run")==0) { found = i; break; }
            if (found >= 0) cmd = malloc(128), snprintf(cmd,128, "make %s", t[found]);
            free_string_array(t, tn);
        } else if (bs == BS_CARGO) {
            cmd = strdup("cargo run");
        } else if (bs == BS_CMAKE) {
            cmd = strdup("ctest --output-on-failure");
        }
        if (!cmd) { char *in = prompt_input("Enter command to run: "); if (in) { cmd = in; } }
        if (cmd) { char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", cmd); execute_command(runcmd); free(cmd); return; }
    } else {
        BuildConfig cfg = {0};
        if (load_build_config(&cfg)) {
            if (prompt_yesno("Saved build config found. Run it?")) {
                if (cfg.run_cmd[0]) { char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", cfg.run_cmd); execute_command(rc); }
                else if (cfg.build_cmd[0]) { char bc[4096]; snprintf(bc, sizeof(bc), "__run_shell__:%s", cfg.build_cmd); execute_command(bc); }
            }
            return;
        }
        if (allow_interactive && prompt_yesno("No build system found. Run interactive setup?")) {
            BuildConfig nc = {0};
            if (interactive_setup(&nc)) {
                if (nc.run_cmd[0]) { char rc[4096]; snprintf(rc, sizeof(rc), "__run_shell__:%s", nc.run_cmd); execute_command(rc); }
                else if (nc.build_cmd[0]) { char bc[4096]; snprintf(bc, sizeof(bc), "__run_shell__:%s", nc.build_cmd); execute_command(bc); }
                return;
            } else {
                snprintf(E.msg, sizeof(E.msg), "Interactive setup cancelled"); E.msg_time = time(NULL);
            }
        }
        if (!allow_interactive) {
            if (E.filename && E.filename[0]) {
                int rc = run_interactive(E.filename);
                if (rc == 0) return;

                char exe[256];
                const char *base = strrchr(E.filename, '/');
                base = base ? base + 1 : E.filename;
                char *dot = strrchr(base, '.');
                if (dot) {
                    int len = dot - base;
                    if (len > 0 && len < (int)sizeof(exe) - 3) {
                        memcpy(exe, base, len);
                        exe[len] = '\0';
                        char full[512];
                        snprintf(full, sizeof(full), "./%s", exe);

                        struct stat ssrc, sexe; int has_src = (stat(E.filename, &ssrc) == 0);
                        int has_exe = (stat(full, &sexe) == 0);

                        char buildcmd[1024] = {0};
                        const char *ext = dot;
                        if (ext) {
                            if (strcmp(ext, ".c") == 0) snprintf(buildcmd, sizeof(buildcmd), "gcc -o %s %s", exe, E.filename);
                            else if (strcmp(ext, ".cpp") == 0 || strcmp(ext, ".cc") == 0) snprintf(buildcmd, sizeof(buildcmd), "g++ -o %s %s", exe, E.filename);
                            else if (strcmp(ext, ".rs") == 0) snprintf(buildcmd, sizeof(buildcmd), "rustc -o %s %s", exe, E.filename);
                            else if (strcmp(ext, ".go") == 0) snprintf(buildcmd, sizeof(buildcmd), "go build -o %s %s", exe, E.filename);
                            else if (strcmp(ext, ".py") == 0) buildcmd[0] = '\0';
                            else if (strcmp(ext, ".java") == 0) snprintf(buildcmd, sizeof(buildcmd), "javac %s && java %s", E.filename, exe);
                        }

                        if (has_exe && has_src && difftime(sexe.st_mtime, ssrc.st_mtime) >= 0) {
                            char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", full);
                            execute_command(runcmd); return;
                        }

                        if ((!has_exe || (has_src && has_exe && difftime(sexe.st_mtime, ssrc.st_mtime) < 0)) && buildcmd[0]) {
                            char bcmd[4096]; snprintf(bcmd, sizeof(bcmd), "__run_shell__:%s", buildcmd);
                            int st = execute_command(bcmd);
                            if (st == 0) {
                                char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", full);
                                execute_command(runcmd); return;
                            } else {
                                snprintf(E.msg, sizeof(E.msg), "Build failed; run cancelled"); E.msg_time = time(NULL);
                                return;
                            }
                        }

                        if (has_exe) { char runcmd[768]; snprintf(runcmd, sizeof(runcmd), "__run_shell__:%s", full); execute_command(runcmd); return; }
                    }
                }
            }
            snprintf(E.msg, sizeof(E.msg), "No build config found; run cancelled"); E.msg_time = time(NULL);
        }
    }
}
