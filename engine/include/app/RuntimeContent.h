#pragma once

#include <assets/runtime/RuntimeAssets.h>
#include <world/serialization/SceneSerializationContext.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class Engine;
class EngineSchedule;
class Logger;
class MixFader;
class MusicPlayer;
class RuntimeWorld;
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
// owner for. Mount and Publish compose, and Disconnect gives back.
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

    // Mounts the engine's own content, then every root in RuntimeConfig::ContentRoots, in
    // order: each may replace what those before it hold.
    void Mount();

    // Publishes the stack: the world resources that read through it, the spawn
    // services that resolve scenes through it, and the render pipeline's stores.
    void Publish(World& world);

    // The systems that load again what failed once its file appears, and bring what
    // was made from an asset up to date when it reloads. A host asks for reloads.
    void RegisterSystems(EngineSchedule& schedule);

    // The exact reverse of Publish, plus the world-resource caches that hold
    // leases into this stack. Idempotent, and required before destruction:
    // nothing may hold a lease into Assets() after it returns.
    void Disconnect(RuntimeWorld& runtime);

    [[nodiscard]] RuntimeAssets& Assets();
    [[nodiscard]] const RuntimeAssets& Assets() const;

    // The one context zone loads and scene spawns resolve handles through.
    [[nodiscard]] SceneSerializationContext& SceneContext();

    // The mounted roots that are folders, in configuration order. A package has no source to watch.
    [[nodiscard]] std::span<const std::filesystem::path> LooseRoots() const;

private:
    void MountRoot(const std::filesystem::path& root);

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

    std::vector<std::filesystem::path> MountedFolders;
    bool Published = false;
};
