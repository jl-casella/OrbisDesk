/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_PARALLEL_PERF_H
#define PW_PARALLEL_PERF_H
#ifndef PW_PARALLEL_FILE
#define PW_PARALLEL_FILE "/data/orbisdesk/parallel-experiments.txt"
#endif
#define PW_PARALLEL_OBJECTS 1u
#define PW_PARALLEL_CS_WAKE 2u
void pw_parallel_configure(void);
unsigned pw_parallel_flags(void);
#endif
