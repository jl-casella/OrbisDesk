/* SPDX-License-Identifier: MIT */
#ifndef PW_PERF_DEFAULTS_H
#define PW_PERF_DEFAULTS_H
/* Product policy. Explicit control files can turn every path off again.
 * PE fast synchronization remains separate until it shares the lane protocol. */
#define PW_DEFAULT_GPU_FLAGS 31u
#define PW_DEFAULT_CPU_FLAGS 3u
#define PW_DEFAULT_PARALLEL_FLAGS 3u
#define PW_DEFAULT_PERF_TRACE 0
#endif
