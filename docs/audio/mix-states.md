# Mix states

A `mix.state` data asset is a temporary change to the mix: which buses are quieter, muffled or wavering,
and how fast that comes and goes. Music under speech, a muffled world under water and a cut to silence are all mix
states. Something holds one for as long as it should last, and nobody has to put the mix back.

```json
{
  "type": "mix.state",
  "version": 1,
  "data": {
    "changes": [
      { "bus": "Music", "gain": 0.4 },
      { "bus": "World", "gain": 0.7, "low_pass": 4000 }
    ],
    "fade_in": 0.2,
    "linger": 1.5,
    "fade_out": 1.2
  }
}
```

| Member | Meaning | Left out |
| --- | --- | --- |
| `changes` | One for each bus it changes. A bus carries those under it along ([runtime.md](runtime.md), "Buses"). | required |
| `gain` | Multiplies the bus's volume, from 0 to 1. | 1 |
| `low_pass` | Cuts what is above this many hertz. Around 800 is under water. | nothing is cut |
| `waver` | Its pitch drifts slowly this many semitones up and down, as sound under water seems to. 0.25 to 0.5 is about right. | steady |
| `fade_in`, `fade_out` | Seconds to come in and to go. 0 is at once. | 0.25, 1 |
| `linger` | Seconds it stays once nothing holds it, before it fades out. | 0 |

A state with no changes, or two for one bus, is refused.

## Holding one

| Way | For |
| --- | --- |
| `mix_state` in a sound definition | speech: in force while the sound plays within reach |
| `audio.mix` lease | content: an ability's phase |
| `submerged_mix` on a `FluidVolume` | under water: in force while the listener is in it ([fluid-volumes.md](../physics/fluid-volumes.md)) |
| `HoldDataAsset<MixState>` (`presentation/DataAssetHolds.h`) | code, with a `PresentationOwner` |

Code that holds a state keeps it loaded, and releases what it holds. The others do both by themselves. An `audio.mix`
lease is refused where nothing can be heard, and changes the mix only on the machine that holds it.

A state held by several at once is in force once: two people talking lower the music no further than one. It
fades out when the last lets go, and one taken up again half way out comes back from there.
Give speech a `linger` longer than the pauses between lines, and the music stays down for a whole conversation.

A waver moves every sound on the bus together, wavers that reach one sound add up, and what is already ringing in the room does not waver. Leave it off the
bus music is on, where it sounds out of tune.

Different states in force together multiply, and the lowest low pass wins. The order they came in does not matter.

A hold ends when its holder entity dies or is unloaded, so nothing is left behind
([presentation-contributions.md](../renderer/presentation-contributions.md)). Fades run on wall time, so
they go on while the game is paused.

Speech must not be on a bus its own mix state lowers, nor on one under such a bus, or it lowers itself. Give it a bus beside
the music and the world. A sound the player has turned down to nothing still holds its state, as it still shows its caption.

## Who does what

`MixFader` (`audio/MixFader.h`) keeps how far in each state is and hands the buses the result once a frame, as
`AudioService::SetBusChanges`. `AudioSystem` gathers what is held: from `DataAssetHolds<MixState>` on the World, and
from the sounds playing. The game's own bus volumes and the player's are never written.

A change that names a bus the game does not have does nothing. The log names the first when that starts, and says
how often it happened once it stops. The same goes for something held that is not a mix state. A sound whose mix state cannot be loaded does not load either, as with its clips. A state edited
while the game runs changes at once.
