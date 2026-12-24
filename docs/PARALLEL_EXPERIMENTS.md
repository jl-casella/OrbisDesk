# Opt-in Wine and D3D9 parallel experiments

[English](PARALLEL_EXPERIMENTS.md) | [Español](PARALLEL_EXPERIMENTS-es.md)

Both controls default on in the product build. The product recipe produces the separate DXVK and benchmark manifests before packaging. The combined defaults require console validation and do not establish increased game FPS. `--no-parallel-experiments` remains available for diagnostic builds.

## Controls and boundaries

The launcher reads `/data/orbisdesk/parallel-experiments.txt` once per fresh title start:

```ini
version=1
object_lanes=1
cs_wake=1
```

Absence enables both controls. Explicit zeros disable them. Unknown, duplicate, missing or malformed keys reject the file. `object_lanes=1` requires CPU mask 3 or 7 in `cpu-sync-experiments.txt`: atomic lock and deferred signals on, PE synchronization optional through the lifetime gate. See [CS experiments](CS_EXPERIMENTS.md). An incompatible combination rejects the complete parallel configuration. Flags cannot change inside a running Wine world.

| Mask | Object lanes | CS wake coordination |
| --- | --- | --- |
| 0 | Off | Off |
| 1 | On | Off |
| 2 | Off | On |
| 3 | On | On |

Wine uses 64 object stripes and a shared lifetime gate for ready single-object waits and simple unqueued event, semaphore and mutex operations. Different stripes can proceed concurrently. A busy stripe, queued waiter, server watch or unsupported case falls back to the original global lock. Creation, close, duplication, abandonment and multi-object coordination retain exclusive access. Short lane operations defer suspend/quit until they release all gates; they do not allocate, park or call the server while holding a stripe.

DXVK 2.7.1 already swaps queues under a mutex and executes the local command lists outside it. `cs_wake` coalesces notifications while its consumer is busy and performs required notifications after releasing the queue mutex. FIFO order, high-priority work and the single mutable graphics context remain. This does not execute an ordered D3D9 command stream on several CPU cores. Only the separately rebuilt standard x86 `d3d9.dll` has this experiment; alternate DXVK versions do not.

Counters `PWPARALLELWORK` and `PWDXVKPAR` establish that a selected path actually ran. Counters require `trace=1`; quiet mode skips their shared increments. The additional gate still has overhead, which the off/on campaign must measure.

## Producers and automatic campaign

```sh
python3 tools/build-dxvk-parallel.py --source /path/to/pinned/dxvk --work /path/to/fresh/private/work
python3 tools/build-parallelbench.py
```

The DXVK producer checks commit `c3dd74be6baec53786d4e064a572185b70347a17`, tracked cleanliness and exact transformation contexts. The producer stages its DLL and manifest under `out/dxvk-parallel/` before the hardware build (overridable with `--out`). The producer never edits upstream. Existing DXGI/fullscreen and D3D11 video adaptations remain in their normal staging path.

`parallelbench32.exe` combines the 20 fixed-work synchronization cases with three D3D9 cases: many small draws, dynamic vertex uploads, and two independent devices with concurrent workers. Each graphics sample records enqueue and completed-work time, including a readback that checks red triangle and blue background pixels. These are offscreen workloads, not frame presentation FPS. CPU quantiles describe 256-operation batches; graphics fan-out timings describe each worker, not total job throughput.

The native controller runs `0/1/0`, `0/2/0`, `0/3/0`, three times: 27 fresh title starts after a single user launch. CPU mask stays 3, Copy stays on, the limiter and frame generation stay off, and detailed CPU tracing stays off. All five original control files and their absence are saved and restored. External edits are preserved. An incomplete stage aborts the campaign instead of retrying automatically. Result files must flush successfully before the exact completion marker is written; a host reference cannot write a hardware completion marker.

```sh
python3 tools/parallel-benchmark.py prepare --manifest out/perf-build-07.05/manifest.json --out reports/parallel-benchmark/new-session
# After transfer, manual installation, a successful desktop start and closing the entire PS4 title:
python3 tools/parallel-benchmark.py arm --prepared reports/parallel-benchmark/new-session --host CURRENT_PS4_IP --title-closed
# Open OrbisDesk once. Leave the console powered on until it returns to the desktop.
# After user feedback, collect once:
python3 tools/parallel-benchmark.py collect --prepared reports/parallel-benchmark/new-session --host CURRENT_PS4_IP --out reports/parallel-benchmark/new-results
```

Arming verifies the installed build marker and remote executable/DLL hashes. Collection requires the final campaign marker and validates all stage identities, fixed work, flags, path hits, samples and native logs before comparing each candidate with its adjacent controls. More than 10% control drift makes that comparison ineligible for interpretation. Preserve failed evidence and use a new session for a repeat.

Analysis preserves a short CPU measurement as a failed timing check and excludes that case's complete A/B/A comparison. Other validated cases remain available. It never rounds elapsed time up or modifies samples. The summary reports complete repeat counts separately; a missing repetition prevents full eligibility.

## Acceptance

Host sanitizers, concurrency tests, controller interruption tests and Windows reference rendering validate their stated scopes only. Console startup, all 27 stages and GTA IV remain separate hardware acceptance steps. Compare GTA IV on the same new build with the new flags off and selected flags on, using the same save, route, resolution, pacing, FSR setting and warm-up. Record average FPS, CPU per thread, frame-time percentiles and counts above 50/100 ms. A microbenchmark improvement alone does not justify claiming more FPS.
