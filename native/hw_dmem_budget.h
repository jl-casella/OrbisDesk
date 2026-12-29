/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The kernel's limit on a game's direct memory, for the "Extra 700 MB of RAM patch" (docs/MINIPOOL_MEMORY.md).
 *
 * On the base PS4 tested (firmware 9.00) the two pools a game can then use, its own (/dev/dmem1, 4608 MB) and the
 * mini-app's (/dev/dmem0, 768 MB, tools/vk-h0/patch-crema-minipool.py), are counted together and stopped at about
 * 4607 MB, so borrowing from dmem0 gained nothing. libkernel's sceKernelSetGameDirectMemoryLimit is a write of
 * kern.dmem.game_budget_limit; after writing 4608 + 768 MB there, a game reached the app's whole budget, 5248 MB.
 *
 * The sysctl is write-only (a read answers EINVAL). Writing 4608 MB back was refused too, so nothing here restores it.
 * Writing needs root. It is done once per start, right after GoldHEN's jailbreak leaves the title at uid 0 and before
 * pw_hw_jailbreak goes back to the app's user (W228), so nothing here changes the user. The calls are passed in, so a
 * host test can run this. */
#ifndef HW_DMEM_BUDGET_H
#define HW_DMEM_BUDGET_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HW_DMEM_GAME_BYTES  (4608ULL << 20)  /* what a base PS4 title is told it has */
#define HW_DMEM_LIMIT_BYTES (HW_DMEM_GAME_BYTES + (768ULL << 20))  /* plus dmem0 */

struct hw_dmem_ops
{
    int (*sysctl)(const int *,unsigned int,void *,size_t *,const void *,size_t);
    int (*error)(void);   /* errno of a failed sysctl */
};

/* Writes the limit and describes the outcome in line. model is sceKernelIsAuthenticNeo (0: base PS4) and dmem is
 * sceKernelGetDirectMemorySize: any other console is left alone. 1 when the kernel took the value. */
static int hw_dmem_budget_raise(const struct hw_dmem_ops *ops,int model,uint64_t dmem,char *line,size_t size)
{
    static const char name[]="kern.dmem.game_budget_limit";
    const int name2oid[2]={0,3};  /* CTL_SYSCTL, CTL_SYSCTL_NAME2OID */
    int oid[24];size_t bytes=sizeof(oid);uint64_t limit=HW_DMEM_LIMIT_BYTES;
    if(model!=0||dmem!=HW_DMEM_GAME_BYTES) {
        snprintf(line,size,"skipped: untested console neo=%d dmem=%llu",model,(unsigned long long)dmem);
        return 0;
    }
    int failed=ops->sysctl(name2oid,2,oid,&bytes,name,strlen(name));
    const char *step="name";
    if(!failed) {
        step="write";
        failed=ops->sysctl(oid,(unsigned)(bytes/sizeof(oid[0])),NULL,NULL,&limit,sizeof(limit));
    }
    const int error=failed?ops->error():0;
    snprintf(line,size,"%s limit_mb=%llu step=%s errno=%d",failed?"not raised":"raised",
             (unsigned long long)(limit>>20),step,error);
    return !failed;
}
#endif
