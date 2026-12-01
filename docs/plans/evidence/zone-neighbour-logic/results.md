# Neighbour zones that think: stage 2 measurement

The gate in `docs/plans/zone-membership-execution.md` §3.2 sets
`WorldPartitionStreamingConfig::NeighborLogicHops` to 1 by default only if a
median frame of at most 6.94 ms (144 FPS) holds on the owner's Intel iGPU at
N = 32 Praying Men per zone with hops 1, borderless 1080p, render profile
capture and the rifle raised. On a miss the default stays 0.

## Status

- **iGPU run: pending.** The owner has the command; nothing here replaces it.
- **Default: 1, pending that result.** The lead kept the shipped default while
  the iGPU number is outstanding. If the iGPU median at N = 32, hops 1 is over
  6.94 ms, the default goes back to 0 (`engine/include/zone/ZoneDemand.h`) and
  this file records the miss.

## Headless run (CPU cost only)

- Machine: 13th Gen Intel Core i7-13620H, the owner's laptop, no window.
- Build: Release (`build-profile`), engine `claude/zone-membership` after the
  review fixes, Loss Function `claude/zone-membership`.
- Command: `LF_ZONE_BENCH_MODE=headless LF_ZONE_BENCH_SIZES="16 32"
  LF_ZONE_BENCH_RUNS=2 scripts/bench_zone_logic.sh <engine build> out.jsonl`
  (Loss Function), the `zone_bench` world: four rooms in a line, the player in
  the second, N Praying Men in every room, real AI, settings alternated within
  each round. Raw rows: `headless.jsonl`.
- A headless run paces frames at 120 Hz and renders nothing, so `wall_ms` is
  the pacing, not a frame cost, and there is no `frame_ms`. Only the fixed-tick
  columns say anything; they are single-thread sums of system wall time.

| N | hops | runs | wall ms | fixed ms/tick | physics | perception | zones thinking | enemies thinking |
|---|---|---|---|---|---|---|---|---|
| 16 | 0 | 2 | 8.34 | 0.23 | 0.06 | 0.05 | 1 | 16 of 64 |
| 16 | 1 | 2 | 8.11 | 0.44 | 0.09 | 0.09 | 3 | 48 of 64 |
| 32 | 0 | 2 | 8.18 | 0.35 | 0.10 | 0.09 | 1 | 32 of 128 |
| 32 | 1 | 2 | 7.90 | 0.83 | 0.17 | 0.19 | 3 | 96 of 128 |

What hops 1 adds: at N = 32, 64 more enemies think and the fixed tick costs
0.48 ms more (7.5 µs per enemy, 1.6 µs of it perception); at N = 16, 0.22 ms
(6.8 µs per enemy). No run lost work (`lost_frames` 0).

This bounds the CPU side only. Whether 0.5 ms more a tick keeps the iGPU frame
under 6.94 ms is what the pending run decides.
