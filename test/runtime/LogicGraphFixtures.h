#pragma once

#include <string_view>

// Graphs a level would have, made of the engine's own words.

inline constexpr std::string_view kLockInPath = "asset://graphs/lock_in.sdata";
inline constexpr std::string_view kWavePath = "asset://graphs/wave.sdata";
inline constexpr std::string_view kTwoWavesPath = "asset://graphs/two_waves.sdata";
inline constexpr std::string_view kTimedPuzzlePath = "asset://graphs/timed_puzzle.sdata";
inline constexpr std::string_view kStormPath = "asset://graphs/storm.sdata";
inline constexpr std::string_view kLiftPath = "asset://graphs/lift.sdata";

// The data the storm names.
inline constexpr std::string_view kStormMusicPath = "asset://music/storm.sdata";
inline constexpr std::string_view kThunderPath = "asset://shakes/thunder.sdata";

// The doors shut behind whoever enters, and open once everything that came is gone.
inline constexpr std::string_view kLockIn = R"({
    "label": "Lock-in",
    "parameters": [{ "key": "settle", "default": 1.5 }],
    "slots": [
        { "key": "volume", "component": "sencha.physics.collider" },
        { "key": "doors", "component": "sencha.physics.joint", "most": 4 },
        { "key": "places", "most": 6 } ],
    "states": [
        { "key": "waiting",
          "exits": [{ "key": "entered", "on_event": "sensor.enter", "at": { "slot": "volume" }, "to": "fighting" }] },
        { "key": "fighting",
          "steps": [
            { "key": "start", "on_enter": true, "next": "shut" },
            { "key": "shut", "for_each": "doors", "as": "door", "do": "shut_door", "next": "settle" },
            { "key": "shut_door", "hold": "joint.motor_hold",
              "arguments": { "joint": { "result": "door" }, "mode": { "const": "position" }, "target": 0 } },
            { "key": "settle", "wait": { "param": "settle" }, "next": "arrive" },
            { "key": "arrive", "for_each": "places", "as": "place", "do": "spawn", "next": "open" },
            { "key": "spawn", "hold": "scene.spawn_hold", "next": "gone", "failed": "missing",
              "arguments": { "scene": { "asset": "asset://scenes/guard.sscene" }, "at": { "result": "place" } } },
            { "key": "gone", "wait_hold": "spawn" },
            { "key": "missing", "verb": "counter.add", "arguments": { "name": { "tag": "Test.Red" } } },
            { "key": "open", "go_to": "open" } ] },
        { "key": "open",
          "steps": [
            { "key": "start", "on_enter": true, "next": "done" },
            { "key": "done", "verb": "counter.set", "next": "end",
              "arguments": { "name": { "tag": "Encounter.Done" }, "value": 1 } },
            { "key": "end", "end": true } ] } ] })";

// Scenes at a list of places, a moment apart, until the last is gone.
inline constexpr std::string_view kWave = R"({
    "label": "Wave",
    "parameters": [{ "key": "apart", "default": 0.5 }],
    "slots": [{ "key": "places", "most": 4 }, { "key": "told", "optional": true }],
    "states": [
        { "key": "arriving",
          "steps": [
            { "key": "start", "on_enter": true, "next": "each" },
            { "key": "each", "for_each": "places", "as": "place", "in_turn": true, "do": "spawn", "next": "end" },
            { "key": "spawn", "hold": "scene.spawn_hold", "next": "apart",
              "arguments": { "scene": { "asset": "asset://scenes/guard.sscene" }, "at": { "result": "place" } } },
            { "key": "apart", "wait": { "param": "apart" }, "next": "gone" },
            { "key": "gone", "wait_hold": "spawn" },
            { "key": "end", "end": true } ] } ] })";

// Another graph used twice in one state, each with its own places and settings.
inline constexpr std::string_view kTwoWaves = R"({
    "label": "Two waves",
    "slots": [{ "key": "near", "most": 4 }, { "key": "far", "most": 2 }],
    "states": [
        { "key": "waves",
          "steps": [
            { "key": "start", "on_enter": true, "next": "both" },
            { "key": "both", "all_of": ["near", "far"], "next": "end" },
            { "key": "near", "graph": { "data": "asset://graphs/wave.sdata" },
              "slots": { "places": { "slot": "near" }, "told": { "port": "self" } } },
            { "key": "far", "graph": { "data": "asset://graphs/wave.sdata" },
              "slots": { "places": { "slot": "far" } }, "parameters": [{ "key": "apart", "value": 2 }] },
            { "key": "end", "end": true } ] } ] })";

// Two plates pressed within a few seconds of each other.
inline constexpr std::string_view kTimedPuzzle = R"({
    "label": "Timed puzzle",
    "parameters": [{ "key": "time", "default": 5 }],
    "slots": [{ "key": "first" }, { "key": "second" }, { "key": "door", "component": "sencha.physics.joint" }],
    "variables": [{ "key": "who", "type": "entity" }],
    "states": [
        { "key": "unsolved",
          "steps": [
            { "key": "pressed", "on_event": "sensor.enter", "at": { "slot": "first" }, "as": "press", "next": "who" },
            { "key": "who", "set": "who", "to": { "result": "press", "member": "activator" }, "next": "race" },
            { "key": "race", "first_of": [{ "do": "other", "then": "solve" }, { "do": "late" }] },
            { "key": "other", "wait_for": "sensor.enter", "at": { "slot": "second" } },
            { "key": "late", "wait": { "param": "time" } },
            { "key": "solve", "go_to": "solved" } ] },
        { "key": "solved",
          "holds": [{ "key": "door", "hold": "joint.motor_hold",
                      "arguments": { "joint": { "slot": "door" }, "mode": { "const": "position" }, "target": 90 } }],
          "steps": [
            { "key": "start", "on_enter": true, "next": "tell" },
            { "key": "tell", "announce": "counter.changed",
              "with": { "name": { "tag": "Puzzle.Solved" }, "value": 1, "holder": { "variable": "who" } } } ] } ] })";

// Thunder at drawn intervals for as long as it lasts, never the same twice running.
inline constexpr std::string_view kStorm = R"({
    "label": "Storm",
    "variables": [{ "key": "strength", "type": "number", "starts": 0.5 }],
    "states": [
        { "key": "raging",
          "holds": [{ "key": "music", "hold": "audio.music",
                      "arguments": { "track": { "data": "asset://music/storm.sdata" }, "priority": 3 } }],
          "exits": [{ "key": "over", "when": [{ "query": "counter.value",
                      "arguments": { "name": { "tag": "Storm.Calm" } }, "require": { "min": 1 } }], "end": true }],
          "steps": [
            { "key": "start", "on_enter": true, "next": "between" },
            { "key": "between", "wait": { "between": [2, 9] }, "next": "which" },
            { "key": "which", "choose": "shuffled",
              "options": [{ "do": "far" }, { "do": "near", "weight": 0.5 }, { "do": "between" }] },
            { "key": "far", "set": "strength", "to": 0.3, "next": "thunder" },
            { "key": "near", "set": "strength", "to": 1, "next": "thunder" },
            { "key": "thunder", "verb": "camera.shake", "next": "between",
              "arguments": { "profile": { "data": "asset://shakes/thunder.sdata" },
                             "scale": { "variable": "strength" } } } ] } ] })";

// A platform called from either of two floors, which stops where it is when told to.
inline constexpr std::string_view kLift = R"({
    "label": "Lift",
    "parameters": [{ "key": "height", "default": 6 }],
    "slots": [
        { "key": "platform", "component": "sencha.physics.joint" }, { "key": "lower_call" }, { "key": "upper_call" }],
    "states": [
        { "key": "down",
          "holds": [{ "key": "stay", "hold": "joint.motor_hold",
                      "arguments": { "joint": { "slot": "platform" }, "mode": { "const": "position" }, "target": 0 } }],
          "exits": [{ "key": "called", "on_event": "sensor.interact", "at": { "slot": "upper_call" }, "to": "rising" }] },
        { "key": "rising",
          "holds": [{ "key": "rise", "hold": "joint.motor_hold",
                      "arguments": { "joint": { "slot": "platform" }, "mode": { "const": "velocity" }, "target": 1.5 } }],
          "exits": [
            { "key": "called_back", "on_event": "sensor.interact", "at": { "slot": "lower_call" }, "to": "sinking" },
            { "key": "arrived", "when": [{ "value": { "query": "joint.position",
                "arguments": { "joint": { "slot": "platform" } } }, "at_least": { "param": "height" } }], "to": "up" }],
          "steps": [{ "key": "stop", "on_signal": "Lift.Stop", "next": "stopped" }, { "key": "stopped", "go_to": "stopped" }] },
        { "key": "up",
          "holds": [{ "key": "stay", "hold": "joint.motor_hold",
                      "arguments": { "joint": { "slot": "platform" }, "mode": { "const": "position" },
                                     "target": { "param": "height" } } }],
          "exits": [{ "key": "called", "on_event": "sensor.interact", "at": { "slot": "lower_call" }, "to": "sinking" }] },
        { "key": "sinking",
          "holds": [{ "key": "sink", "hold": "joint.motor_hold",
                      "arguments": { "joint": { "slot": "platform" }, "mode": { "const": "velocity" }, "target": -1.5 } }],
          "exits": [
            { "key": "called_back", "on_event": "sensor.interact", "at": { "slot": "upper_call" }, "to": "rising" },
            { "key": "arrived", "when": [{ "value": { "query": "joint.position",
                "arguments": { "joint": { "slot": "platform" } } }, "at_most": { "const": 0 } }], "to": "down" }],
          "steps": [{ "key": "stop", "on_signal": "Lift.Stop", "next": "stopped" }, { "key": "stopped", "go_to": "stopped" }] },
        { "key": "stopped",
          "exits": [
            { "key": "down", "on_event": "sensor.interact", "at": { "slot": "lower_call" }, "to": "sinking" },
            { "key": "up", "on_event": "sensor.interact", "at": { "slot": "upper_call" }, "to": "rising" }] } ] })";
