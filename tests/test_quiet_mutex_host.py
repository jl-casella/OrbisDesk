#!/usr/bin/env python3
"""Compile and run tests/quiet_mutex_test.c, and check that no lock of the screen's path went back to a plain mutex."""
import pathlib, re, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temporary:
    binary = pathlib.Path(temporary) / 'quiet-mutex'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-pthread', '-fsanitize=undefined',
                    '-fno-sanitize-recover=all', str(ROOT / 'tests/quiet_mutex_test.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
    subprocess.run([str(binary), 'plain'], check=True, timeout=30)
for name in ('platform/ps4/pw_wine_sink_ps4.c', 'native/wine_vk_runtime.c', 'native/hw_overlay.c',
             'native/hw_sink_gpu/hw_sink_gpu.c', 'native/hw_sink_gpu/framegen.inc.c'):
    text = (ROOT / name).read_text(encoding='utf-8')
    assert not re.search(r'static pthread_mutex_t', text), name
    for lock in re.findall(r'pthread_mutex_lock\(([^)]*)\)', text):
        assert name.endswith('pw_wine_sink_ps4.c') and lock == '&lock.mutex', (name, lock)  # the presenter, a native thread
print('the screen, Vulkan runtime and overlay locks are protected')
