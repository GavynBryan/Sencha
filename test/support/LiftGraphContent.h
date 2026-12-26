#pragma once

#include "data/DataDocumentStore.h"
#include "documents/DocumentSourceSet.h"
#include "logic/LogicGraphReadings.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include "LooseContent.h"

#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

// A project on disk with one logic graph in it, "graphs/lift.sdata", and the documents an editor edits it through.

inline constexpr std::string_view kLift = "asset://graphs/lift.sdata";
inline constexpr std::string_view kExpress = "asset://graphs/express.sdata";

// One of every kind of step, and something that names each thing there is to name.
inline constexpr std::string_view kLiftData = R"({
  "parameters": [{ "key": "settle", "default": 1.5 }],
  "slots": [{ "key": "car", "component": "sencha.physics.joint" }, { "key": "doors", "most": 4 }, { "key": "button" }],
  "variables": [{ "key": "trips", "type": "integer", "starts": 0 }, { "key": "caller", "type": "entity" }],
  "start": "resting",
  "states": [
    { "key": "resting",
      "exits": [{ "key": "called", "on_event": "sensor.enter", "at": { "slot": "button" }, "to": "moving" }] },
    { "key": "moving",
      "holds": [{ "key": "shut", "hold": "joint.motor_hold", "arguments": { "joint": { "slot": "car" }, "mode": { "const": "position" }, "target": 0.0 } }],
      "exits": [{ "key": "lost", "when": [{ "gone": { "slot": "car" } }], "end": true }],
      "steps": [
        { "key": "start", "on_enter": true, "next": "count" },
        { "key": "count", "set": "trips", "to": 1, "next": "settle" },
        { "key": "settle", "wait": { "param": "settle" }, "next": "each" },
        { "key": "each", "for_each": "doors", "as": "door", "do": "open", "next": "branch" },
        { "key": "open", "hold": "joint.motor_hold", "arguments": { "joint": { "result": "door" }, "mode": { "const": "position" }, "target": 1.0 }, "until": "arrive" },
        { "key": "branch", "if": { "value": { "variable": "trips" }, "above": 3 }, "then": "arrive", "else": "pick" },
        { "key": "pick", "choose": "random", "options": [{ "do": "both" }, { "do": "race" }], "none": "both" },
        { "key": "both", "all_of": ["pause", "pause_too"], "next": "arrive" },
        { "key": "pause", "wait": 1.0 },
        { "key": "pause_too", "wait_until": [{ "gone": { "slot": "button" } }] },
        { "key": "race", "first_of": [{ "do": "listen" }, { "do": "timeout" }], "next": "arrive" },
        { "key": "listen", "wait_for": "sensor.enter", "at": { "slot": "button" }, "as": "heard" },
        { "key": "timeout", "wait": { "between": [2, 9] } },
        { "key": "arrive", "go_to": "resting" },
        { "key": "pressed", "on_event": "sensor.enter", "at": { "slot": "button" }, "as": "press", "next": "remember" },
        { "key": "remember", "set": "caller", "to": { "result": "press", "member": "activator" }, "next": "tell" },
        { "key": "tell", "signal": "Lift.Called", "at": { "slot": "car" }, "next": "leave" },
        { "key": "leave", "end": true } ] } ]
})";

inline std::string LogicGraphDocument(std::string_view data)
{
    return std::format(R"({{ "type": "logic.graph", "version": 1, "data": {} }})", data);
}

struct LiftGraphContent
{
    LiftGraphContent()
    {
        Write("graphs/lift.sdata", LogicGraphDocument(kLiftData));
        Write("graphs/words.sdata",
              R"({ "type": "gameplay.tag_declarations", "version": 1, "data": { "tags": ["Lift.Called"] } })");
        Discover();
    }

    ~LiftGraphContent()
    {
        Sources.DiscardAll();
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    LiftGraphContent(const LiftGraphContent&) = delete;
    LiftGraphContent& operator=(const LiftGraphContent&) = delete;

    // A graph that is the lift, and states nothing of its own.
    void WriteExpress()
    {
        Write("graphs/express.sdata",
              R"({ "type": "logic.graph", "version": 1, "extends": "asset://graphs/lift.sdata", "data": {} })");
        Discover();
    }

    void Write(std::string_view path, std::string_view text)
    {
        const std::filesystem::path file = Root / path;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << text;
    }

    void Discover()
    {
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    }

    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / std::format("sencha_lift_graph_{}", std::random_device{}());
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    ProjectVocabulary Vocabulary{ Assets, {} };
    LogicGraphReadings Readings{ Assets, Store, Vocabulary };
};
