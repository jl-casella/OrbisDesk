#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""native/steam/orbis/orbis_stat_fix.h: a buffer the PS4 kernel filled with FreeBSD 9's struct stat (16-bit mode and
nlink, st_size at 72) comes back in the SDK's struct stat with every field in place, and a failed call leaves the
caller's struct alone. Built on the host with __ORBIS__ defined; the stat calls themselves are the console's."""
import pathlib, subprocess, tempfile

root = pathlib.Path(__file__).resolve().parents[1]
check = r'''
#include "orbis/orbis_stat_fix.h"
#include <cassert>
#include <cstdio>
int main() {
  using namespace orbisdesk_stat_fix;
  KernelStat kernel{};
  kernel.dev = 0x2900ff03; kernel.ino = 0x2571508; kernel.mode = 0100666; kernel.nlink = 1;
  kernel.uid = 0; kernel.gid = 0; kernel.size = 47616; kernel.blocks = 96; kernel.blksize = 16384;
  kernel.mtime = {1780000000, 123}; kernel.ctime = {1780000001, 456};
  struct stat out{};
  // what the SDK's fstat leaves in the caller's buffer: the kernel's bytes
  const int rc = Through(&out, [&](struct stat* buffer) { std::memcpy(buffer, &kernel, sizeof(kernel)); return 0; });
  assert(rc == 0);
  assert(out.st_mode == 0100666 && S_ISREG(out.st_mode) && out.st_nlink == 1);
  assert(out.st_dev == 0x2900ff03 && out.st_ino == 0x2571508 && out.st_uid == 0 && out.st_gid == 0);
  assert(out.st_size == 47616 && out.st_blocks == 96 && out.st_blksize == 16384);
  assert(out.st_mtim.tv_sec == 1780000000 && out.st_mtim.tv_nsec == 123 && out.st_ctim.tv_nsec == 456);
  // a failed call: the caller's struct stays as it was
  struct stat kept{};
  kept.st_size = 7;
  assert(Through(&kept, [](struct stat*) { return -1; }) == -1 && kept.st_size == 7);
  puts("PASS: the PS4 kernel's struct stat is read into the SDK's layout; a failed call changes nothing");
  return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='orbisdesk-stat-fix-') as temp:
    work = pathlib.Path(temp)
    (work/'check.cpp').write_text(check)
    subprocess.run(['clang++-19', '-std=c++17', '-D__ORBIS__', '-g', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(root/'native/steam'), str(work/'check.cpp'),
                    '-o', str(work/'check')], check=True)
    subprocess.run([str(work/'check')], check=True, timeout=60)
