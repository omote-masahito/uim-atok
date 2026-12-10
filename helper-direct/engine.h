/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* engine.h - what engine.c and iiimp.c need of each other */
#ifndef UIM_ATOK_ENGINE_H
#define UIM_ATOK_ENGINE_H

#include <poll.h>
#include "SunIM.h"

/* an input context of the language engine (engine.c) */
typedef struct Ctx EngCtx;

/* For the IIIMP clients (iiimp.c).  OWNER and IC come back in
 * iiimp_aux_out() when the engine has something for an auxiliary object. */
EngCtx *eng_ctx_new(void *owner, int ic, const char **why);
void eng_ctx_free(EngCtx *c);
void eng_ctx_key(EngCtx *c, int code, int ch, int mod);
void eng_ctx_trigger(EngCtx *c, int on);
void eng_ctx_focus(EngCtx *c, int on);
void eng_ctx_reset(EngCtx *c);
void eng_ctx_aux_set(EngCtx *c, IMAuxDrawCallbackStruct *values);
/* the engine's answer, or NULL; it is the engine's until eng_ctx_aux_get_done() */
IMAuxDrawCallbackStruct *eng_ctx_aux_get(EngCtx *c, IMAuxDrawCallbackStruct *values);
void eng_ctx_aux_get_done(EngCtx *c);
const char *eng_le_name(void);          /* "atokx3" */
void eng_log(const char *fmt, ...);
int eng_trace(void);                    /* --trace-aux given */

enum { ENG_AUX_START, ENG_AUX_DRAW, ENG_AUX_DONE };
void iiimp_aux_out(void *owner, int ic, int what, const IMAuxDrawCallbackStruct *a);
void iiimp_commit_out(void *owner, int ic, const UTFCHAR *s, int len);

int iiimp_listen(const char *rtdir);    /* 0: could not */
int iiimp_nclients(void);
int iiimp_poll_add(struct pollfd *pfd, int max);
void iiimp_poll_done(const struct pollfd *pfd, int n);
void iiimp_close(void);

#endif
