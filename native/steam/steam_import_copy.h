// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbisdesk {

struct ImportFile {
  std::string relative;
  std::uint64_t size = 0;
};

struct ImportCopyPlan {
  std::string source_root;
  std::vector<ImportFile> files;
  std::vector<std::string> directories;
};

struct ImportCopyFailure {
  std::string step;
  std::string path;
  int error = 0;
};

// Copy into managed storage without changing the source. A matching interrupted copy resumes after its
// existing bytes are compared with the source. Existing unrelated data is never overwritten.
bool CopyImportedGame(const ImportCopyPlan& plan, const std::string& destination, ImportCopyFailure* failure,
                      const std::function<bool(std::uint64_t, std::uint64_t)>& progress = {});

}  // namespace orbisdesk
