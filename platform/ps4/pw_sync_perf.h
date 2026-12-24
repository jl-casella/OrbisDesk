/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_SYNC_PERF_H
#define PW_SYNC_PERF_H
#include <stdint.h>
#define PW_SYNC_ATOMIC 1u
#define PW_SYNC_DEFER 2u
#define PW_SYNC_PE 4u
#define PW_SYNC_INFO_CLASS 0x50574653u
#define PW_SYNC_CLEAN_CLASS 0x50574654u
#define PW_SYNC_ABI 1u
#define PW_SYNC_MAGIC UINT64_C(0x505753594e435031)
#define PW_SYNC_MAX 64u
#ifndef PW_SYNC_PERF_FILE
#define PW_SYNC_PERF_FILE "/data/orbisdesk/cpu-sync-experiments.txt"
#endif
enum {PW_PE_WAIT=1,PW_PE_EVENT_SET,PW_PE_EVENT_RESET,PW_PE_MUTEX_RELEASE,PW_PE_SEM_RELEASE};
struct pw_pe_sync_context {
    uint64_t magic;
    uint32_t abi,size,flags,reserved;
    uint64_t cookie,native_tid,leaf,calls,hits,fallbacks,cleanups;
};
struct pw_pe_sync_request {
    uint32_t op,count,all,owner;
    uint64_t handles[PW_SYNC_MAX];
    uint32_t argument,status,cleanup_count,reserved;
    uint32_t cleanup[PW_SYNC_MAX];
    uint64_t deferred;
};
_Static_assert(sizeof(struct pw_pe_sync_context)==80,"PE sync context ABI");
_Static_assert(sizeof(struct pw_pe_sync_request)==808,"PE sync request ABI");
void pw_sync_perf_configure(void);
unsigned pw_sync_perf_flags(void);
int pw_sync_perf_defer(unsigned bits);
void *pw_sync_pe_context(void);
int pw_sync_pe_cleanup(struct pw_pe_sync_request *request);
void pw_sync_pe_report(unsigned tid);
#endif
