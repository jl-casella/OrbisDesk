/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Included in Wine ntdll/unix/system.c after its logical topology builders.
 * PS4 Jaguar has one package, one NUMA node and no SMT. CPU numbers here are
 * Wine's contiguous title-visible CPUs, already established in init_cpu_info.
 * Cache geometry/sharing comes from AMD's deterministic-cache CPUID leaf.
 * Reject unknown CPU layouts instead of manufacturing a topology for them.
 */
static NTSTATUS create_logical_proc_info(void)
{
    unsigned int regs[4], max_ext, family, physical, logical, count, i, sub, sharing, start;
    ULONG_PTR all_mask, mask;
    CACHE_DESCRIPTOR cache;
    ULONGLONG bytes;

    do_cpuid( 0, 0, regs );
    if (regs[1] != 0x68747541 || regs[3] != 0x69746e65 || regs[2] != 0x444d4163)
        return STATUS_NOT_SUPPORTED; /* AuthenticAMD */
    do_cpuid( 1, 0, regs );
    family = (regs[0] >> 8) & 15;
    if (family == 15) family += (regs[0] >> 20) & 255;
    logical = (regs[1] >> 16) & 255;
    if (family != 0x16) return STATUS_NOT_SUPPORTED;
    do_cpuid( 0x80000000, 0, regs );
    max_ext = regs[0];
    if (max_ext < 0x8000001d) return STATUS_NOT_SUPPORTED;
    do_cpuid( 0x80000008, 0, regs );
    physical = (regs[2] & 255) + 1;
    count = peb->NumberOfProcessors;
    if (!count || count > physical || count > sizeof(ULONG_PTR) * 8 ||
        !logical || logical != physical) return STATUS_NOT_SUPPORTED;
    all_mask = ~(ULONG_PTR)0 >> (sizeof(ULONG_PTR) * 8 - count);

    /* Validate CPUID cache descriptors before publishing any records. */
    for (sub = 0; sub < 32; ++sub)
    {
        do_cpuid( 0x8000001d, sub, regs );
        if (!(regs[0] & 31)) break;
        if ((regs[0] & 31) > 3 || !((regs[0] >> 5) & 7)) return STATUS_NOT_SUPPORTED;
        sharing = ((regs[0] >> 14) & 4095) + 1;
        if ((sharing & (sharing - 1)) || sharing > physical ||
            (!(regs[0] & (1u << 9)) && (regs[1] >> 22) + 1 > 255))
            return STATUS_NOT_SUPPORTED;
        bytes = (ULONGLONG)((regs[1] >> 22) + 1) * (((regs[1] >> 12) & 1023) + 1) *
                ((regs[1] & 4095) + 1);
        if (bytes > 0xffffffffu || (ULONGLONG)regs[2] + 1 > 0xffffffffu / bytes)
            return STATUS_NOT_SUPPORTED;
    }
    if (!sub || sub == 32) return STATUS_NOT_SUPPORTED;

    for (i = 0; i < count; ++i)
        if (!logical_proc_info_add_by_id( RelationProcessorCore, i, (ULONG_PTR)1 << i ))
            return STATUS_NO_MEMORY;
    if (!logical_proc_info_add_by_id( RelationProcessorPackage, 0, all_mask ) ||
        !logical_proc_info_add_numa_node( all_mask, 0 ) ||
        !logical_proc_info_add_group( count, all_mask )) return STATUS_NO_MEMORY;

    for (i = 0; i < sub; ++i)
    {
        do_cpuid( 0x8000001d, i, regs );
        sharing = ((regs[0] >> 14) & 4095) + 1;
        memset( &cache, 0, sizeof(cache) );
        cache.Level = (regs[0] >> 5) & 7;
        cache.Associativity = (regs[0] & (1u << 9)) ? 255 : (regs[1] >> 22) + 1;
        cache.LineSize = (regs[1] & 4095) + 1;
        cache.Size = (ULONGLONG)((regs[1] >> 22) + 1) * (((regs[1] >> 12) & 1023) + 1) *
                     ((regs[1] & 4095) + 1) * ((ULONGLONG)regs[2] + 1);
        switch (regs[0] & 31)
        {
        case 1: cache.Type = CacheData; break;
        case 2: cache.Type = CacheInstruction; break;
        default: cache.Type = CacheUnified; break;
        }
        for (start = 0; start < count; start += sharing)
        {
            unsigned int end = min( start + sharing, count );
            mask = (~(ULONG_PTR)0 >> (sizeof(ULONG_PTR) * 8 - (end - start))) << start;
            if (!logical_proc_info_add_cache( mask, &cache )) return STATUS_NO_MEMORY;
        }
    }
    return STATUS_SUCCESS;
}
