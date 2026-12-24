#pragma once

#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <world/serialization/SceneSerializationContext.h>

#include <memory>
#include <optional>
#include <span>
#include <vector>

class Engine;
class EngineSchedule;
class Logger;
class MixFader;
class MusicPlayer;
class SoundPlayer;
class World;

//=============================================================================
// RuntimeContent
//
// The content a running process holds: the asset stack composed for what this
// process can carry, the roots it mounted into that stack, and the engine
// services pointed at it.
//
// It exists because those are one lifetime rather than several. A reference
// into the asset stack that outlives the stack calls through a destroyed vtable
// at shutdown -- a crash on the way out rather than at the mistake -- so the
// order in which those references are given back is a property worth having one
// owner for. Mount and Publish compose, Disconnect gives back, and the members
// are declared so that destruction alone would do the same thing.
//
// A level is not content: what is loaded right now has its own lifetime, is
// unloaded and reloaded while this stays up, and is owned by LoadedLevel.
//
// The engine and the logger are named collaborators; nothing here reaches into
// the game.
//=============================================================================
class RuntimeContent
{
public:
    RuntimeContent(Engine& engine, Logger& log);
    ~RuntimeContent();

    RuntimeContent(const RuntimeContent&) = delete;
    RuntimeContent& operator=(const RuntimeContent&) = delete;

    // Mounts every root in RuntimeConfig::ContentRoots, in order.
    void Mount();

    // Publishes the stack: the world resources that read through it, the spawn
    // services that resolve scenes through it, and the render pipeline's stores.
    void Publish(World& world);

    // The systems that retry what failed to load and follow what was reloaded.
    // What reloads, and when, is the host's.
    void RegisterSystems(EngineSchedule& schedule);

    // The exact reverse of Publish, plus the world-resource caches that hold
    // leases into this stack. Idempotent, and required before destruction:
    // nothing may hold a lease into Assets() after it returns.
    void Disconnect(World& world);

    [[nodiscard]] RuntimeAssets& Assets();
    [[nodiscard]] const RuntimeAssets& Assets() const;

    // The one context zone loads and scene spawns resolve handles through.
    [[nodiscard]] SceneSerializationContext& SceneContext();

    // The roots Mount resolved, in configuration order.
    [[nodiscard]] std::span<const ContentRootPaths> Roots() const;

private:
    Engine& Host;
    Logger& Log;

    // Declaration order is the destruction contract, and Disconnect mirrors it:
    // whatever holds a reference into the asset stack goes before the stack.
    std::optional<RuntimeAssets> Assets_;
    std::unique_ptr<SceneSerializationContext> SceneContextState;
    // Null in a process that holds no clips.
    std::unique_ptr<SoundPlayer> Sounds;
    std::unique_ptr<MixFader> Mix;
    // Null when Sounds is.
    std::unique_ptr<MusicPlayer> Music;

    std::vector<ContentRootPaths> MountedRoots;
    bool Published = false;
};
