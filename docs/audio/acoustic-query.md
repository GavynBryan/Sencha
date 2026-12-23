# The acoustic query

`AcousticQuery` (`engine/include/spatial/acoustic/AcousticQuery.h`) answers how sound gets from one
position to another: how far it goes, what it loses, and where it seems to come from. It reads what
[the acoustic bake](acoustic-bake.md) made of each zone. It knows no sound, no listener and no
character, so what plays a sound and what perceives one get the same answer. Nothing plays through it
yet.

```cpp
query.StandAt(zones, ear);
const AcousticMix mix = MixArrivals(query.Ask(sound, losses), ear, gainAt);
```

`StandAt` is the end asked about most: the player's ear, or a sound that many characters may hear.

## What is heard

| Arrival | When | What it loses |
| --- | --- | --- |
| Direct | nothing solid on the straight line | nothing |
| Through | something solid on it | each solid entered and each metre of it, by surface (`SolidLoss`) |
| Around | something solid on it, and the air leads round | each turn, and more where the opening it turns in is narrow |

A blocked sound has a Through and up to three Around, one for each opening it can leave the first room
by. Two doorways into one room are two arrivals, so walking from one to the other moves the sound over
instead of switching it. `MixArrivals` adds them as energy and never makes a blocked sound louder than
a clear one.

A loss is two numbers, `Decibels` for the whole and `HighDecibels` for the highs. The plan spoke of three
bands. A voice has one low-pass filter, which can follow two.

A sound going straight through a doorway loses nothing there. That is what keeps a sound from jumping
as it goes out of sight behind the frame: where the line is only just blocked, the way round has
almost no turn. In the tests a step of 2 cm past or through a doorway changes less than half a decibel.

Going round something in the same room, such as a pillar, takes up to 6 dB and 14 dB of the highs, by
how thick it is.

The numbers for turns, narrow openings and pillars are estimates nobody has listened to. They are
constants in `AcousticWalk.cpp` and `AcousticQuery.cpp`.

## How the walk goes

`AcousticWalk` goes out from where the query stands, nearest first, from opening to opening. Each step
ends at an opening, and where in that opening it passes is settled only when the next place is known, so
an opening 300 m wide is crossed where the way is shortest and not at its middle. Any number of
positions are then asked about without walking again.

It walks again when the position has moved half a metre, has come into another node, or a zone has come
or gone. In between it answers from the exact position.

A position just inside something solid, up to a metre, counts as in the nearest air. A camera or a sound
set into a wall is heard that way.

## Between zones

Zones are joined at their docks, when both are attached. The dock's rectangle is tested for air on both
sides that nothing in either zone stands between, and each connected open part becomes a way from one
zone's node to the other's. A shut wall behind a dock lets nothing by, and a dock's directions, which are
about streaming, are not asked. Detaching a zone takes its joins with it.

Two zones that touch without a dock are not joined: sound passes between them through walls and along a
clear line, and not round corners. Links are not followed yet.

## Limits

| Limit | Value | What happens past it |
| --- | --- | --- |
| Metres walked | 150 | What is farther is heard only through or directly. `Reached()` says so. |
| Nodes walked | 1,024 | The nearest are kept. `Reached()` says so. |
| Ways round heard at once | 3 | The longest are left out. |
| Places tested on a dock | 256 | A dock over 64 square metres is tested more than half a metre apart, and a gap smaller than that can be missed. |

What it costs, measured with these files at `-O2`:

| What | Time |
| --- | --- |
| A question, nine furnished rooms | 0.01 to 0.02 ms |
| Standing where it already stood | 0.01 ms |
| Walking again, nine furnished rooms | 0.02 to 0.03 ms |
| Walking again, a grid of 8,100 nodes, stopped at 1,024 | 5 ms |
| Joining at a doorway | 0.1 ms |
| Joining at a dock 16 m square, or at one 300 m by 40 m | 2 ms |

One thread at a time may use a query; `AcousticZones` is only read by it.
