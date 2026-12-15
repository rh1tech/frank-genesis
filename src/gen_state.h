/*
 * frank-genesis — save states to and from a file on the card (gen_state.c).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>

#include "ff.h"

/* the whole machine into f (open for writing) */
bool gen_state_save(FIL *f);
/* the machine from f (open for reading, from its start) */
bool gen_state_load(FIL *f);
