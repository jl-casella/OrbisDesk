/* SPDX-License-Identifier: Zlib */
#pragma once
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
/* Per-adapter bounded FIFO. No driver call under the cache lock. Duplicate
 * concurrent misses are harmless; only deterministic results are inserted. */
template<class Value, class Mutex, size_t Capacity = 128>
class PwCsFormatCache {
  using Key = std::array<uint64_t, 6>;
  struct Entry { Key key; std::optional<Value> value; };
  mutable Mutex mutex;
  std::array<std::optional<Entry>, Capacity> entries;
  size_t next = 0;
public:
  bool find(const Key& key, std::optional<Value>& result) const {
    std::lock_guard<Mutex> lock(mutex);
    for (const auto& e : entries)
      if (e && e->key == key) { result = e->value; return true; }
    return false;
  }
  void insert(const Key& key, const std::optional<Value>& result) {
    std::lock_guard<Mutex> lock(mutex);
    for (const auto& e : entries) if (e && e->key == key) return;
    entries[next] = Entry{key, result}; next = (next + 1) % Capacity;
  }
};
