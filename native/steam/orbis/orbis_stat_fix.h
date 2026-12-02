/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The OpenOrbis SDK's struct stat is not the PS4 kernel's. The kernel fills FreeBSD 9's (mode and nlink are 16-bit, so
 * st_size is at 72: platform/ps4/pw_wine_platform.c PwOrbisStat), while the SDK declares 32-bit mode_t and nlink_t,
 * and its stat, lstat and fstat hand the caller's buffer to the kernel as it is. Every field after st_mode is then
 * read from the wrong place: on a PS4 Pro (OrbisDesk 05.41) a regular file read as mode 0300666 (0100666 and the link
 * count) and st_size was wrong, so Playden PS4's HashArtifactFile refused the packaged steam-host.exe ("OrbisDesk's
 * Steam host is missing or unreadable"). OrbisDesk's own code avoids stat() (steam_install.cpp FileSize,
 * steam_nonsteam.cpp KindOf); Playden PS4's sources call it throughout (platform/managed_directory.cpp, the
 * runtime's hash and Valve client installer, update/). tools/build-steam-hosted.py force-includes this header into
 * those files only: their stat, lstat and fstat calls get a kernel-sized buffer and the result in the SDK's layout.
 * `struct stat` itself is untouched (the macros take arguments). */
#pragma once
#if defined(__ORBIS__) && defined(__cplusplus)
#include <sys/stat.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace orbisdesk_stat_fix {
struct KernelTime {
  std::int64_t sec, nsec;
};
struct KernelStat {  // FreeBSD 9's struct stat, as the PS4 kernel writes it
  std::uint32_t dev, ino;
  std::uint16_t mode, nlink;
  std::uint32_t uid, gid, rdev;
  KernelTime atime, mtime, ctime;
  std::int64_t size, blocks;
  std::uint32_t blksize, flags, gen;
  std::int32_t spare;
  KernelTime birthtime;
};
static_assert(sizeof(KernelStat) == 120, "PS4 kernel struct stat size");
static_assert(offsetof(KernelStat, size) == 72, "PS4 kernel st_size offset");

inline void Convert(const KernelStat& in, struct stat* out) {
  std::memset(out, 0, sizeof(*out));
  out->st_dev = in.dev;
  out->st_ino = in.ino;
  out->st_mode = in.mode;
  out->st_nlink = in.nlink;
  out->st_uid = in.uid;
  out->st_gid = in.gid;
  out->st_rdev = in.rdev;
  out->st_atim.tv_sec = in.atime.sec;
  out->st_atim.tv_nsec = in.atime.nsec;
  out->st_mtim.tv_sec = in.mtime.sec;
  out->st_mtim.tv_nsec = in.mtime.nsec;
  out->st_ctim.tv_sec = in.ctime.sec;
  out->st_ctim.tv_nsec = in.ctime.nsec;
  out->st_size = in.size;
  out->st_blocks = in.blocks;
  out->st_blksize = in.blksize;
  // st_flags, st_gen and st_birthtim stay zero: the Playden code that includes this reads none of them (and a host
  // build of tests/test_orbis_stat_fix_host.py has no such fields)
}

// `call` hands a buffer the kernel may fill to the SDK's function; on success it is read as the kernel's layout
template <typename Call>
inline int Through(struct stat* out, Call call) {
  alignas(16) unsigned char buffer[sizeof(struct stat) > 256 ? sizeof(struct stat) : 256] = {};
  const int result = call(reinterpret_cast<struct stat*>(buffer));
  if (result == 0 && out) {
    KernelStat kernel;
    std::memcpy(&kernel, buffer, sizeof(kernel));
    Convert(kernel, out);
  }
  return result;
}
}  // namespace orbisdesk_stat_fix

inline int orbisdesk_stat(const char* path, struct stat* out) {
  return orbisdesk_stat_fix::Through(out, [&](struct stat* buffer) { return (::stat)(path, buffer); });
}
inline int orbisdesk_lstat(const char* path, struct stat* out) {
  return orbisdesk_stat_fix::Through(out, [&](struct stat* buffer) { return (::lstat)(path, buffer); });
}
inline int orbisdesk_fstat(int fd, struct stat* out) {
  return orbisdesk_stat_fix::Through(out, [&](struct stat* buffer) { return (::fstat)(fd, buffer); });
}

#define stat(path, out) orbisdesk_stat(path, out)
#define lstat(path, out) orbisdesk_lstat(path, out)
#define fstat(fd, out) orbisdesk_fstat(fd, out)
#endif
