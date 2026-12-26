/* SPDX-License-Identifier: MIT */
#ifndef PW_PERF_EXPERIMENTS_H
#define PW_PERF_EXPERIMENTS_H
#include <stdint.h>
enum pw_exp_flag {
    PW_EXP_SUBMIT_BATCH=1, PW_EXP_COPY_COALESCE=2, PW_EXP_STREAM_UPDATES=4,
    PW_EXP_UPLOAD_ONION=8, PW_EXP_WAIT_SPIN=16,
    PW_EXP_PIPE_SWITCH=32, PW_EXP_RASTER_8RB=64,
    PW_EXP_FAST_QPC=128, /* the 64-bit ntdll.dll, through PW_FAST_QPC_HZ; the graphics backend ignores it */
    PW_EXP_ALL=255
};
enum pw_exp_metric {
    PW_EXP_SUBMIT, PW_EXP_GNM, PW_EXP_QUEUE, PW_EXP_WAIT, PW_EXP_COPY,
    PW_EXP_REGIONS, PW_EXP_UPDATE, PW_EXP_ALLOC, PW_EXP_ONION, PW_EXP_BARRIER,
    PW_EXP_PIPE, PW_EXP_PIPE_PART, PW_EXP_METRICS
};
int pw_exp_enabled(unsigned flag);
uint64_t pw_exp_clock(void); /* zero, without reading the clock, when diagnostics are off */
void pw_exp_event(unsigned metric, uint64_t work, uint64_t elapsed_ns);
void pw_exp_frame(void);
void pw_exp_flush(const char *reason);
int pw_exp_limit(int fallback);
int pw_exp_fg(int fallback);
#endif
