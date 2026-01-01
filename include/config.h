/* config.h - Editor configuration loading and management
 *
 * This module loads user configuration from ~/.config/jed/jedrc
 * (or ~/.jedrc as fallback). Configuration includes tab settings,
 * color schemes, keybindings, etc.
 *
 * KEY CONCEPTS FOR C LEARNERS:
 * - Configuration is stored in a global struct `conf` (JedConfig)
 * - The struct has fields like indent_size, use_tabs, show_tab_bar
 * - File paths use environment variables like $HOME and $XDG_CONFIG_HOME
 * - getenv() retrieves environment variable values
 */

#ifndef CONFIG_H
#define CONFIG_H

/*
 * load_config - Load user configuration from config file
 *
 * Looks for config file in order:
 * 1. $XDG_CONFIG_HOME/jed/jedrc
 * 2. ~/.config/jed/jedrc
 * 3. ~/.jedrc
 *
 * If no config file exists, uses built-in defaults.
 * Sets values in the global `conf` structure.
 */
void load_config(void);

#endif /* CONFIG_H */
