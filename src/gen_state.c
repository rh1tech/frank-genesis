/*
 * frank-genesis — save states: the store behind Gwenesis's
 * saveGwenesisState* calls (gwenesis_savestate.h), which each part of the
 * core makes for its own registers and memories.
 *
 * Saving writes records straight to the file: a section name, a tag, a
 * length, the bytes. Loading reads the whole file into PSRAM first, and
 * each Get finds its section and tag there, so a part that saves a tag
 * another version does not have just keeps what it has.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "gen_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frank/platform.h"
#include "gwenesis_savestate.h"

#define MAGIC "GENSTATE1"
#define NAME_MAX 32

struct SaveState {
    char section[NAME_MAX];
};

static SaveState st;
static FIL *wf;                 /* saving: the file */
static bool w_ok;
static uint8_t *rbuf;           /* loading: the file, PSRAM */
static uint32_t rlen;

/* ---- saving ---- */

static void put(const void *p, uint32_t n) {
    UINT got = 0;
    if (w_ok && (f_write(wf, p, n, &got) != FR_OK || got != n)) w_ok = false;
}

static void put_name(const char *s) {
    uint8_t n = (uint8_t)strnlen(s, NAME_MAX - 1);
    put(&n, 1);
    put(s, n);
}

SaveState *saveGwenesisStateOpenForWrite(const char *name) {
    snprintf(st.section, sizeof st.section, "%s", name);
    return &st;
}

void saveGwenesisStateSetBuffer(SaveState *s, const char *tag, void *buf, int len) {
    if (!wf) return;
    put_name(s->section);
    put_name(tag);
    uint32_t n = (uint32_t)len;
    put(&n, 4);
    put(buf, n);
}

void saveGwenesisStateSet(SaveState *s, const char *tag, int value) {
    saveGwenesisStateSetBuffer(s, tag, &value, sizeof value);
}

bool gen_state_save(FIL *f) {
    wf = f;
    w_ok = true;
    put(MAGIC, sizeof MAGIC);
    gwenesis_save_state();
    wf = NULL;
    return w_ok;
}

/* ---- loading ---- */

SaveState *saveGwenesisStateOpenForRead(const char *name) {
    snprintf(st.section, sizeof st.section, "%s", name);
    return &st;
}

/* the record's data and length, or NULL */
static const uint8_t *find(const char *section, const char *tag, uint32_t *len) {
    uint32_t at = sizeof MAGIC;
    const size_t sl = strlen(section), tl = strlen(tag);
    while (at + 6 <= rlen) {
        const uint8_t *p = rbuf + at;
        const uint8_t ns = p[0];
        const uint8_t *sn = p + 1;
        const uint8_t nt = p[1 + ns];
        const uint8_t *tn = p + 2 + ns;
        uint32_t n;
        memcpy(&n, p + 2 + ns + nt, 4);
        const uint8_t *data = p + 6 + ns + nt;
        if ((uint32_t)(data - rbuf) + n > rlen) break;
        if (ns == sl && nt == tl && !memcmp(sn, section, sl) && !memcmp(tn, tag, tl)) {
            *len = n;
            return data;
        }
        at = (uint32_t)(data - rbuf) + n;
    }
    return NULL;
}

void saveGwenesisStateGetBuffer(SaveState *s, const char *tag, void *buf, int len) {
    uint32_t n;
    const uint8_t *d = rbuf ? find(s->section, tag, &n) : NULL;
    if (!d) {
        printf("state: no %s/%s\n", s->section, tag);
        return;
    }
    memcpy(buf, d, n < (uint32_t)len ? n : (uint32_t)len);
}

int saveGwenesisStateGet(SaveState *s, const char *tag) {
    int v = 0;
    saveGwenesisStateGetBuffer(s, tag, &v, sizeof v);
    return v;
}

bool gen_state_load(FIL *f) {
    const uint32_t n = (uint32_t)f_size(f);
    if (n < sizeof MAGIC) return false;
    uint8_t *b = frank_psram_malloc(n);
    if (!b) return false;
    UINT got = 0;
    bool ok = f_read(f, b, n, &got) == FR_OK && got == n && !memcmp(b, MAGIC, sizeof MAGIC);
    if (ok) {
        rbuf = b, rlen = n;
        gwenesis_load_state();
        rbuf = NULL, rlen = 0;
    }
    free(b);
    return ok;
}
