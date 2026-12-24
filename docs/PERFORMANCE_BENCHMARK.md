# Controlled Vulkan performance benchmark

[English](PERFORMANCE_BENCHMARK.md) | [Español](PERFORMANCE_BENCHMARK-es.md)

This development benchmark complements the [independent performance experiments](PERFORMANCE_EXPERIMENTS.md). It measures fixed Vulkan workloads through the shipped Windows Vulkan loader, Wine and RADV. It is a microbenchmark, not game acceptance or an absolute GPU calibration. Hardware acceptance must be tied to the exact build manifest and saved run evidence. Configuration changes remain opt-in, through an explicitly armed campaign.

## Workloads and results

`fixtures/win32/perfbench64.c` builds as `C:\orbis\perfbench64.exe`. It is a development tool and has no product Start-menu entry. An update removes the previous Graphics Tools shortcut. For a manual run, open `C:\\orbis\\perfbench64.exe` from the file manager; it runs all five workloads under the current configuration. That manual run does not change flags or restart the title. Its expected-flags field is unknown (`UINT32_MAX`) unless supplied explicitly; native backend markers identify actual flags.

| Workload | Fixed work per measured iteration | Target |
| --- | --- | --- |
| `submit` | Eight consecutive queue submissions, each filling a disjoint 128 KiB part of a 1 MiB buffer; one fence after the last submit. | `submit_batch` |
| `copy` | One `vkCmdCopyBuffer2[KHR]` containing 256 contiguous 4 KiB regions between distinct buffers. | `copy_coalesce` |
| `update` | 2,048 `vkCmdUpdateBuffer` calls of 512 bytes, covering 1 MiB. Each call is below RADV's 1,024-byte inline threshold. | `stream_updates` |
| `upload` | CPU copies a persistent 1 MiB payload from ordinary CPU heap memory into sixteen mapped, coherent 64 KiB buffers, followed by GPU copies totalling 1 MiB. The destination's uncached host-visible type is preferred and its actual allocation/type is logged. | `upload_onion` |
| `wait` | Thirty-two ordered 1 MiB GPU fills, followed by a real CPU fence wait. | `wait_spin` |

Every iteration also clears and presents a swapchain image. Immediate present mode is preferred; the actual mode is recorded and FIFO fallback must be considered when comparing. Buffer memory properties, allocation sizes, device and timestamp capabilities are logged. Unsupported required APIs, resizing/out-of-date swapchains, timeouts, cancellation and readback mismatches fail the run instead of reporting success. Closing the window or pressing Escape cancels.

The complete 1 MiB destination is copied back and checked after warmup and after measurement. This checks actual GPU output at those boundaries, not every intermediate frame. No shader/pipeline compilation is required. Raw measured samples are buffered in RAM and written after measurement, preserving CPU iteration latency, optional GPU timestamp span and CPU upload time. The maximum sample capacity is explicit; reaching it fails rather than silently truncating.

Workload schema 2 (07.01) corrects the upload source used in 07.00: the latter read its input from an uncached Vulkan mapping. The new CPU heap payload is initialized outside timing, reused during warmup/measurement and varies by word index; readback validates each destination word against its matching source position. The log explicitly records `upload_source=cpu_heap upload_pattern=indexed-v1`. Do not compare old and corrected upload numbers as an optimization A/B; the workload itself changed. Copy's issued GPU work is unchanged.

CPU latency includes acquire, command recording, submission, present enqueue and fence completion. It is not display scanout latency. Present throughput also includes query retrieval, message pumping and progress title updates. GPU time is timestamp span across the commands, not an independently calibrated utilization percentage. Unsupported timestamps are recorded as unavailable, never zero. Nearest-rank p50/p95/p99, mean, maximum and fixed long-frame counts are calculated from the raw samples. These are measured microbenchmark iterations, not GTA frame-time percentiles.

## Automated A/B/A campaign

The opt-in controller `native/hw_perf_benchmark.h` executes **off → one flag on → off** across fresh PS4 title boots, before RADV creation and before each frozen experiment configuration. The default `all` suite has fifteen stages. Controller schema 2 adds `copy-onion` and one to five repetitions; three repetitions of that suite are eighteen stages, alternating Copy A/B/A with Onion A/B/A. Suite, repetition count and progress are preserved across boots. Default timing remains two seconds warmup and eight seconds measured per stage. The focused repeat plan uses three seconds warmup and fifteen measured; its 324 seconds of workload time excludes eighteen normal title startups.

Only an explicit `/data/orbisdesk/perf-benchmark/request.txt` arms the controller. It saves the existing performance-control file's contents (or its absence) before changing it. Each completed stage must leave an exact session/step/flags/case marker; failed or interrupted stages abort on the next boot. Completed and aborted state is retained for evidence. The original control is restored at completion or abort; an externally modified control is preserved. A pending user program is not overwritten. Do not manually change control files or launch games during an armed campaign. A crash/hang may still require the user to close and reopen the title for restoration.

The host tool does not install or launch the PS4 title. First build and transfer the matching package **and runtime**, install it, start once and close it. `arm` verifies the console's latest build/code marker and benchmark EXE hash. It requires explicit confirmation that the title is closed. Then start OrbisDesk once normally and leave it to progress; it returns to the desktop after the final stage.

```sh
# Preparation only; no console access. The manifest must contain the benchmark producer.
python3 tools/perf-benchmark.py prepare --out reports/perfbench/campaign01

# Focused corrected-workload campaign: 18 stages, available with controller schema 2.
python3 tools/perf-benchmark.py prepare --out reports/perfbench/copy-onion-repeated \
  --suite copy-onion --repeats 3 --warmup-ms 3000 --measure-ms 15000

# Only after the matching build has been installed, started once and closed.
python3 tools/perf-benchmark.py arm --prepared reports/perfbench/campaign01 \
  --host CURRENT_PS4_IP --port 2121 --title-closed

# After completion/user feedback, collect once and validate saved evidence.
python3 tools/perf-benchmark.py collect --prepared reports/perfbench/campaign01 \
  --host CURRENT_PS4_IP --port 2121 --out reports/perfbench/campaign01-results
python3 tools/perf-benchmark.py analyse reports/perfbench/campaign01-results \
  --out reports/perfbench/campaign01-results/analysis.json
```

Results live in `C:\orbis\perf-benchmark` and campaign state in `/data/orbisdesk/perf-benchmark`. Session IDs prevent overwriting earlier results. The analyser rejects missing files, invalid completion identity, truncated samples, incorrect pacing/backend flags, mixed code identities and native crash markers. It recalculates statistics from CSV rather than trusting summary percentiles. It reports A/B/A latency changes and baseline drift; a drift threshold is a diagnostic, not statistical significance. Inspect the native work counters to verify that each target path actually ran before interpreting a difference.

For repeated suites the analyser reports each triplet separately, its repetition number, median latency change across repetitions, direction consistency and maximum baseline drift. It validates workload schema/source markers so corrected upload samples cannot silently mix with 07.00 evidence. Old complete plans remain analysable. Controller unit checks cover both the legacy fifteen-stage campaign and the focused eighteen-stage sequence; synthetic analyser tests are temporary unit data, not console evidence.

## Build and validation

### CPU synchronization suite for candidate 07.04

`syncbench.c --cpu-suite` adds a separate CPU workload; the Vulkan suite and frozen 07.03/07.04 packages remain unchanged. `tools/build-cpu-syncbench.py` produces independently hashed PE32/PE64 executables and compiler/source manifests. The physical campaign uses **direct native PE32** so mask 7 can exercise the PE path. PE64 is a reference/diagnostic executable and cannot validate PE acceleration.

The twenty cases cover:

| Group | Cases |
| --- | --- |
| Immediately ready operations | Manual event wait, auto event set/wait, event set/reset, semaphore release/wait, recursive mutex, wait-any ordering, wait-all |
| Required normal routes | Zero timeout, finite timeout, alertable wait, non-null previous-state output, insufficient access, semaphore overflow |
| Lifetime and contention | Close/recreate handles, shared mutex with 2/4/6 threads, private events with 2/4/6 threads |

The shared mutex checks the protected count; operations check real return values and state. A separate abandonment check must pass. Bounded joins and a watchdog fail the executable without a successful completion marker on a hang. Samples contain 256 compound operations, with QPC outside each batch and output outside the timed loop. Warm-up uses separate workers/objects; the first measured batch includes new object/cache setup effects. CSV preserves every batch and worker index. Results include throughput, mean cost per compound operation and p50/p95/p99/max **batch latency**. These are neither frame times nor per-operation tail percentiles. Guest calls cannot independently establish native signal-delivery safety; retain the native sanitizer/signal tests.

`tools/cpu-sync-benchmark.py` prepares 0/1/0, 1/3/1 and 3/7/3. With three repetitions this means **27 fresh title launches and 540 measured cases**; `--repeats 1` gives nine launches and 180 cases. This external driver stages one step at a time on frozen 07.04; its existing automatic Vulkan controller does not advance CPU steps. Close the title completely between steps, arm the next one, then start it normally. No console polling, title launch or flag change happens during preparation. Hardware acceptance requires matching build and run evidence.

```sh
python3 tools/build-cpu-syncbench.py
python3 tests/test_cpu_sync_benchmark.py
python3 tools/cpu-sync-benchmark.py prepare --manifest out/perf-build-07.04/manifest.json \
  --out reports/cpu-syncbench/campaign --session cpu0704 --repeats 3
# Only after completing 07.03 and installing, starting and closing matching 07.04:
python3 tools/cpu-sync-benchmark.py arm-step --prepared reports/cpu-syncbench/campaign \
  --step 0 --host CURRENT_PS4_IP --port 2121 --title-closed
# After user feedback that the step finished:
python3 tools/cpu-sync-benchmark.py collect-step --prepared reports/cpu-syncbench/campaign \
  --step 0 --host CURRENT_PS4_IP --port 2121
# Repeat for subsequent steps. After collecting every step:
python3 tools/cpu-sync-benchmark.py analyse --prepared reports/cpu-syncbench/campaign \
  --out reports/cpu-syncbench/campaign/analysis.json
python3 tools/cpu-sync-benchmark.py restore --prepared reports/cpu-syncbench/campaign \
  --host CURRENT_PS4_IP --port 2121 --title-closed
```

The driver saves the original CPU, profile, detail and GPU controls, retains GPU flags (including Copy), requires trace on/limit off/FG zero, and changes only the GPU run label for correlation. It transfers the standalone executable and launch request with read-back verification and backups. It refuses pending launches/campaigns, reused steps, modified controls or an uncollected predecessor. Restoration preserves external edits and restores original bytes or absence. Run `restore` after completion or interruption; it is explicit, not automatic on desktop return.

If all three result files are missing, `arm-step --retry-missing-results` explicitly retries that same step with the same executable/flags in a fresh output directory. It requires the title closed, a complete prior arm and the preceding validated step; it rejects any existing result or partial local collection. It archives the previous receipt and limits collection to native logs newer than the retry, preserving the failed attempt. A zero exit code without the CSV/log/completion marker cannot validate a stage. Partial results require investigation rather than this retry path.

Newly armed steps use `C:\orbis\cpu-sync-benchmark-sNN`; retries use a further `-rNN` suffix. Existing receipts retain their original result paths. This changes output storage only, with the same executable and timed work; collection/restoration follow the recorded directory. Original shared-directory evidence remains intact.

`--retry-corrupt-csv` is a separate, narrow recovery for a stored CSV containing NUL bytes. It requires identical local/remote originals, complete/pass case summaries and completion marker, and matching native launch/build/CPU flags. It archives the original files and native logs without repairing samples, and reruns the same stage in a fresh directory. It cannot retry a failed correctness case or accept the corrupt data. Keep the console on and collect results before a rest/shutdown/restart transition.

Analysis rejects host reference results, wrong bitness/build/code/CPU or GPU flags, missing completion, missing/duplicate samples, early measurement and native crashes. It recalculates statistics and reports each adjacent A/B/A contrast and drift plus the median across repetitions. More than 10% baseline drift leaves that comparison ineligible for interpretation. Mask 7 also requires observed `PWPEFAST` hits; absence of counters or zero hits cannot validate PE. Counters apply to the stage, not an individual case. Windows reference runs validate only the workload; they cannot validate PS4 flags or predict game FPS.

`tools/build-perfbench.py` requires an existing MinGW compiler, Vulkan headers and Windows Vulkan loader import library. The hardware builder invokes it, checks its source manifest, stages the EXE, regenerates the Start menu and records the producer/controller identity. It does not reuse an unverified downloaded benchmark. Follow the normal [build dependency graph](../AGENTS.md#5-building-follow-the-dependency-graph).

```sh
python3 tools/build-perfbench.py
python3 tests/test_perf_benchmark_host.py
python3 tests/test_perf_benchmark_analysis.py
```

Host ASan/UBSan checks cover the real controller transitions, exact restoration, absent original files, interrupted/mismatched stages, preservation of external changes/pending programs and percentile boundaries. Hardware acceptance requires matching manifests, original samples, GPU readback markers and native logs. A Windows reference validates only that environment. Results from the old upload source do not validate corrected schema 2. The sequence-wait counter does not cover every fence/sync-object wait.
