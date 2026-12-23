# Command-stream experiments and automatic validation

[English](CS_EXPERIMENTS.md) | [Español](CS_EXPERIMENTS-es.md)

These experiments extend the [performance controls](PERFORMANCE_EXPERIMENTS.md). Product defaults stay GPU 31, CPU 3 and parallel 3. PE acceleration, the three new optimizations and the new diagnostics remain off until explicitly requested. No campaign is armed by installation.

## PE and object lanes

`pe_fast_sync=1` in `cpu-sync-experiments.txt` can now coexist with `object_lanes=1`. CPU masks 3 and 7 are valid for lanes. The PE leaf acquires the existing atomic owner word and then attempts exclusive access to the lifetime gate. If any reader is active it releases the owner and falls back to Wine; it never parks with guest FS. It releases the lifetime gate before releasing the owner/redelivering signals. Queue mutation, close, server watches and multi-object atomicity retain their original protection. This integration does not make several PE leaves mutate an object concurrently.

PE remains limited to direct native PE32. Desktop-world, translator, PE64 and separate-process clients keep their established routes. Use requested/effective gates and actual hits from the current run as evidence.

## New controls

Close the entire title before editing `/data/orbisdesk/cs-experiments.txt`:

```ini
version=1
codec_fixed=0
format_cache=0
weak_flush=0
trace=0
```

A missing file selects all-off. A present file must contain each key exactly once; invalid values, missing/unknown/duplicate keys, NUL bytes, excess length and read errors reject the complete file. Controls accept only 0/1. They are frozen before devices and Wine worlds start. They do not change the five GPU flags, limiter, FG or saved presentation preferences.

| Control | Implementation | Limits |
| --- | --- | --- |
| `codec_fixed` | Specializes checked scalar copies of 1/2/4/8 bytes in the existing WineVulkan PE encoder. | Same wire bytes, capacity/overlap checks, widening and fallback for other widths. Unix decoding and stream ordering remain unchanged. |
| `format_cache` | Per-adapter FIFO of up to 128 complete six-field image-format queries in standard x86 DXVK. | Keys include format/type/tiling/usage/flags/handle type. Stores full successful limits and format-not-supported results, never transient failures. Driver calls run outside the cache lock; concurrent misses may repeat harmlessly. Lifetime follows the adapter. |
| `weak_flush` | Raises the minimum chunk count for DXVK weak implicit flush hints from 6 to 12. | Pending stronger hints, explicit flush/Present, strong hints, synchronization decisions and fences keep the upstream logic. Larger batches can hurt GPU feeding/latency and require game validation. |
| `trace` | Current CS thread identity, inclusive timing scopes, codec/opcode counts and flush/cache evidence. | Independent opt-in diagnostic, off by default; timing includes waits and nested scopes. |

The DXVK changes apply to the rebuilt standard x86 D3D9 provider, not alternate/async versions or a new D3D11 build. The shared Wine codec change covers its existing PE32 batching consumers; include OpenGL/wined3d regression checks. No instruction, draw, barrier or fence is skipped.

## What the traces mean

`PWCSCONFIG` records launcher controls. `PWCSIDENT` records the current Wine TID, module and base for each `dxvk-cs` thread; numeric IDs must not be transferred between runs. Join decimal CS TIDs to the hexadecimal Wine IDs in CPU reports.

`PWCSCOPE` reports cumulative calls and elapsed nanoseconds by thread. Phases are 0 chunk execution, 1 sequence publication (including mutex acquisition), 2 recycling, 3 D3D9 flush consideration, 4 format query/cache, 5 draw, 6 graphics-state commit, 7 resource bindings, 8 buffer copy, 9 Vulkan command-list flush, and 10 idle wait. These are inclusive scopes: phases can nest and must not be summed into exclusive CPU time. Thread user/kernel counters remain the source for actual CPU usage.

`PWCSFORMAT` and `PWCSFLUSH` aggregate hits/misses and flush reasons/decisions. Reports are bounded by operation counts. `PWCSCODEC` records thread-local records, bytes and encode/append QPC ticks sampled every 1,024 calls; `PWCSOP` counts stable wire categories (8 is generated encoding). Reports occur initially and every 16,384 attempts. Failed/full attempts remain attempts, not successful GPU work. `PWCSREPLAY` is process-wide collect/replay elapsed time, including synchronization, not exclusive driver CPU time. QPC frequency accompanies tick counters. Counters are cumulative and reset with their thread/process lifetime; preserve resets rather than subtracting across them.

For GTA CPU reports, also explicitly enable performance tracing and target `GTAIV.exe` with `cpu-profile.txt`. Detailed CPU diagnostics are independent and need not be enabled. A saved basename alone does not enable profiling. CS tracing enables info logging for the direct launch; quiet mode retains minimal configuration/errors and makes no new diagnostic clock calls. Measure overhead with the same build and trace off/on/off.

## Automatic campaign

`csbench32.exe` combines 20 synchronization cases with five D3D9 workloads: draws, dynamic uploads, two independent devices, repeated texture creation, and changing viewports plus event-query/readback synchronization. All graphics samples verify red/blue pixels after completed work. Graphics measurements are enqueue/completion wall time, not presented FPS. CPU quantiles measure 256-operation batches, not frame times.

One repetition runs 48 automatic fresh-title stages after a single manual launch: all 15 nonzero combinations of PE/codec/cache/flush as control/candidate/control, then CS trace off/on/off with all new optimizations off. Existing object lanes and CS wake remain on, GPU mask stays 31, limiter/FG are off. Optimization comparisons keep CS tracing on to verify path execution; the final contrast estimates its perturbation. The GPU/per-thread profiler remains identical across stages. Default preparation uses one repetition for screening; `--repeats 3` gives 144 stages for repeatability. Do not interpret a single repetition as statistical acceptance.

```sh
python3 tools/cs-benchmark.py prepare --manifest /path/to/package-manifest.json --out reports/cs/new-session --repeats 1
# Only after the matching package/runtime is installed, desktop checked and whole title closed:
python3 tools/cs-benchmark.py arm --prepared reports/cs/new-session --host CURRENT_PS4_IP --title-closed
# Open OrbisDesk once; keep the console powered on until it returns to the desktop.
# After feedback and closing the whole title:
python3 tools/cs-benchmark.py collect --prepared reports/cs/new-session --host CURRENT_PS4_IP --out reports/cs/new-results
```

Arming verifies installed build/code identity and benchmark/D3D9/WineVulkan/WoW64 hashes. The controller saves and restores six control files byte-for-byte, including original absence, and preserves external edits. A failed/interrupted stage aborts and restores on next start; it does not retry or manufacture completion. Other campaigns and pending launches prevent arming. Keep failed evidence and prepare a new session.

Collection requires durable completion, exact build/configuration/workload identity, native PE/CS/cache/codec path evidence and valid original samples. Short CPU intervals are excluded from the entire corresponding control/candidate/control comparison; more than 10% control drift makes a contrast ineligible. Raw files are never repaired. An unexercised path is rejected rather than treated as an optimization result.

## Game validation and remaining acceptance

Use the campaign to select candidates, then compare the same build in GTA IV with new flags off, candidates individually and the selected combination. Keep save, playable duration, route, warm-up/cache, renderer, resolution, Neo and pacing settings comparable. Repeat controls around candidates. Compare source FPS, CPU per identified thread, frame-time evidence and events over 50/100 ms; five-second summaries cannot reconstruct exact frame percentiles. Include a matching diagnostic-off game run to assess overhead.

Check desktop/Start after exit, a second D3D9 PE32 game, desktop/Steam Big Picture/Home paths, and separate-process clients where applicable. Shared Wine changes also require PE64, wined3d/OpenGL and graphics teardown cycles. Host sanitizers, Windows reference pixels and compiled PS4 modules are separate evidence; they establish neither PS4 runtime acceptance nor an FPS gain. No new complete product package or physical campaign is accepted by this implementation alone.

For a full-run per-thread scope summary: `python3 tools/analyse-cs-profile.py reports/run.log --out reports/cs-profile.json`. It preserves resets; it does not slice gameplay or convert inclusive scopes into exclusive CPU. Use `tools/analyse-cpu-profile.py` for CPU and gameplay intervals and `tools/perf-experiments.py` for FPS/hitches from matching presentation evidence.
