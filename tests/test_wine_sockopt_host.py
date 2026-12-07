#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""platform/ps4/pw_wine_sockopt.c, the socket option numbers between the SDK's Linux headers and the PS4 kernel's
FreeBSD ones (W188): IP_MTU_DISCOVER (Windows' IP_DONTFRAGMENT through Wine) becomes IP_DONTFRAG with its value
translated both ways, IPv6's DONTFRAG keeps its number, the existing mappings stay, keep-alive timing the kernel lacks and a zero buffer
size succeed, and an option with no equivalent fails with ENOPROTOOPT and a line on stderr as well as the kernel log."""
import pathlib, subprocess, tempfile

root = pathlib.Path(__file__).resolve().parents[1]
check = r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
static int last_level, last_name, last_value, kernel_dontfrag, debug_lines, kernel_calls;
int __real_setsockopt(int fd, int level, int name, const void *value, socklen_t length) {
  (void)fd; last_level = level; last_name = name; ++kernel_calls;
  if (length >= (socklen_t)sizeof(int)) memcpy(&last_value, value, sizeof(int));
  /* the PS4 kernel: no TCP_KEEPIDLE/INTVL/CNT */
  if (level == 6 && (name == 0x100 || name == 0x200 || name == 0x400)) { errno = ENOPROTOOPT; return -1; }
  if (level == 0 && name == 67) kernel_dontfrag = last_value;
  return 0;
}
int __real_getsockopt(int fd, int level, int name, void *value, socklen_t *length) {
  (void)fd; last_level = level; last_name = name;
  int v = (level == 0 && name == 67) ? kernel_dontfrag : 7;
  memcpy(value, &v, sizeof(v)); *length = sizeof(v);
  return 0;
}
int sceKernelDebugOutText(int channel, const char *text) { (void)channel; (void)text; ++debug_lines; return 0; }
int __wrap_setsockopt(int, int, int, const void *, socklen_t);
int __wrap_getsockopt(int, int, int, void *, socklen_t *);
int main(void) {
  int mode, out = -1; socklen_t size = sizeof(out);
  /* IP_MTU_DISCOVER: DO and PROBE set IP_DONTFRAG (67), DONT and WANT clear it */
  for (mode = 0; mode <= 3; ++mode) {
    assert(__wrap_setsockopt(3, 0, 10, &mode, sizeof(mode)) == 0);
    assert(last_level == 0 && last_name == 67 && last_value == (mode == 2 || mode == 3));
    size = sizeof(out);
    assert(__wrap_getsockopt(3, 0, 10, &out, &size) == 0 && size == sizeof(int));
    assert(out == ((mode == 2 || mode == 3) ? 2 : 0));
  }
  /* a short value is refused, as the kernel would */
  short tiny = 2;
  errno = 0;
  assert(__wrap_setsockopt(3, 0, 10, &tiny, sizeof(tiny)) == -1 && errno == EINVAL);
  /* IPv6 DONTFRAG: 62 on both sides; the existing table: TCP_KEEPIDLE (4) is the kernel's 0x100, IP_TOS 1 is 3 */
  mode = 1;
  assert(__wrap_setsockopt(3, 41, 62, &mode, sizeof(mode)) == 0 && last_level == 41 && last_name == 62);
  /* SIO_KEEPALIVE_VALS: the kernel refuses the timing; kept as a success */
  for (int option = 4; option <= 6; ++option)
    assert(__wrap_setsockopt(3, 6, option, &mode, sizeof(mode)) == 0 && last_name == (0x100 << (option - 4)));
  /* SO_SNDBUF / SO_RCVBUF 0: not sent to the kernel; a size is */
  int zero = 0, calls = kernel_calls;
  assert(__wrap_setsockopt(3, 0xffff, 0x1001, &zero, sizeof(zero)) == 0 && kernel_calls == calls);
  assert(__wrap_setsockopt(3, 0xffff, 0x1002, &zero, sizeof(zero)) == 0 && kernel_calls == calls);
  int buffer_size = 65536;
  assert(__wrap_setsockopt(3, 0xffff, 0x1001, &buffer_size, sizeof(buffer_size)) == 0 && kernel_calls == calls + 1 && last_value == 65536);
  assert(__wrap_setsockopt(3, 0, 1, &mode, sizeof(mode)) == 0 && last_name == 3);
  /* the socket level passes through */
  assert(__wrap_setsockopt(3, 0xffff, 0x1001, &mode, sizeof(mode)) == 0 && last_level == 0xffff && last_name == 0x1001);
  /* no equivalent (IP_PKTINFO 8): ENOPROTOOPT, the kernel log and stderr */
  errno = 0;
  const int lines = debug_lines;
  assert(__wrap_setsockopt(3, 0, 8, &mode, sizeof(mode)) == -1 && errno == ENOPROTOOPT && debug_lines == lines + 1);
  puts("PASS: IP_MTU_DISCOVER as IP_DONTFRAG both ways, IPv6 DONTFRAG, keep-alive timing and zero buffers kept, unsupported logged");
  return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='orbisdesk-sockopt-') as temp:
    work = pathlib.Path(temp)
    # the console's sceKernelDebugOutText comes from <orbis/libkernel.h>: a host stand-in header
    (work/'orbis').mkdir()
    (work/'orbis/libkernel.h').write_text('int sceKernelDebugOutText(int channel, const char *text);\n')
    (work/'check.c').write_text(check)
    subprocess.run(['clang-19', '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(work), str(work/'check.c'), str(root/'platform/ps4/pw_wine_sockopt.c'),
                    '-o', str(work/'check')], check=True)
    result = subprocess.run([str(work/'check')], capture_output=True, text=True, timeout=60)
    print(result.stdout, end='')
    assert result.returncode == 0, result.stderr
    assert 'PWNET setsockopt fd=3 level=0 option=8 unsupported' in result.stderr, result.stderr
