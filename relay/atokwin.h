/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * atokwin.h - ATOK's own windows at the text cursor, on the input contexts
 * of applications (the direct engine and the iiimd helper).
 *
 * Once the X auxiliary object of a context has answered ATOK's GenericAux
 * start (that is how ATOK's palette comes up for the context; auxrelay.h),
 * ATOK stops giving that context its candidates as an IIIMF lookup choice
 * and draws its own candidate window through the object instead, next to
 * the text cursor that the object reports (observed).  An IIIMF client knew
 * where its text cursor was; the palette host does not, since only the uim
 * bridge of the application knows it.  The window came up at the top left
 * of the screen (0.4.3).
 *
 * So the sources read ATOK's candidate window into the candidates they give
 * uim, the same page that ATOK gave as a lookup choice before, and uim shows
 * them at the cursor as it did (0.4.4).  What ATOK shows next to its
 * candidate window, the homonym usage and the notes on a candidate, and its
 * own remarks on a candidate become the candidates' annotations, which uim
 * shows next to its candidate window (0.4.5).  Nothing of ATOK's windows at
 * the cursor goes to the host.
 *
 * uim with uim_set_cursor_location() (the patches in uim-patch/, for master
 * and 1.9.6) tells atok.scm where the text cursor is on the screen.
 * atok.scm adds it to its requests (atokwin_parse_spot), and the source
 * passes it to the host (RELAY_SPOT), which reports it to the object.
 * Once a context has told that, all of ATOK's windows are passed on to the
 * host for it, and ATOK shows them at the cursor itself (native windows,
 * 0.5.0); they are still read, so that the source knows whether ATOK's
 * candidate window is up.
 *
 * What ATOK sends, as observed (draws of the BasicAux class; integer 0 is
 * the number of integers, 1 the number of strings, 2 the instruction):
 *   instruction 0xWW1Fnnnn: WW the window, 1 a draw (the object's own
 *     questions have 2), F flags that we do not know, nnn the function:
 *     1 show, 2 hide, 3 contents, 4 the current one / more contents
 *   window 0x81, the candidate window:
 *     contents: integers [4] candidates in all, [5] the current one
 *       (from 1), [6] candidates on this page, [7] the current one on the
 *       page (from 1), [10] on: ATOK's number of the word of each slot (0:
 *       none; the homonym usage has the same numbers); strings: one slot
 *       for each candidate of a page (9), as many slots of remarks
 *       ("《今日の日付》"), and last the candidate that ATOK numbers 0
 *       (empty when there is none).  The texts are the ones the lookup
 *       choice had, and ATOK numbered them 1 to 9 and 0 there.
 *     current: integers [4] in all, [5] on the page (from 1)
 *   window 0x88, the homonym usage (End in the candidate window):
 *     contents: integers [4] words, then for each the number of its lines,
 *       then for each its number; strings: for each word the word, then its
 *       lines (meaning, compounds, examples).
 *   window 0x8C, notes on a candidate (the single kanji dictionary), which
 *     ATOK sends on its timer a moment after a candidate becomes current:
 *     contents (3): strings [0] the title of the dictionary
 *     more (4): strings [0] the character or word, then the text, with
 *       tags such as <KWIC>..</KWIC> and <EXT01>..</EXT01>
 *   windows 0x82, 0x87, 0x8B: ATOK hides them whenever the palette is drawn;
 *     we have not seen them with contents.  Not passed on.
 *   the palette: 0x80, 0x8A, 0x8F (the only windows that ATOK draws with
 *     contents when the palette is used, also for IIIMF's own clients).
 *     Passed on, as is anything else.
 */
#ifndef UIM_ATOK_ATOKWIN_H
#define UIM_ATOK_ATOKWIN_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATOKWIN_MAX 32              /* entries of a page we keep */
#define ATOKWIN_WORDS 64            /* words of the homonym usage we keep */
#define ATOKWIN_NOTE_MAX 4096       /* UTF-16 units of a note */

typedef struct {                    /* a growing UTF-16 string */
    uint16_t *s;
    int len, cap;
} AtokText;

typedef struct {
    int shown;                      /* ATOK shows its candidate window */
    int n;                          /* entries of the page, the one numbered 0 included */
    int cur;                        /* the current entry of the page (from 0) */
    uint16_t *s[ATOKWIN_MAX];
    int len[ATOKWIN_MAX];
    char label[ATOKWIN_MAX][4];
    uint32_t word[ATOKWIN_MAX];     /* ATOK's number of the word, 0 none */
    AtokText remark[ATOKWIN_MAX];   /* ATOK's remark on the candidate */
    AtokText usage[ATOKWIN_MAX];    /* its homonym usage */
    AtokText notes[ATOKWIN_MAX];    /* the notes on it */
    /* the latest homonym usage, for the pages to come */
    int nwords;
    uint32_t wnum[ATOKWIN_WORDS];
    AtokText wtext[ATOKWIN_WORDS];
    AtokText title;                 /* of the notes */
    unsigned gen;                   /* changes when a note changes */
} AtokCands;

/* what a source does with an aux draw */
enum {
    ATOKWIN_PASS = 0,               /* relay it to the host */
    ATOKWIN_CAND = 1,               /* read it here: atokwin_cand() */
    ATOKWIN_DROP = 2                /* a window at the cursor: nothing */
};

/* the string I of an aux record, and its length in UTF-16 units */
typedef const uint16_t *(*atokwin_str_fn)(const void *strs, int i, int *len);

static inline int atokwin_kind(int ni, const uint32_t *iv, int ns)
{
    uint32_t op;
    if (ni < 3 || !iv || (int)iv[0] != ni || (int)iv[1] != ns) return ATOKWIN_PASS;
    op = iv[2];
    if ((op & 0x00f00000u) != 0x00100000u) return ATOKWIN_PASS;
    switch (op >> 24) {
    case 0x81: case 0x88: case 0x8c: return ATOKWIN_CAND;
    case 0x82: case 0x87: case 0x8b: return ATOKWIN_DROP;
    }
    return ATOKWIN_PASS;
}

/* which of ATOK's windows a context shows itself (the "native" of a source) */
enum {
    ATOKWIN_NATIVE_NONE = 0,        /* none: uim's candidate window (0.4.5) */
    ATOKWIN_NATIVE_ALL = 1,         /* all of them */
    ATOKWIN_NATIVE_CAND = 2         /* all but the homonym usage (0x88) and the notes (0x8C),
                                     * which are not shown at all */
};

/* " @ X Y W H [WHICH]" at the end of a request line of atok.scm: the text
 * cursor of the application on the screen, and which of ATOK's windows to
 * show at it (ATOKWIN_NATIVE_ALL when not given).  1: there is one, in SP
 * and *WHICH. */
static inline int atokwin_parse_spot(const char *line, int32_t sp[4], int *which)
{
    const char *at = strstr(line, " @ ");
    int v[5], n;
    if (!at || (n = sscanf(at + 3, "%d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4])) < 4) return 0;
    *which = n == 5 && v[4] == ATOKWIN_NATIVE_CAND ? ATOKWIN_NATIVE_CAND : ATOKWIN_NATIVE_ALL;
    if (v[0] < -32768 || v[0] > 32767 || v[1] < -32768 || v[1] > 32767
        || v[2] < 0 || v[2] > 32767 || v[3] < 0 || v[3] > 32767)
        return 0;
    sp[0] = v[0]; sp[1] = v[1]; sp[2] = v[2]; sp[3] = v[3];
    return 1;
}

/* a draw that a context showing its own windows (WHICH) does not pass on */
static inline int atokwin_native_drop(int which, int ni, const uint32_t *iv, int ns)
{
    if (which != ATOKWIN_NATIVE_CAND || atokwin_kind(ni, iv, ns) != ATOKWIN_CAND) return 0;
    return (iv[2] >> 24) == 0x88 || (iv[2] >> 24) == 0x8c;
}

static inline void atokwin_text_clear(AtokText *t)
{
    free(t->s);
    t->s = NULL;
    t->len = t->cap = 0;
}

static inline void atokwin_text_add(AtokText *t, const uint16_t *s, int len)
{
    if (!s || len <= 0) return;
    if (t->len + len > ATOKWIN_NOTE_MAX) len = ATOKWIN_NOTE_MAX - t->len;
    if (len <= 0) return;
    if (t->len + len + 1 > t->cap) {
        int cap = (t->len + len + 1) * 2;
        uint16_t *p = realloc(t->s, sizeof(uint16_t) * (size_t)cap);
        if (!p) return;
        t->s = p;
        t->cap = cap;
    }
    memcpy(t->s + t->len, s, sizeof(uint16_t) * (size_t)len);
    t->len += len;
    t->s[t->len] = 0;
}

static inline void atokwin_text_nl(AtokText *t, int n)
{
    static const uint16_t nl[2] = { '\n', '\n' };
    if (t->len > 0) atokwin_text_add(t, nl, n);
}

/* S without the dictionary's tags (<KWIC>, </EXT01>, <A href="...">, ...) */
static inline void atokwin_text_add_untagged(AtokText *t, const uint16_t *s, int len)
{
    int i = 0, from = 0;
    while (i < len) {
        if (s[i] == '<') {
            int j = i + 1, name;
            if (j < len && s[j] == '/') j++;
            name = j;
            while (j < len && j - i < 16 &&
                   ((s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= 'a' && s[j] <= 'z') ||
                    (s[j] >= '0' && s[j] <= '9') || s[j] == '_'))
                j++;
            /* attributes (<A href="...">): up to the '>', on the same line */
            if (j > name && j < len && s[j] == ' ')
                while (j < len && j - i < 256 && s[j] != '>' && s[j] != '<' && s[j] != '\n') j++;
            if (j < len && s[j] == '>' && j > name) {
                atokwin_text_add(t, s + from, i - from);
                i = from = j + 1;
                continue;
            }
        }
        i++;
    }
    atokwin_text_add(t, s + from, len - from);
}

/*
 * The notes, made to take little room in uim's annotation window (a fixed
 * 200x200 or 280x140 in uim's GTK+ candidate windows, which scroll): each
 * line of S (with the tags taken out) without the spaces that line up the
 * colons ("文字\u3000\u3000：阿" -> "文字：阿"), without the lines that
 * have nothing after the colon, and without blank lines.
 */
static inline int atokwin_is_space(uint16_t c) { return c == ' ' || c == 0x3000 || c == '\t'; }
static inline void atokwin_text_add_compact(AtokText *t, const uint16_t *s, int len)
{
    AtokText u;
    int i = 0;
    memset(&u, 0, sizeof(u));
    atokwin_text_add_untagged(&u, s, len);
    while (i < u.len) {
        int b = i, e, j, k, colon = -1;
        uint16_t line[ATOKWIN_NOTE_MAX];
        while (i < u.len && u.s[i] != '\n') i++;
        e = i++;                                            /* the line is u.s[b..e) */
        while (b < e && atokwin_is_space(u.s[b])) b++;
        while (e > b && atokwin_is_space(u.s[e - 1])) e--;
        if (e <= b) continue;                               /* blank */
        for (j = b, k = 0; j < e && k < ATOKWIN_NOTE_MAX; j++) {
            if ((u.s[j] == 0xff1a || u.s[j] == ':') && colon < 0) {
                while (k > 0 && atokwin_is_space(line[k - 1])) k--;
                colon = k;
            }
            line[k++] = u.s[j];
        }
        if (colon >= 0) {
            int v = colon + 1;
            while (v < k && atokwin_is_space(line[v])) v++;
            if (v >= k) continue;                           /* nothing after the colon */
        }
        atokwin_text_nl(t, 1);
        atokwin_text_add(t, line, k);
    }
    atokwin_text_clear(&u);
}

static inline void atokwin_free(AtokCands *a)
{
    int i;
    for (i = 0; i < a->n; i++) {
        free(a->s[i]);
        atokwin_text_clear(&a->remark[i]);
        atokwin_text_clear(&a->usage[i]);
        atokwin_text_clear(&a->notes[i]);
    }
    a->n = 0;
    a->cur = 0;
}

/* everything, when the context goes */
static inline void atokwin_free_all(AtokCands *a)
{
    int i;
    atokwin_free(a);
    for (i = 0; i < a->nwords; i++) atokwin_text_clear(&a->wtext[i]);
    a->nwords = 0;
    atokwin_text_clear(&a->title);
    a->shown = 0;
}

static inline void atokwin_set_cur(AtokCands *a, int on_page, int npage)
{
    if (on_page >= 1 && on_page <= npage) a->cur = on_page - 1;
    else if (on_page == 0 && a->n > npage) a->cur = npage;    /* the one numbered 0 */
    else a->cur = 0;
}

static inline void atokwin_add(AtokCands *a, const uint16_t *s, int len, const char *label)
{
    uint16_t *p;
    int k = a->n;
    if (k >= ATOKWIN_MAX) return;
    if (len < 0 || !s) len = 0;
    p = malloc(sizeof(uint16_t) * (size_t)(len + 1));
    if (!p) return;
    if (len) memcpy(p, s, sizeof(uint16_t) * (size_t)len);
    p[len] = 0;
    a->s[k] = p;
    a->len[k] = len;
    snprintf(a->label[k], sizeof(a->label[k]), "%s", label);
    a->word[k] = 0;
    memset(&a->remark[k], 0, sizeof(AtokText));
    memset(&a->usage[k], 0, sizeof(AtokText));
    memset(&a->notes[k], 0, sizeof(AtokText));
    a->n++;
}

/* the homonym usage we have for the entries of the page */
static inline void atokwin_apply_usage(AtokCands *a)
{
    int i, w;
    for (i = 0; i < a->n; i++) {
        if (!a->word[i]) continue;
        for (w = 0; w < a->nwords; w++)
            if (a->wnum[w] == a->word[i]) {
                atokwin_text_clear(&a->usage[i]);
                atokwin_text_add(&a->usage[i], a->wtext[w].s, a->wtext[w].len);
                break;
            }
    }
}

/* the annotation of entry I: remark, usage and notes, a blank line apart */
static inline void atokwin_note(const AtokCands *a, int i, AtokText *out)
{
    memset(out, 0, sizeof(*out));
    if (i < 0 || i >= a->n) return;
    atokwin_text_add(out, a->remark[i].s, a->remark[i].len);
    if (a->usage[i].len) { atokwin_text_nl(out, 2); atokwin_text_add(out, a->usage[i].s, a->usage[i].len); }
    if (a->notes[i].len) { atokwin_text_nl(out, 2); atokwin_text_add(out, a->notes[i].s, a->notes[i].len); }
}

static inline int atokwin_has_notes(const AtokCands *a)
{
    int i;
    for (i = 0; i < a->n; i++)
        if (a->remark[i].len || a->usage[i].len || a->notes[i].len) return 1;
    return 0;
}

static inline void atokwin_page(AtokCands *a, int ni, const uint32_t *iv, int ns,
                                const void *strs, atokwin_str_fn str)
{
    int i, slots, npage, zlen = 0;
    const uint16_t *z;
    if (ni < 8 || ns < 1) return;
    atokwin_free(a);
    slots = (ns - 1) / 2;
    npage = (int)iv[6];
    if (npage < 0) npage = 0;
    if (npage > slots) npage = slots;
    if (npage > ATOKWIN_MAX - 1) npage = ATOKWIN_MAX - 1;
    for (i = 0; i < npage; i++) {
        int len = 0, k = a->n;
        const uint16_t *s = str(strs, i, &len);
        char label[2] = { i < 9 ? (char)('1' + i) : '\0', '\0' };
        atokwin_add(a, s, len, label);
        if (a->n != k + 1) break;
        if (2 * slots + 1 == ns) {
            s = str(strs, slots + i, &len);
            atokwin_text_add(&a->remark[k], s, len);
        }
        if (10 + slots <= ni) a->word[k] = iv[10 + i];
    }
    npage = a->n;
    z = str(strs, ns - 1, &zlen);
    if (2 * slots + 1 == ns && z && zlen > 0) atokwin_add(a, z, zlen, "0");
    atokwin_set_cur(a, (int)iv[7], npage);
    atokwin_apply_usage(a);
    a->gen++;
}

/* the homonym usage: words, each with its lines */
static inline void atokwin_usage(AtokCands *a, int ni, const uint32_t *iv, int ns,
                                 const void *strs, atokwin_str_fn str)
{
    int nw, w, k = 0, total = 0;
    if (ni < 5) return;
    nw = (int)iv[4];
    if (nw < 0 || 5 + 2 * nw > ni) return;
    for (w = 0; w < nw; w++) total += 1 + (int)iv[5 + w];
    if (total > ns) return;
    for (w = 0; w < a->nwords; w++) atokwin_text_clear(&a->wtext[w]);
    a->nwords = 0;
    for (w = 0; w < nw; w++) {
        int lines = (int)iv[5 + w], j, len = 0;
        const uint16_t *s;
        AtokText *t;
        if (a->nwords >= ATOKWIN_WORDS) break;
        t = &a->wtext[a->nwords];
        memset(t, 0, sizeof(*t));
        for (j = 0; j <= lines; j++, k++) {
            s = str(strs, k, &len);
            if (len > 0) { atokwin_text_nl(t, 1); atokwin_text_add(t, s, len); }
        }
        a->wnum[a->nwords++] = iv[5 + nw + w];
    }
    atokwin_apply_usage(a);
    a->gen++;
}

/* the notes on a candidate: the entry whose text is the word, else the current one */
static inline void atokwin_notes(AtokCands *a, int ns, const void *strs, atokwin_str_fn str)
{
    int i, k = -1, wlen = 0, len = 0;
    const uint16_t *w, *s;
    AtokText *t;
    if (ns < 2 || a->n == 0) return;
    w = str(strs, 0, &wlen);
    for (i = 0; i < a->n && k < 0; i++)
        if (w && a->len[i] == wlen && !memcmp(a->s[i], w, sizeof(uint16_t) * (size_t)wlen)) k = i;
    if (k < 0) k = a->cur;
    if (k < 0 || k >= a->n) return;
    t = &a->notes[k];
    atokwin_text_clear(t);
    for (i = 1; i < ns; i++) {
        s = str(strs, i, &len);
        if (len > 0) atokwin_text_add_compact(t, s, len);
    }
    /* the dictionary's name (with its copyright) last: it is two lines in
     * the annotation window, and what one looks for comes first */
    atokwin_text_add_compact(t, a->title.s, a->title.len);
    a->gen++;
}

/* a draw of ATOK's window at the cursor (ATOKWIN_CAND): NI integers IV, NS strings */
static inline void atokwin_cand(AtokCands *a, int ni, const uint32_t *iv, int ns,
                                const void *strs, atokwin_str_fn str)
{
    unsigned win = iv[2] >> 24, fn = iv[2] & 0xfffu;
    int len = 0;
    const uint16_t *s;

    if (win == 0x88) {
        if (fn == 3) atokwin_usage(a, ni, iv, ns, strs, str);
        return;
    }
    if (win == 0x8c) {
        if (fn == 3 && ns >= 1) {
            s = str(strs, 0, &len);
            atokwin_text_clear(&a->title);
            atokwin_text_add(&a->title, s, len);
        } else if (fn == 4) {
            atokwin_notes(a, ns, strs, str);
        }
        return;
    }
    switch (fn) {                   /* the candidate window */
    case 1:                         /* show */
        a->shown = 1;
        break;
    case 2:                         /* hide; the page stays, as with a lookup choice */
        a->shown = 0;
        /* the homonym usage was of this reading; ATOK's numbers of the
         * words are not unique across readings */
        for (len = 0; len < a->nwords; len++) atokwin_text_clear(&a->wtext[len]);
        a->nwords = 0;
        break;
    case 3:                         /* the page */
        atokwin_page(a, ni, iv, ns, strs, str);
        break;
    case 4:                         /* the current candidate */
        if (ni < 6) break;
        atokwin_set_cur(a, (int)iv[5], a->n > 0 && a->label[a->n - 1][0] == '0' ? a->n - 1 : a->n);
        break;
    default:
        break;
    }
}

#endif
