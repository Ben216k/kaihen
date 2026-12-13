/* SPDX-License-Identifier: GPL-2.0-only */
/* Minimal newlib lock types so host tests can include libnx headers. The
 * tests never use the locks. */
#pragma once
typedef unsigned int _LOCK_T;
typedef struct {
    unsigned int lock;
    unsigned int thread_tag;
    unsigned int counter;
} _LOCK_RECURSIVE_T;
