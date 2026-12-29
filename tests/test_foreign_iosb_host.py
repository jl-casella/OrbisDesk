#!/usr/bin/env python3
"""Compile and run tests/foreign_iosb_test.c: an overlapped result delivered by another thread."""
import pathlib, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temporary:
    binary = pathlib.Path(temporary) / 'foreign-iosb'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                    '-fno-sanitize-recover=all', str(ROOT / 'tests/foreign_iosb_test.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
