/*
 * config.c - Editor configuration loading and management
 *
 * Handles loading user configuration from ~/.jedrc or XDG_CONFIG_HOME/jed/config.
 */

#include "jed.h"
#include "config.h"
#include <ctype.h>

/* Global config instance */
struct JedConfig conf = {
    .indent_size = 4,
    .use_tabs = 0,
    .show_line_numbers = 1,
    .auto_save_interval = 0,
    .show_tab_bar = 1
};

/* Load configuration from ~/.jedrc or XDG config */
void load_config(void) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    char path[512];
    if (xdg && *xdg) {
        snprintf(path, sizeof(path), "%s/jed/config", xdg);
    } else {
        const char *home = getenv("HOME");
        if (!home) return;
        snprintf(path, sizeof(path), "%s/.jedrc", home);
    }
    FILE *f = fopen(path, "r");
    if (!f) return; /* no config is fine */
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        /* strip leading spaces */
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#' || *p == ';') continue; /* comment or empty */
        /* find '=' */
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = p;
        char *val = eq + 1;
        /* trim trailing spaces from key */
        char *kend = key + strlen(key) - 1;
        while (kend > key && isspace((unsigned char)*kend)) *kend-- = '\0';
        /* trim leading spaces from val */
        while (*val && isspace((unsigned char)*val)) val++;
        /* trim trailing newline/spaces */
        char *vend = val + strlen(val) - 1;
        while (vend > val && isspace((unsigned char)*vend)) *vend-- = '\0';
        
        if (strcasecmp(key, "indent_size") == 0) {
            conf.indent_size = atoi(val);
        } else if (strcasecmp(key, "use_tabs") == 0) {
            conf.use_tabs = (strcasecmp(val, "true") == 0 || strcmp(val, "1") == 0);
        } else if (strcasecmp(key, "show_line_numbers") == 0) {
            conf.show_line_numbers = (strcasecmp(val, "true") == 0 || strcmp(val, "1") == 0);
        } else if (strcasecmp(key, "auto_save_interval") == 0) {
            conf.auto_save_interval = atoi(val);
        } else if (strcasecmp(key, "show_tab_bar") == 0) {
            conf.show_tab_bar = (strcasecmp(val, "true") == 0 || strcmp(val, "1") == 0);
        }
    }
    fclose(f);
}
