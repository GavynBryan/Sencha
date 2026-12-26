# What a crowd of enemies costs, before and after step 2

## Before

Measured 2026-12-23 at `f439d8ab8`, with Loss Function `d36c8b0`, on an Intel i7 (12 performance
threads used), `profile` preset, headless. `loss_function_enemy_bench`, workload `ai`: every enemy
awake and in front of the player, in `levels/bench_enemies`, 360 ticks after four seconds to settle.
Best of three runs. Other builds were running on the machine, so read the order and the growth, not
the third digit.

Milliseconds a tick, one tick being 16.7 ms:

| Enemy | Count | All systems | Deciding | Sight | Remembering and sharing | Aim | Abilities |
|---|---|---|---|---|---|---|---|
| Fact Soldier | 16 | 0.96 | 0.34 | 0.04 | 0.02 | 0.04 | 0.09 |
| | 64 | 2.05 | 0.71 | 0.14 | 0.06 | 0.16 | 0.23 |
| | 256 | 5.94 | 2.10 | 0.55 | 0.17 | 0.64 | 0.68 |
| Praying Man | 16 | 0.46 | 0.07 | 0.03 | 0.01 | 0.01 | 0.04 |
| | 64 | 0.99 | 0.27 | 0.09 | 0.02 | 0.02 | 0.11 |
| | 256 | 4.29 | 1.55 | 0.47 | 0.10 | 0.11 | 0.44 |
| Threader | 16 | 0.64 | 0.13 | 0.05 | 0.01 | 0.01 | 0.04 |
| | 64 | 1.17 | 0.41 | 0.13 | 0.03 | 0.03 | 0.08 |
| | 256 | 2.29 | 0.87 | 0.35 | 0.08 | 0.07 | 0.17 |

## Where deciding goes, at 256

The main thread's stack sampled 2000 times a second of its CPU time. Shares of the decision pass;
they nest, so they do not add up.

| | Soldier | Praying Man | Threader |
|---|---|---|---|
| Place runs, at most four a tick | 57% | 38% | 36% |
| of which `escape_routes` | 25% | | |
| The game gathering each member's group (`CombatSquad::GatherAllies`) | 14% | 21% | 15% |
| Matching a profile by comparing all it holds, `memcmp` included | 5% | 9% | 9% |

Of the sight pass, 52 to 60% is the loop over every pair of enemies, though each enemy looks for
one player.

## What this says of the suspects the plan named

| Suspect | Finding |
|---|---|
| `ObservationMemorySystem::Share` | small: remembering and sharing together stay under 3% |
| `SightScan` | the pair loop is over half of sight; fix |
| Finding an agent's profile | a tenth of deciding, more through the game's own calls; fix |
| `EscapeRoutesMeasure` searching its regions | under 1%; its cost is the searches it runs, which the place budget caps |
| `GroupRoster`, records and the waiting line | under 1% each |

Not suspected, and found: `World` finds a component's number in a hash map on every read. That lookup
is 3 to 4% of deciding and 12 to 14% of the ability pass, apart from reading the component itself.

## After

Measured the same day on the same machine, 256 of each enemy, before and after run side by side and
averaged over two rounds. The machine was busy with other builds, so the times are higher than a quiet
one would give; the two columns had the same share of that. "Before" here is `f439d8ab8` again.

| Enemy | All systems | Deciding | Sight |
|---|---|---|---|
| Fact Soldier | 6.42 to 5.44 | 2.36 to 1.73 | 0.52 to 0.24 |
| Praying Man | 7.72 to 6.32 | 2.74 to 1.75 | 0.65 to 0.27 |
| Threader | 4.14 to 3.26 | 1.55 to 1.16 | 0.56 to 0.25 |

### Budgeting place runs by their work

What one run costs, typically, with the four a tick there were:

| Place run | Median ms | Points tried, places made and measures put to them |
|---|---|---|
| Soldier, firing position | 0.79 | about 1760 |
| Praying Man, stalking step | 0.31 | about 830 |
| Soldier, retreat | 0.31 | about 340, each with a path search |
| Threader, any of three | 0.16 | about 580 |
| Praying Man, hiding place | 0.10 | about 290 |

The build with four runs a tick against the one with 1800 of work, the same in all else, on a less busy
machine:

| Enemy | Deciding, mean | Deciding, nine ticks in ten within |
|---|---|---|
| Fact Soldier | 1.94 to 1.67 | 2.6 to 2.1 |
| Praying Man | 1.68 to 1.51 | 1.9 to 1.6 |
| Threader | 1.24 to 1.15 | 1.5 to 1.3 |

The price is that 256 enemies who all want a new place at once get about a fifth fewer a second. A
fight of three never waits.

### The limit

Loss Function's `check_enemy_cost.sh`, run on both versions at once: seeing, remembering and deciding
together, for 256 of one enemy, each the best of three runs. The limit is 2.5 ms.

| Enemy | Before | After |
|---|---|---|
| Fact Soldier | 2.71, over | 1.84 |
| Praying Man | 2.57, over | 1.91 |
| Threader | 2.00 | 1.38 |

## Group measures (step 5.2)

Measured 2026-12-25 with `check_enemy_cost.sh`, on the same machine with one other build running, 256 of each
enemy. The version before was not timed beside it. "Gathering allies" is the part this step moved into the
engine, timed on its own; the squad code it replaced took 14, 21 and 15% of deciding before step 2.

| Enemy | Seeing, remembering and deciding, best of three (limit 2.5 ms) | Deciding, one run | Gathering allies | Times a tick |
|---|---|---|---|---|
| Fact Soldier | 1.62 | 1.29 | 0.13, 10% | 8.6 |
| Praying Man | 1.99 | 1.62 | 0.35, 21% | 22.5 |
| Threader | 1.77 | 1.48 | 0.38, 25% | 25.0 |

One gathering looks at every agent in the pass, about 15 microseconds for 256, so this grows with the square of a
crowd that decides together.
