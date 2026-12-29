/* SPDX-License-Identifier: MIT */
#ifndef PW_PERF_DEFAULTS_H
#define PW_PERF_DEFAULTS_H
/* Product policy. Explicit control files can turn every path off again.
 * Diagnostic traces remain opt-in; saved presentation preferences are preserved. */
#define PW_DEFAULT_GPU_FLAGS 31u
#define PW_DEFAULT_CPU_FLAGS 7u
#define PW_DEFAULT_PARALLEL_FLAGS 3u
#define PW_DEFAULT_CS_FLAGS 7u
#define PW_DEFAULT_PERF_TRACE 0
#define PW_DEFAULT_VK_BATCH_STAGE 1 /* 32-bit winevulkan, tools/wine_vk_batch_stage.py */
#define PW_DEFAULT_FAST_QPC 1 /* 64-bit ntdll.dll, platform/ps4/pw_qpc64.inc.c */
#define PW_DEFAULT_VK_BATCH_RUN 1 /* 32-bit winevulkan, tools/wine_vk_batch_run.py */
#endif
