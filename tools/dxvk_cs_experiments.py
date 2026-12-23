#!/usr/bin/env python3
# SPDX-License-Identifier: Zlib
"""Context-checked experiments for the pinned DXVK, retaining original licences."""
from pathlib import Path
from dxvk_parallel import once

def patch(source):
    source=Path(source)
    def edit(relative, fn):
        p=source/relative;p.write_text(fn(p.read_text()))
    def adapter_header(s):
        s=once(s,'#include "dxvk_device_info.h"','#include "../util/thread.h"\n#include "../util/util_env.h"\n#include "pw_cs_format_cache.h"\n#include "dxvk_device_info.h"')
        return once(s,'    DxvkInstance*           m_instance  = nullptr;', '    mutable PwCsFormatCache<DxvkFormatLimits, dxvk::mutex> m_pwFormatCache;\n    const bool m_pwFormatCacheOn = env::getEnvVar("PW_CS_FORMAT_CACHE") == "1";\n    DxvkInstance*           m_instance  = nullptr;')
    edit('src/dxvk/dxvk_adapter.h',adapter_header)
    def adapter(s):
        s=once(s,'#include "dxvk_adapter.h"','#include "pw_cs_dxvk_trace.h"\n#include "dxvk_adapter.h"')
        signature='''  std::optional<DxvkFormatLimits> DxvkAdapter::getFormatLimits(
    const DxvkFormatQuery&          query) const {'''
        s=once(s,signature,signature+'''
    PwCsScope scope(4);
    const std::array<uint64_t, 6> key = { uint64_t(query.format), uint64_t(query.type),
      uint64_t(query.tiling), uint64_t(query.usage), uint64_t(query.flags), uint64_t(query.handleType) };
    std::optional<DxvkFormatLimits> cached;
    if (m_pwFormatCacheOn && m_pwFormatCache.find(key, cached)) {
      pwCsFormat(true);
      return cached;
    }''')
        s=once(s,'''    if (vr != VK_SUCCESS)
      return std::nullopt;

    DxvkFormatLimits result''','''    pwCsFormat(false);
    if (vr != VK_SUCCESS) {
      if (m_pwFormatCacheOn && vr == VK_ERROR_FORMAT_NOT_SUPPORTED)
        m_pwFormatCache.insert(key, std::nullopt);
      return std::nullopt;
    }

    DxvkFormatLimits result''')
        return once(s,'''    result.externalFeatures = externalProperties.externalMemoryProperties.externalMemoryFeatures;
    return result;''','''    result.externalFeatures = externalProperties.externalMemoryProperties.externalMemoryFeatures;
    if (m_pwFormatCacheOn) m_pwFormatCache.insert(key, result);
    return result;''')
    edit('src/dxvk/dxvk_adapter.cpp',adapter)
    def cs(s):
        s=once(s,'#include "dxvk_cs.h"','#include "dxvk_cs.h"\n#include "pw_cs_dxvk_trace.h"')
        s=once(s,'    env::setThreadName("dxvk-cs");','    env::setThreadName("dxvk-cs");\n    pwCsIdentity();')
        s=once(s,'            m_waiting = true;','            PwCsScope idleScope(10);\n            m_waiting = true;')
        s=once(s,'          entry.chunk->executeAll(m_context.ptr());','          { PwCsScope scope(0); entry.chunk->executeAll(m_context.ptr()); }')
        s=once(s,'            std::lock_guard lock(m_counterMutex);','            PwCsScope scope(1);\n            std::lock_guard lock(m_counterMutex);')
        s=once(s,'          entry.chunk = DxvkCsChunkRef();','          { PwCsScope scope(2); entry.chunk = DxvkCsChunkRef(); }')
        s=once(s,'    } catch (const DxvkError& e) {','      if (pwCsTrace()) pwCsTimes().report();\n    } catch (const DxvkError& e) {')
        return s
    edit('src/dxvk/dxvk_cs.cpp',cs)
    def device(s):
        s='#include "../dxvk/pw_cs_dxvk_trace.h"\n'+s
        old='''    if (m_flushTracker.considerFlush(FlushType, chunkId, submissionId))
      Flush();'''
        new='''    PwCsScope scope(3);
    bool flush = m_flushTracker.considerFlush(FlushType, chunkId, submissionId);
    if (pwCsTrace() && uint32_t(FlushType) < 4) {
      auto& t = pwCsTimes(); t.flushRequests[uint32_t(FlushType)]++;
      t.flushSubmits[uint32_t(FlushType)] += flush; t.chunk=chunkId; t.complete=submissionId;
      if (t.flushRequests[uint32_t(FlushType)]==1 || !(t.flushRequests[uint32_t(FlushType)]%64))
        Logger::info(str::format("PWCSFLUSH version=1 reason=",uint32_t(FlushType),
          " calls=",t.flushRequests[uint32_t(FlushType)]," submits=",t.flushSubmits[uint32_t(FlushType)],
          " last_chunk=",chunkId," last_complete=",submissionId," cumulative=1"));
    }
    if (flush) Flush();'''
        return once(s,old,new)
    edit('src/d3d9/d3d9_device.cpp',device)
    def flush(s):
        s='#include "util_env.h"\n'+s
        # Only the weak throughput heuristic changes. Empty, explicit, strong,
        # synchronization and pending stronger hints use upstream decisions.
        return once(s,'        if (chunkCount < 2 * minChunkCount)', '''        static const bool pwWeak = env::getEnvVar("PW_CS_WEAK_FLUSH") == "1";
        if (chunkCount < (pwWeak ? 4 : 2) * minChunkCount)''')
    edit('src/util/util_flush.cpp',flush)
    def context(s):
        import re
        s='#include "pw_cs_dxvk_trace.h"\n'+s
        for name,phase in (('drawGeneric',5),('commitGraphicsState',6),('updateResourceBindings',7),('copyBuffer',8),('flushCommandList',9)):
            pattern=r'(\bDxvkContext::'+name+r'\([^{}]*\)\s*\{)'
            if len(re.findall(pattern,s))!=1:raise ValueError('DXVK scope context mismatch: '+name)
            s=re.sub(pattern,lambda m:m[0]+'\n    PwCsScope scope('+str(phase)+');',s)
        return s
    edit('src/dxvk/dxvk_context.cpp',context)
