#!/usr/bin/env python3
# SPDX-License-Identifier: Zlib
"""Context-checked adaptations of pinned DXVK 2.7.1 CS queue, original zlib licence."""
from pathlib import Path
def once(text,old,new):
    if text.count(old)!=1:raise ValueError('DXVK parallel context mismatch: '+old[:100])
    return text.replace(old,new)
def patch(source):
    source=Path(source);cpp=source/'src/dxvk/dxvk_cs.cpp';hdr=source/'src/dxvk/dxvk_cs.h';c=cpp.read_text();h=hdr.read_text()
    h=once(h,'    DxvkCsChunkQueue            m_queueOrdered;', '''    // Frozen per device; no global TLS/cache lifetime across Wine guests.
    const bool m_coalesceWake = [] {
      auto value = env::getEnvVar("PW_PARALLEL_FLAGS");
      return value.empty() || value == "2" || value == "3";
    }();
    const bool m_traceWake = env::getEnvVar("ORBIS_PERF_TRACE") == "1";
    bool m_waiting = false; // protected by m_mutex, like the queue predicate
    uint64_t m_notifications = 0, m_suppressed = 0;
    bool queueWakeNeeded() {
      if (!m_coalesceWake) { if (m_traceWake) ++m_notifications; m_condOnAdd.notify_one(); return false; }
      if (m_waiting) { m_waiting = false; if (m_traceWake) ++m_notifications; return true; }
      if (m_traceWake) ++m_suppressed; return false;
    }

    DxvkCsChunkQueue            m_queueOrdered;''')
    c=once(c,'    m_thread.join();','''    m_thread.join();
    if (m_traceWake) Logger::info(str::format("PWDXVKPAR version=1 cs_wake=", m_coalesceWake,
      " notifications=", m_notifications, " suppressed=", m_suppressed,
      " ordered=", m_seqOrdered.load(), " high=", m_seqHighPrio.load()));''')
    c=once(c,'''    uint64_t seq;

    { std::unique_lock<dxvk::mutex> lock(m_mutex);''','''    uint64_t seq;
    bool wake = false;

    { std::unique_lock<dxvk::mutex> lock(m_mutex);''')
    c=once(c,'''      m_condOnAdd.notify_one();
    }
\x20\x20\x20\x20
    return seq;''','''      wake = queueWakeNeeded();
    }
    if (wake) m_condOnAdd.notify_one();

    return seq;''')
    c=once(c,'    uint64_t timeline = 0u;','    uint64_t timeline = 0u;\n    bool wake = false;')
    c=once(c,'''      m_condOnAdd.notify_one();

      if (queue''','''      wake = queueWakeNeeded();

      if (queue''')
    c=once(c,'''    if (synchronize) {
      std::unique_lock''','''    if (wake) m_condOnAdd.notify_one();
    if (synchronize) {
      std::unique_lock''')
    c=once(c,'''            m_condOnAdd.wait(lock, [&] {
              return pred();
            });''','''            m_waiting = true;
            m_condOnAdd.wait(lock, [&] {
              return pred();
            });
            m_waiting = false;''')
    cpp.write_text(c);hdr.write_text(h)
