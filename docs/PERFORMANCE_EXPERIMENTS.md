# Performance controls

[English](PERFORMANCE_EXPERIMENTS.md) | [Español](PERFORMANCE_EXPERIMENTS-es.md)

Thirteen performance controls default on: the five GPU controls described here, atomic_lock, defer_signals and pe_fast_sync in [in-process synchronization](INPROC_SYNC.md), object_lanes and cs_wake in [parallel experiments](PARALLEL_EXPERIMENTS.md), and codec_fixed, format_cache and weak_flush in [CS controls](CS_EXPERIMENTS.md). All retain rollback flags. See CS controls for measured results and validation limits; enablement does not establish a general FPS gain.

## GPU configuration

The title and separate Wine helper read `/data/orbisdesk/perf-experiments.txt` at startup, before creating their first RADV device. Close the entire PS4 title before changing controls. A missing file selects these defaults:

```ini
run=product
trace=0
limit=keep
fg=keep
submit_batch=1
copy_coalesce=1
stream_updates=1
upload_onion=1
wait_spin=1
pipe_switch=0
raster_8rb=0
fast_qpc=0
vk_batch_run=1
vk_batch_stage=1
```

Each optimization accepts `0` or `1`. Omitted GPU controls inherit the defaults above. Explicit zero disables a control. Unknown or duplicate keys, invalid values, overlong lines and read errors reject the whole configuration and disable all of them. Empty lines and `#` comments are allowed. `run` accepts up to 48 ASCII letters, digits, underscores or hyphens.

`limit` accepts `keep`, `off`, `30` or `60`; `fg` accepts `keep`, `0` or `1`. Defaults preserve saved presentation preferences. For uncapped comparisons explicitly set `limit=off` and `fg=0`; a game may still impose its own cap or vsync. The helper has no limiter or frame-generation implementation. No default changes saved preferences.

| Flag | Change | Boundary |
| --- | --- | --- |
| `submit_batch` | Combines queued GNM submissions. | Up to 8 jobs and 64 IBs; never waits to accumulate a batch or crosses device/context/flip boundaries. Fences and logical job failure handling remain. |
| `copy_coalesce` | Merges adjacent regions within one buffer-copy call. | Preserves ordering and byte ranges; rejects gaps, overflow, same-buffer copies and extension chains. Barriers remain. |
| `stream_updates` | Uses RADV upload allocation and GPU copies for small buffer updates. | Original allocation lifetime and synchronization remain; extra copying can cost performance. |
| `upload_onion` | Uses coherent CPU-cached Onion for explicitly USWC GTT allocations up to 256 KiB. | VRAM, larger allocations and existing cached allocations retain their path. Benefit depends on workload. |
| `wait_spin` | Spins with PAUSE for up to 20 microseconds before parking. | Preserves readiness and deadline checks; busy spinning can compete with other threads. |
| `pipe_switch` (off by default) | A graphics pipeline switch binds and emits only the shaders that change, instead of all of them. | Never with tessellation, mesh, prologs or epilogs; descriptor sets and push constants stay only when both pipelines lay them out alike; the switch after secondary command buffers binds everything. GTA IV on a PS4 Pro showed no measurable gain. |
| `raster_8rb` (off by default) | Uses all 8 render backends instead of 4 when RADV drives 2 shader engines: a base PS4, or a Pro with PS4 PRO MODE off. | No effect with PS4 PRO MODE on, which already uses 8. Only helps programs held back by pixel output. Not run on a base PS4; speed not measured. |
| `fast_qpc` (off by default) | `QueryPerformanceCounter` of 64-bit programs reads the CPU's time stamp counter, without a system call. | Checked against Wine's clock about four times a second; a counter that disagrees is not used. Never returns a smaller value than before. 32-bit programs are unchanged. Not measured on the console yet. |
| `vk_batch_run` | The Vulkan calls of 32-bit programs that one thread made in a row move through the [call batch](../tools/wine_vk_batch_run.py) together: one search of the threads' rings, one copy and one framing check for all of them, instead of one of each per call. | The global order of calls, the wire format and the checks of every call before any of them runs do not change. 64-bit programs are unchanged. [Compared with the original code on the PC](../tests/test_vk_batch_run_host.py), several threads included. On a PS4 Pro (12.50), one run of GTA IV with it off and one with it on, same build and route: 27.7 to 31.1 fps in the city, 30.5 to 25.4 ms per frame on the thread that limits it. |
| `vk_batch_stage` | The Vulkan calls of 32-bit programs are written once, [straight into the batch that is replayed](../tools/wine_vk_batch_stage.py), instead of into a thread's buffer, its ring and the batch in turn. Replaces the path of `vk_batch_run` while it is on. | All threads share that buffer under a short lock, so the order of the calls stays exact across threads; many threads recording at once wait for each other. The wire format and the check of every call before any of them runs do not change. 64-bit programs are unchanged. [Compared with the original framing on the PC](../tests/test_vk_batch_stage_host.py), several threads included. On a PS4 Pro (12.50), one run of GTA IV with it off (`vk_batch_run` on) and one with it on, same build and route: 30.4 to 32.3 fps in the city, 25.8 to 22.3 ms per frame on the thread that limits it. |

The asynchronous submit worker, shader-cache identity/window protection, descriptor policy, Neo controls and existing in-process synchronization remain. No draw, instruction, wait or fence is omitted. Runtime flags do not weaken graphics source/cache identity.

## Windows thread priorities (`thread_prio`, off by default)

Without this control every program thread runs at the console's normal priority, whatever `SetThreadPriority` asked for. With `thread_prio=1` in the same file, some of those requests reach the console. The aim is fewer hitches and audio dropouts, not a higher average FPS. Not run on the console yet. `thread_prio=0`, or no line, leaves every priority as before.

The console always runs the ready thread with the smallest number and gives the others nothing until it waits. The desktop, the Wine server and every game share one process, so the range is narrow:

| Priority | Threads |
| --- | --- |
| 650 | RADV's submission thread, as before |
| 670 | Wine server, pad/mouse/keyboard, audio mixer, presenter |
| 690 | `TIME_CRITICAL` program threads |
| 695 | `ABOVE_NORMAL` and `HIGHEST` program threads |
| 700 | Everything else, including `BELOW_NORMAL`, `LOWEST` and `IDLE` |

- **Two raised threads at most**, counting every program together: time-critical ones first, then the oldest. The title has six cores, so normal threads keep the rest.
- **Nothing below normal.** A lowered thread could hold a lock of the shared process while normal threads that need it keep every core. Windows gets out of that by boosting the thread; the console does not.
- **The server goes first.** A raised thread waits for a server that no program thread can hold back. No thread is raised until the server is at 670, and all go back to normal if a service thread cannot be set.
- **No one is raised while a thread is kept on fewer than four cores**, because it could be stuck behind a raised one. Need for Speed Underground 2, kept on one core, is such a case.
- **The process priority class is ignored**: one server process holds every program, so it would move them all.
- **Programs in a separate process** keep their priorities; only the shared services change for them.

`PWPRIO configured` says whether it is on, `PWPRIO service` names the service threads, and up to 64 `PWPRIO` lines record changes. The rules are in `platform/ps4/pw_thread_priority.h`.

## Diagnostics and benchmarks

Tracing, profiling and research counters default off. `trace=1` explicitly enables bounded performance/backend summaries. Existing explicit verbose trace controls remain separate. `trace=0` preserves errors and minimal startup/configuration markers. Quiet mode avoids diagnostic clock reads and shared research counter increments.

`PWEXPERIMENT` identifies requested controls and `PWEXPBACKEND` identifies effective backend flags and compiled source identity. Diagnostics include `PWEXPWINDOW`/`PWEXPWORK`, `PWPERF`, `PWPRESENT`, `PWQUEUE` and `PWTHREADPERF`. Counters are cumulative; subtract snapshots. CPU wall time is not GPU execution time, and five-second summaries cannot produce per-frame percentiles.

`/data/orbisdesk/cpu-profile.txt` contains one executable basename, such as `GTAIV.exe`, for direct native PE32 profiling. It also requires performance tracing enabled: a saved basename alone cannot enable profiling. The translator is excluded. `/data/orbisdesk/cpu-detail.txt` accepts exactly `1` with optional LF/CRLF and additionally requires operation tracing. It enables bounded thread identity, wait and sampled lock reports (`PWTIDENT`, `PWWAITDIAG`, `PWWAITSAMPLE`, `PWLOCKDIAG`). Close the title between configurations. Native elapsed buckets include blocking and must not be interpreted as CPU cost.

The [Vulkan benchmark](PERFORMANCE_BENCHMARK.md) and [automatic parallel campaign](PARALLEL_EXPERIMENTS.md) remain explicitly armed tools. No campaign starts by default. Compare identical fixed work and configuration identities, repeat controls around candidates, preserve failed evidence and assess control drift. Validate games separately with the same save, route, warm-up, resolution and presentation settings, including desktop responsiveness after exit.

```sh
python3 tests/test_perf_product_defaults.py
python3 tests/test_perf_experiments.py --archive /path/to/mesa-26.0.8.tar.xz --crema /path/to/Crema/port/mesa/ac_ps4_drm.c
python3 tests/test_thread_priority_host.py
python3 tests/test_cpu_profile.py
python3 tests/test_cpu_detail_host.py
python3 tools/perf-experiments.py --help
```

Host checks use actual transformed functions under sanitizers. `tools/check-perf-experiments-build.py` privately compiles three Mesa and four native units using existing pinned recipes. Neither establishes console acceptance or game FPS.

## Build integration

Canonical Mesa transformations, native adapters and defaults are included in producer/cache identities. In-process initialization uses the four-byte Wine once adapter and pointer-sized mutex-attribute backing rather than incompatible SDK storage. Producers reject raw once imports; positive and negative ABI tests preserve the failure reproduction.

For small developer packages use `--package-name OrbisDesk-dev-perf-build.pkg --runtime-outside-package`. The normal package remains `OrbisDesk.pkg`. Isolated Linux packaging may use `ORBIS_PACKAGE_STAGE` and `ORBIS_PACKAGE_BRIDGE` with `tools/package-windows-bridge.ps1`; real package validation remains required. Transfer the required runtime as well as the package.
