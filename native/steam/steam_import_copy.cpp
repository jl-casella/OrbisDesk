// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam_import_copy.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <dirent.h>
#include <map>
#include <set>

namespace orbisdesk {
namespace {

constexpr std::size_t kCopyBufferSize = 256 * 1024;
constexpr const char* kStateSuffix = ".orbisdesk-import-state";

void Fail(ImportCopyFailure* failure, const char* step, const std::string& path, int error = errno) {
  if (!failure) return;
  failure->step = step;
  failure->path = path;
  failure->error = error ? error : EIO;
}

bool SafeRelativePath(const std::string& path) {
  if (path.empty() || path.front() == '/' || path.find('\\') != std::string::npos || path.find(':') != std::string::npos)
    return false;
  std::size_t start = 0;
  while (start < path.size()) {
    const std::size_t slash = path.find('/', start);
    const std::size_t end = slash == std::string::npos ? path.size() : slash;
    const std::string part = path.substr(start, end - start);
    if (part.empty() || part == "." || part == "..") return false;
    start = end + 1;
  }
  return path.back() != '/';
}

bool ReadExact(int fd, char* data, std::size_t size, std::size_t* read_bytes) {
  *read_bytes = 0;
  while (*read_bytes < size) {
    const ssize_t n = read(fd, data + *read_bytes, size - *read_bytes);
    if (n < 0 && errno == EINTR) continue;
    if (n == 0) errno = EIO;
    if (n <= 0) return false;
    *read_bytes += static_cast<std::size_t>(n);
  }
  return true;
}

bool SamePrefix(const std::string& source, const std::string& target, std::uint64_t length,
                std::vector<char>* source_buffer, std::vector<char>* target_buffer, ImportCopyFailure* failure) {
  const int in = open(source.c_str(), O_RDONLY | O_NOFOLLOW);
  if (in < 0) {
    Fail(failure, "open source", source);
    return false;
  }
  const int out = open(target.c_str(), O_RDONLY | O_NOFOLLOW);
  if (out < 0) {
    const int error = errno;
    close(in);
    Fail(failure, "open partial copy", target, error);
    return false;
  }

  std::uint64_t left = length;
  bool same = true;
  while (left) {
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(left, source_buffer->size()));
    std::size_t got = 0;
    if (!ReadExact(in, source_buffer->data(), want, &got)) {
      Fail(failure, "read source for verification", source, errno ? errno : EIO);
      same = false;
      break;
    }
    if (!ReadExact(out, target_buffer->data(), want, &got)) {
      Fail(failure, "read destination for verification", target, errno ? errno : EIO);
      same = false;
      break;
    }
    if (memcmp(source_buffer->data(), target_buffer->data(), want)) {
      Fail(failure, "verify existing destination bytes", target, EILSEQ);
      same = false;
      break;
    }
    left -= want;
  }
  const int in_error = close(in), out_error = close(out);
  if (same && in_error) {
    Fail(failure, "close source after verification", source);
    same = false;
  }
  if (same && out_error) {
    Fail(failure, "close destination after verification", target);
    same = false;
  }
  return same;
}

bool CheckPartialTree(const std::string& source_root, const std::string& destination, const std::string& relative,
                      const std::map<std::string, std::uint64_t>& files, const std::set<std::string>& directories,
                      std::vector<char>* source_buffer, std::vector<char>* target_buffer,
                      ImportCopyFailure* failure) {
  const std::string path = relative.empty() ? destination : destination + "/" + relative;
  DIR* dir = opendir(path.c_str());
  if (!dir) {
    Fail(failure, "open existing destination", relative.empty() ? destination : relative);
    return false;
  }
  bool ok = true;
  for (;;) {
    errno = 0;
    dirent* entry = readdir(dir);
    if (!entry) {
      if (errno) {
        Fail(failure, "read existing destination", relative.empty() ? destination : relative);
        ok = false;
      }
      break;
    }
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    const std::string child = relative.empty() ? name : relative + "/" + name;
    struct stat st {};
    if (lstat((destination + "/" + child).c_str(), &st)) {
      Fail(failure, "inspect existing destination", child);
      ok = false;
      break;
    }
    if (S_ISDIR(st.st_mode)) {
      if (!directories.count(child)) {
        Fail(failure, "unexpected destination folder", child, EEXIST);
        ok = false;
        break;
      }
      if (!CheckPartialTree(source_root, destination, child, files, directories, source_buffer, target_buffer, failure)) {
        ok = false;
        break;
      }
    } else if (S_ISREG(st.st_mode)) {
      const auto known = files.find(child);
      if (known == files.end() || st.st_size < 0 || static_cast<std::uint64_t>(st.st_size) > known->second) {
        Fail(failure, "unexpected destination file", child, EEXIST);
        ok = false;
        break;
      }
      if (!SamePrefix(source_root + "/" + child, destination + "/" + child,
                      static_cast<std::uint64_t>(st.st_size), source_buffer, target_buffer, failure)) {
        ok = false;
        break;
      }
    } else {
      Fail(failure, "unsupported destination entry", child, EEXIST);
      ok = false;
      break;
    }
  }
  closedir(dir);
  return ok;
}

bool ReadState(const std::string& path, std::string* contents, bool* exists, ImportCopyFailure* failure) {
  *exists = false;
  contents->clear();
  const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    if (errno == ENOENT) return true;
    Fail(failure, "open copy state", path);
    return false;
  }
  *exists = true;
  char buffer[512];
  for (;;) {
    ssize_t n;
    do {
      n = read(fd, buffer, sizeof(buffer));
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
      Fail(failure, "read copy state", path);
      close(fd);
      return false;
    }
    if (!n) break;
    if (contents->size() + static_cast<std::size_t>(n) > sizeof(buffer)) {
      Fail(failure, "read copy state", path, EFBIG);
      close(fd);
      return false;
    }
    contents->append(buffer, static_cast<std::size_t>(n));
  }
  if (close(fd)) {
    Fail(failure, "close copy state", path);
    return false;
  }
  return true;
}

bool WriteState(const std::string& path, const std::string& contents, bool replace_partial,
                ImportCopyFailure* failure) {
  const int flags = O_WRONLY | O_CREAT | (replace_partial ? O_TRUNC : O_EXCL) | O_NOFOLLOW;
  const int fd = open(path.c_str(), flags, 0600);
  if (fd < 0) {
    Fail(failure, "create copy state", path);
    return false;
  }
  std::size_t done = 0;
  while (done < contents.size()) {
    ssize_t n;
    do {
      n = write(fd, contents.data() + done, contents.size() - done);
    } while (n < 0 && errno == EINTR);
    if (n <= 0) {
      Fail(failure, "write copy state", path, n < 0 ? errno : EIO);
      close(fd);
      return false;
    }
    done += static_cast<std::size_t>(n);
  }
  if (fsync(fd)) {
    Fail(failure, "sync copy state", path);
    close(fd);
    return false;
  }
  if (close(fd)) {
    Fail(failure, "close copy state", path);
    return false;
  }
  return true;
}

bool PrepareDestination(const ImportCopyPlan& plan, const std::string& destination,
                        const std::map<std::string, std::uint64_t>& files,
                        const std::set<std::string>& directories, std::vector<char>* source_buffer,
                        std::vector<char>* target_buffer, std::string* state_path, ImportCopyFailure* failure) {
  struct stat st {};
  if (lstat(destination.c_str(), &st)) {
    if (errno != ENOENT) {
      Fail(failure, "inspect destination", destination);
      return false;
    }
    if (mkdir(destination.c_str(), 0777)) {
      Fail(failure, "create destination", destination);
      return false;
    }
  } else if (!S_ISDIR(st.st_mode)) {
    Fail(failure, "destination is not a folder", destination, EEXIST);
    return false;
  }

  *state_path = destination + kStateSuffix;
  const std::string expected = "OrbisDesk import state v1\n" + std::to_string(plan.source_root.size()) + "\n" +
                               plan.source_root + "\n";
  std::string recorded;
  bool exists = false;
  if (!ReadState(*state_path, &recorded, &exists, failure)) return false;
  if (exists && (recorded.size() > expected.size() || expected.compare(0, recorded.size(), recorded) != 0)) {
    Fail(failure, "copy state belongs to another source", *state_path, EEXIST);
    return false;
  }

  // An old build may have stopped after copying directly into the final folder, before creating a state file.
  // Accept only files that are byte-for-byte prefixes of this source tree; reject unrelated existing data.
  if (!CheckPartialTree(plan.source_root, destination, "", files, directories, source_buffer, target_buffer, failure))
    return false;
  if (!exists || recorded != expected) return WriteState(*state_path, expected, exists, failure);
  return true;
}

bool ValidatePlan(const ImportCopyPlan& plan, std::map<std::string, std::uint64_t>* files,
                  std::set<std::string>* directories, std::uint64_t* total, ImportCopyFailure* failure) {
  if (plan.source_root.empty()) {
    Fail(failure, "validate source root", plan.source_root, EINVAL);
    return false;
  }
  struct stat source_root_stat {};
  const int source_root_result = lstat(plan.source_root.c_str(), &source_root_stat);
  if (source_root_result || !S_ISDIR(source_root_stat.st_mode)) {
    const int error = source_root_result ? errno : ENOTDIR;
    Fail(failure, "validate source folder", plan.source_root, error);
    return false;
  }
  *total = 0;
  for (const auto& directory : plan.directories) {
    if (!SafeRelativePath(directory) || !directories->insert(directory).second) {
      Fail(failure, "validate source folder", directory, EINVAL);
      return false;
    }
  }
  for (const auto& file : plan.files) {
    if (!SafeRelativePath(file.relative) || !files->emplace(file.relative, file.size).second ||
        UINT64_MAX - *total < file.size) {
      Fail(failure, "validate source file", file.relative, EINVAL);
      return false;
    }
    *total += file.size;
  }
  if (files->empty()) {
    Fail(failure, "validate source files", plan.source_root, EINVAL);
    return false;
  }
  for (const auto& [path, size] : *files) {
    (void)size;
    for (std::size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1)) {
      const std::string parent = path.substr(0, slash);
      if (files->count(parent)) {
        Fail(failure, "validate source path collision", parent, EINVAL);
        return false;
      }
      if (!directories->count(parent)) {
        Fail(failure, "validate parent folder", path, EINVAL);
        return false;
      }
    }
  }
  for (const auto& directory : *directories) {
    for (std::size_t slash = directory.find('/'); slash != std::string::npos;
         slash = directory.find('/', slash + 1)) {
      const std::string parent = directory.substr(0, slash);
      if (files->count(parent)) {
        Fail(failure, "validate source path collision", parent, EINVAL);
        return false;
      }
      if (!directories->count(parent)) {
        Fail(failure, "validate parent folder", directory, EINVAL);
        return false;
      }
    }
  }
  for (const auto& directory : *directories) {
    if (files->count(directory)) {
      Fail(failure, "validate source path collision", directory, EINVAL);
      return false;
    }
  }
  return true;
}

}  // namespace

bool CopyImportedGame(const ImportCopyPlan& plan, const std::string& destination, ImportCopyFailure* failure,
                      const std::function<bool(std::uint64_t, std::uint64_t)>& progress) {
  if (failure) *failure = {};
  std::map<std::string, std::uint64_t> files;
  std::set<std::string> directories;
  std::uint64_t total = 0;
  if (!ValidatePlan(plan, &files, &directories, &total, failure)) return false;

  std::vector<char> source_buffer(kCopyBufferSize), target_buffer(kCopyBufferSize);
  std::string state_path;
  if (!PrepareDestination(plan, destination, files, directories, &source_buffer, &target_buffer, &state_path, failure))
    return false;

  for (const auto& directory : plan.directories) {
    const std::string path = destination + "/" + directory;
    if (mkdir(path.c_str(), 0777)) {
      const int error = errno;
      struct stat st {};
      if (error != EEXIST || lstat(path.c_str(), &st) || !S_ISDIR(st.st_mode)) {
        Fail(failure, "create folder", directory, error);
        return false;
      }
    }
  }

  std::uint64_t completed = 0;
  for (const auto& file : plan.files) {
    const std::string source = plan.source_root + "/" + file.relative;
    const std::string target = destination + "/" + file.relative;
    const int in = open(source.c_str(), O_RDONLY | O_NOFOLLOW);
    if (in < 0) {
      Fail(failure, "open source", file.relative);
      return false;
    }
    struct stat before {};
    const int before_result = fstat(in, &before);
    if (before_result || !S_ISREG(before.st_mode) || before.st_size < 0 ||
        static_cast<std::uint64_t>(before.st_size) != file.size) {
      const int error = before_result ? errno : ESTALE;
      close(in);
      Fail(failure, "source changed", file.relative, error);
      return false;
    }

    int out = open(target.c_str(), O_RDWR | O_NOFOLLOW);
    if (out < 0 && errno == ENOENT) out = open(target.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (out < 0) {
      const int error = errno;
      close(in);
      Fail(failure, "open destination file", file.relative, error);
      return false;
    }
    struct stat current {};
    const int current_result = fstat(out, &current);
    if (current_result || !S_ISREG(current.st_mode) || current.st_size < 0 ||
        static_cast<std::uint64_t>(current.st_size) > file.size) {
      const int error = current_result ? errno : EIO;
      close(in);
      close(out);
      Fail(failure, "inspect destination file", file.relative, error);
      return false;
    }
    const std::uint64_t existing = static_cast<std::uint64_t>(current.st_size);
    if (existing && !SamePrefix(source, target, existing, &source_buffer, &target_buffer, failure)) {
      close(in);
      close(out);
      return false;
    }
    if (lseek(in, static_cast<off_t>(existing), SEEK_SET) < 0 ||
        lseek(out, static_cast<off_t>(existing), SEEK_SET) < 0) {
      const int error = errno;
      close(in);
      close(out);
      Fail(failure, "seek destination file", file.relative, error);
      return false;
    }

    std::uint64_t file_done = existing;
    bool ok = true;
    while (file_done < file.size) {
      const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(file.size - file_done, source_buffer.size()));
      ssize_t n;
      do {
        n = read(in, source_buffer.data(), want);
      } while (n < 0 && errno == EINTR);
      if (n <= 0) {
        Fail(failure, "read source", file.relative, n < 0 ? errno : EIO);
        ok = false;
        break;
      }
      std::size_t written = 0;
      while (written < static_cast<std::size_t>(n)) {
        ssize_t amount;
        do {
          amount = write(out, source_buffer.data() + written, static_cast<std::size_t>(n) - written);
        } while (amount < 0 && errno == EINTR);
        if (amount <= 0) {
          Fail(failure, "write destination", file.relative, amount < 0 ? errno : EIO);
          ok = false;
          break;
        }
        written += static_cast<std::size_t>(amount);
      }
      if (!ok) break;
      file_done += static_cast<std::size_t>(n);
      if (progress && !progress(completed + file_done, total)) {
        Fail(failure, "copy cancelled", file.relative, ECANCELED);
        ok = false;
        break;
      }
    }

    struct stat after {};
    const int after_result = ok ? fstat(in, &after) : 0;
    if (ok && (file_done != file.size || after_result || before.st_size != after.st_size ||
               before.st_mtime != after.st_mtime)) {
      const int error = after_result ? errno : ESTALE;
      Fail(failure, "source changed during copy", file.relative, error);
      ok = false;
    }
    if ((!ok || file_done == file.size) && fsync(out)) {
      if (ok) Fail(failure, "sync destination file", file.relative);
      ok = false;
    }
    const int in_close = close(in), out_close = close(out);
    if (ok && in_close) {
      Fail(failure, "close source", file.relative);
      ok = false;
    }
    if (ok && out_close) {
      Fail(failure, "close destination file", file.relative);
      ok = false;
    }
    if (!ok) return false;
    completed += file.size;
    if (progress && existing == file.size && !progress(completed, total)) {
      Fail(failure, "copy cancelled", file.relative, ECANCELED);
      return false;
    }
  }

  if (unlink(state_path.c_str())) {
    Fail(failure, "finish copy", state_path);
    return false;
  }
  return true;
}

}  // namespace orbisdesk
