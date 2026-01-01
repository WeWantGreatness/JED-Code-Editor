/* prompt.c - User input prompts (yes/no, text input, etc.)
 *
 * This module provides blocking UI prompts for user interaction,
 * used by various parts of the editor for confirmations and input.
 */

#define _GNU_SOURCE
#include "prompt.h"
#include "jed.h"
#include "terminal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* External reference to global editor state */
extern struct Editor E;

/* ============================================================================
 * User Prompts
 * ============================================================================ */

char *prompt_input(const char *prompt) {
    char buf[512] = {0}; int len = 0;
    int row = E.screenrows;
    /* Print colored prompt: bold white message + dim hint that Enter cancels if nothing entered */
    char tmp[1024]; int pn = snprintf(tmp, sizeof(tmp), "\x1b[%d;1H\x1b[K\x1b[1;97m%s\x1b[0m \x1b[90m<Enter to cancel>\x1b[0m \x1b[96m", row, prompt);
    if (pn>0) write(STDOUT_FILENO, tmp, (size_t)pn);
    while (1) {
        int key = readKey(); if (key == -1) continue;
        if (key == '\r' || key == '\n') { if (len == 0) { // nothing entered -> treat as cancel
                char clr[64]; int cn = snprintf(clr, sizeof(clr), "\x1b[%d;1H\x1b[K", row); if (cn>0) write(STDOUT_FILENO, clr, (size_t)cn); return NULL; }
            char *out = strdup(buf); char clr[64]; int cn = snprintf(clr, sizeof(clr), "\x1b[%d;1H\x1b[K", row); if (cn>0) write(STDOUT_FILENO, clr, (size_t)cn); return out; }
        if (key == 127 || key == 8) { if (len>0) { len--; buf[len] = '\0'; /* reflect back */ char clr[64]; int cn = snprintf(clr, sizeof(clr), "\x1b[%d;1H\x1b[K\x1b[1;97m%s\x1b[0m \x1b[90m<Enter to cancel>\x1b[0m \x1b[96m%s\x1b[0m", row, prompt, buf); if (cn>0) write(STDOUT_FILENO, clr, (size_t)cn); } continue; }
        if (key >= 32 && key <= 126) { if (len < (int)sizeof(buf)-1) { buf[len++] = (char)key; buf[len] = '\0'; /* reflect back */ char clr[64]; int cn = snprintf(clr, sizeof(clr), "\x1b[%d;1H\x1b[K\x1b[1;97m%s\x1b[0m \x1b[90m<Enter to cancel>\x1b[0m \x1b[96m%s\x1b[0m", row, prompt, buf); if (cn>0) write(STDOUT_FILENO, clr, (size_t)cn); } }
    }
}

// ask yes/no prompt; returns 1 for yes, 0 for no
int prompt_yesno(const char *msg) {
    int row = E.screenrows; char tmp[1024]; int pn = snprintf(tmp, sizeof(tmp), "\x1b[%d;1H\x1b[K%s \x1b[92m(y)\x1b[0m / \x1b[91m(n)\x1b[0m: ", row, msg);
    if (pn>0) write(STDOUT_FILENO, tmp, (size_t)pn);
        int resp = 0;
        while (1) {
            int key = readKey();
            if (key == -1) continue;
            if (key=='y'||key=='Y') { resp = 'y'; break; }
            if (key=='n'||key=='N'||key==27) { resp = 'n'; break; }
        }
    pn = snprintf(tmp, sizeof(tmp), "\x1b[%d;1H\x1b[K", row); if (pn>0) write(STDOUT_FILENO, tmp, (size_t)pn);
    return resp == 'y';
}

void free_string_array(char **a, int n) { if (!a) return; for (int i=0;i<n;i++) free(a[i]); free(a); }
