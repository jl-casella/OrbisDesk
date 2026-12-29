#!/usr/bin/env python3
"""Compile and run tests/dead_thread_locks_test.c: a thread that ends with one of ntdll's locks held."""
import pathlib, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temporary:
    binary = pathlib.Path(temporary) / 'dead-thread-locks'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-pthread', '-fsanitize=undefined',
                    '-fno-sanitize-recover=all', str(ROOT / 'tests/dead_thread_locks_test.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
