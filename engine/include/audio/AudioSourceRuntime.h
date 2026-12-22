#pragma once

class CaptionRuntime;
class MixFader;
class MusicPlayer;
class SoundPlayer;

// World resource naming what the audio systems, hooks and verbs drive. Any pointer may
// be null, as all are in a world nothing presents. Plain data, safe to store off-thread
// during an async zone build; only the main thread dereferences it.
//
// Not the lifetime seam: a component's sound is held through the World's AssetStoreTable
// like every other asset field.
struct AudioSourceRuntime
{
    SoundPlayer* Sounds = nullptr;
    CaptionRuntime* Captions = nullptr;
    MixFader* Mix = nullptr;
    MusicPlayer* Music = nullptr;
};
