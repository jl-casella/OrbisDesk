/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_CPU_DIAG_H
#define PW_CPU_DIAG_H
#include <stdint.h>
#define PW_CPU_DETAIL_FILE "/data/orbisdesk/cpu-detail.txt"
int pw_cpu_diag_enabled(void);
uint64_t pw_cpu_diag_clock(void);
void pw_cpu_diag_lock_begin(void);
void pw_cpu_diag_lock_masked(void);
void pw_cpu_diag_lock_waiting(void);
void pw_cpu_diag_lock_acquired(void);
void pw_cpu_diag_lock_releasing(void);
void pw_cpu_diag_lock_done(void);
#endif
