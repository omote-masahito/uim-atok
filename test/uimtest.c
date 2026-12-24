/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* E2E test: drive uim's "atok" IM through libuim and print what a bridge sees */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <uim/uim.h>

static uim_context uc;
static char preedit[1024];

static void preedit_add(const char *str) {
    size_t n = strlen(preedit);
    snprintf(preedit + n, sizeof preedit - n, "%s", str);
}
static void commit_cb(void *ptr, const char *str) { printf("  COMMIT \"%s\"\n", str); }
static void clear_cb(void *ptr) { preedit[0] = 0; }
static void pushback_cb(void *ptr, int attr, const char *str) {
    if (attr & UPreeditAttr_Cursor && !*str) { preedit_add("|"); return; }
    if (attr & UPreeditAttr_Reverse) preedit_add("[");
    preedit_add(str);
    if (attr & UPreeditAttr_Reverse) preedit_add("]");
}
static void update_cb(void *ptr) { printf("  preedit: %s\n", preedit[0] ? preedit : "(empty)"); }

static int cand_nr;
static void cand_activate(void *ptr, int nr, int limit) {
    cand_nr = nr;
    printf("  CAND activate nr=%d:", nr);
    for (int i = 0; i < nr; i++) {
        uim_candidate c = uim_get_candidate(uc, i, i);
        printf(" %s:%s", uim_candidate_get_heading_label(c), uim_candidate_get_cand_str(c));
        uim_candidate_free(c);
    }
    printf("\n");
}
static void cand_select(void *ptr, int idx) { printf("  CAND select %d\n", idx); }
static void cand_shift(void *ptr, int dir) {}
static void cand_deactivate(void *ptr) { printf("  CAND deactivate\n"); }
static void prop_cb(void *ptr, const char *str) {
    /* print only the indicator line of the input mode branch */
    if (getenv("FULLPROP")) { printf("%s", str); return; }
    const char *p = strstr(str, "branch\t");
    if (p) { const char *e = strchr(p, '\n'); printf("  PROP %.*s\n", (int)(e ? e - p : 40), p); }
}

static void key(int k, int state) {
    fflush(stdout);
    int r = uim_press_key(uc, k, state);
    uim_release_key(uc, k, state);
    if (k >= 32 && k < 127) printf("key '%c' state=%d -> %s\n", k, state, r ? "passed" : "consumed");
    else printf("key %d state=%d -> %s\n", k, state, r ? "passed" : "consumed");
}

int main(int argc, char **argv) {
    const char *script = argc > 1 ? argv[1] : "kanji  .";
    if (uim_init() < 0) { fprintf(stderr, "uim_init failed\n"); return 1; }
    uc = uim_create_context(NULL, "UTF-8", NULL, "atok", NULL, commit_cb);
    if (!uc) { fprintf(stderr, "no context\n"); return 1; }
    uim_set_preedit_cb(uc, clear_cb, pushback_cb, update_cb);
    uim_set_candidate_selector_cb(uc, cand_activate, cand_select, cand_shift, cand_deactivate);
    uim_set_prop_list_update_cb(uc, prop_cb);
    uim_prop_list_update(uc);

    for (const char *p = script; *p; p++) {
        switch (*p) {
        case 'Z': key(UKey_Zenkaku_Hankaku, 0); break;   /* on/off */
        case '.': key(UKey_Return, 0); break;
        case '<': key(UKey_Left, 0); break;
        case '>': key(UKey_Right, 0); break;
        case 'B': key(UKey_Backspace, 0); break;
        case 'E': key(UKey_Escape, 0); break;
        case 'C': key('c', UMod_Control); break;
        /* ATOK's keys for its own windows (uim-atok-tool, if installed) */
        case 'O': key(UKey_F12, UMod_Control); break;    /* properties */
        case 'W': key(UKey_F7, UMod_Control); break;     /* word registration */
        case 'L': key(UKey_F11, UMod_Control); break;    /* character palette */
        /* the application loses and regains the focus (what the character
         * palette confirmed meanwhile is committed on the way back) */
        case 'F': uim_focus_out_context(uc); uim_focus_in_context(uc); printf("(focus out, in)\n"); break;
        case 'P': fflush(stdout); sleep(5); printf("(paused)\n"); break;
        case '#': uim_set_candidate_index(uc, 2); printf("set_candidate_index 2\n"); break;
        case '@':   /* @N: click the candidate at position N of the page (0-9) */
            if (p[1] >= '0' && p[1] <= '9') {
                p++;
                uim_set_candidate_index(uc, *p - '0');
                printf("set_candidate_index %d\n", *p - '0');
            }
            break;
        default: key(*p, 0);
        }
    }
    uim_release_context(uc);
    uim_quit();
    return 0;
}
