/* SPDX-License-Identifier: Zlib */
#pragma once
#include <chrono>
#include "../util/util_env.h"
#include "../util/log/log.h"
#ifdef _WIN32
#include <windows.h>
#endif
namespace dxvk {
inline bool pwCsTrace() { static const bool on = env::getEnvVar("PW_CS_TRACE") == "1"; return on; }
struct PwCsTimes {
  uint64_t count[11] = {}, ns[11] = {}, formats[2] = {}, flushRequests[4] = {}, flushSubmits[4] = {};
  uint64_t chunk = 0, complete = 0;
  void report() {
#ifdef _WIN32
    auto tid = GetCurrentThreadId();
#else
    auto tid = 0;
#endif
    for (unsigned i = 0; i < 11; i++)
      Logger::info(str::format("PWCSCOPE version=1 tid=", tid, " phase=", i,
        " calls=", count[i], " elapsed_ns=", ns[i], " cumulative=1 inclusive=1"));
    Logger::info(str::format("PWCSFORMAT version=1 tid=", tid, " hits=", formats[1], " misses=", formats[0], " cumulative=1"));
    for (unsigned i = 0; i < 4; i++)
      Logger::info(str::format("PWCSFLUSH version=1 tid=", tid, " reason=", i,
        " calls=", flushRequests[i], " submits=", flushSubmits[i], " last_chunk=", chunk,
        " last_complete=", complete, " cumulative=1"));
  }
};
inline PwCsTimes& pwCsTimes() { static thread_local PwCsTimes times; return times; }
inline void pwCsFormat(bool hit) {
  if (!pwCsTrace()) return;
  auto& t = pwCsTimes(); t.formats[hit]++;
  uint64_t total=t.formats[0]+t.formats[1];
  if (total==1 || !(total%64)) {
#ifdef _WIN32
    auto tid=GetCurrentThreadId();
#else
    auto tid=0;
#endif
    Logger::info(str::format("PWCSFORMAT version=1 tid=",tid," hits=",t.formats[1]," misses=",t.formats[0]," cumulative=1"));
  }
}
class PwCsScope {
  bool on; unsigned phase; std::chrono::steady_clock::time_point start;
public:
  explicit PwCsScope(unsigned p) : on(pwCsTrace()), phase(p) {
    if (on) start = std::chrono::steady_clock::now();
  }
  ~PwCsScope() {
    if (!on) return;
    auto& t = pwCsTimes(); t.count[phase]++;
    t.ns[phase] += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    if (phase == 0 && !(t.count[0] % 1024)) t.report();
  }
};
inline void pwCsIdentity() {
  if (!pwCsTrace()) return;
#ifdef _WIN32
  HMODULE module = nullptr; char path[512] = {};
  GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
    reinterpret_cast<LPCSTR>(&pwCsIdentity), &module);
  GetModuleFileNameA(module, path, sizeof(path));
  Logger::info(str::format("PWCSIDENT version=1 tid=", GetCurrentThreadId(), " role=dxvk-cs module=", path, " base=", module));
#endif
}
}
