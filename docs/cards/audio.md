# audio

Snapshot `97ed48e4` (2026-10-30). Layer: presentation.

## 1. Frame phases

- `Update` (Audio lane): `RunAudio` (`engine/src/app/EngineFramePhases.cpp:914`) runs `AudioSystem` (`engine/src/app/Engine.cpp:190`) and then `CaptionSystem` (`engine/src/app/Engine.cpp:193`).

## 2. Inputs

- Emitters, `AudioSourceComponent` (`engine/include/audio/AudioSourceComponent.h:29`), and captions, `AudioCaptionComponent` (`engine/include/audio/AudioCaptionComponent.h:24`), in active zones.
- Audio and caption settings from engine config; playback is turned off when no window is presented (`engine/src/app/Engine.cpp:187`).
- Sound definitions, `sound.definition` (`engine/include/audio/SoundDefinition.h`), and the view being drawn, `PresentedFrame`.
- Module dependencies: app, assets, authored, camera, core, ecs, math, time, world.

## 3. Outputs

- Playing voices on the SDL device, through `AudioService` (`engine/include/audio/AudioService.h:61`).
- Visible captions, `CaptionRuntime` (`engine/include/audio/CaptionRuntime.h:43`): consumed by app.

## 4. Central decisions

- `AudioSystem::Update` (`engine/src/audio/AudioSystem.cpp:51`): starts, restarts and stops voices as sources enter, leave and return to active zones, and lets go of one that is turned off.
- `SoundPlayer::Play` (`engine/src/audio/SoundPlayer.cpp`): picks a variation and applies the definition's limits. `SoundPlayer::Update` places every playing sound for the listener.
- `MixFader::Update` (`engine/src/audio/MixFader.cpp`): fades the mix states something holds in and out over the game's mix.
- `MusicPlayer::Update` (`engine/src/audio/MusicPlayer.cpp`): chooses the track wanted most and fades from one to the next.
- `CaptionSystem::Update` (`engine/src/audio/CaptionSystem.cpp:85`): starts, degrades and retires captions alongside their sources.
- `CaptionRuntime::BeginInternal` (`engine/src/audio/CaptionRuntime.cpp:152`): admits, merges or trims a caption by priority and recency.

## 5. Invariants

- A loop restarts across dormancy and a one-shot does not: `AudioSystemSweep.LoopRestartsAcrossDormancyAndOneShotDoesNot` (`test/runtime/AudioRuntimeTests.cpp`).
- Removal stops the voice and releases the sound: `AudioSourceLifetime.RemoveStopsTheVoiceAndLetsGoOfTheSound` (`test/runtime/AudioRuntimeTests.cpp`).
- A loop let go plays its end clip: `AudioVerbs.LettingGoOfALoopPlaysItsEndAndThenMakesRoom` (`test/runtime/SoundPlayerTests.cpp`).
- A mix state held twice counts once, and goes with its last holder: `MixFader.HeldTwiceItCountsOnce`, `AudioVerbs.AMixLastsAsLongAsTheLeaseAndNoLongerThanItsHolder` (`test/runtime/MixStateTests.cpp`).
- One track holds until the next is ready, and the two cross without a dip: `Music.OneTrackHoldsUntilTheNextIsReadyAndTheyCrossWithoutADip` (`test/runtime/MusicTests.cpp`).
- A sound is captioned while it is in reach: `CaptionSystemScene.ASoundIsCaptionedWhileItIsInReach` (`test/runtime/CaptionSystemTests.cpp`).
- Disabled playback opens no device: `AudioService.PlaybackDisabledOpensNoDevice` (`test/runtime/AudioRuntimeTests.cpp`).
- Priority-then-recency trim is deterministic: `CaptionPolicy.PriorityThenRecencyTrimIsDeterministic` (`test/runtime/CaptionRuntimeTests.cpp`).
- A rejected scene subtitle degrades to timed and closed captions drop: `CaptionSystemDegrade.RejectedSceneSubtitleDegradesToTimedAndCCDrops` (`test/runtime/CaptionSystemTests.cpp`).

### Unchecked

- None identified in this pass.

## 6. Size

- 2,540 lines in 26 files.
- CCN 14 `CaptionRuntime::BeginInternal` (`engine/src/audio/CaptionRuntime.cpp:152`).

## 7. Docs that contradict the code

- None identified in this pass.
