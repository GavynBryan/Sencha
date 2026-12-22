# Mix states

A `mix.state` data asset is a temporary change to the mix: which buses are quieter or muffled, and how
fast that comes and goes. Music under speech, a muffled world under water and a cut to silence are all mix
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
    "fade_out": 1.2
  }
}
```

| Member | Meaning | Left out |
| --- | --- | --- |
| `changes` | One for each bus it changes. A bus carries those under it along ([runtime.md](runtime.md), "Buses"). | required |
| `gain` | Multiplies the bus's volume, from 0 to 1. | 1 |
| `low_pass` | Cuts what is above this many hertz. Around 800 is under water. | nothing is cut |
| `fade_in`, `fade_out` | Seconds to come in, and to go once nothing holds it. 0 is at once. | 0.25, 1 |

A state with no changes, or two for one bus, is refused.

## Holding one

| Way | For |
| --- | --- |
| `mix_state` in a sound definition | speech: in force while the sound plays within reach |
| `audio.mix` lease | content: an ability's phase, a response |
| `HoldMixState` (`audio/MixStateHolds.h`) | code, with a `PresentationOwner` |

A state held by several at once is in force once: two people talking lower the music no further than one. It
fades out when the last lets go, and one taken up again half way out comes back from there.
Give speech a `fade_out` longer than the gaps between lines, and the music stays down for a conversation.

Different states in force together multiply, and the lowest low pass wins. The order they came in does not matter.

A hold ends with its holder, so one that dies or is unloaded leaves nothing behind
([presentation-contributions.md](../renderer/presentation-contributions.md)). Fades run on wall time, so
they go on while the game is paused.

A sound's bus should not be one its own mix state lowers, or it lowers itself. Put speech on a bus beside the music and the world,
not under either. A sound the player has turned down to nothing still holds its state, as it still shows its caption.

## Who does what

`MixFader` (`audio/MixFader.h`) keeps how far in each state is and hands the buses the result once a frame, as
`AudioService::SetBusChanges`. `AudioSystem` gathers what is held: from `MixStateHolds` on the World, and
from the sounds playing. The game's own bus volumes and the player's are never written.

A change that names a bus the game does not have is logged once and does nothing. A state edited
while the game runs changes at once.
