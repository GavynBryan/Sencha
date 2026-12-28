#pragma once

#include "LiftGraphContent.h"

#include <string_view>

// A graph that waits for an event, a time, an answer, a verb and a hold, one after the other.
inline constexpr std::string_view kTrial = "asset://graphs/trial.sdata";
inline constexpr std::string_view kTrialData = R"({
  "parameters": [{ "key": "pause", "default": 0.5 }],
  "slots": [{ "key": "plate" }, { "key": "gates", "most": 4 }, { "key": "spare", "optional": true }],
  "start": "quiet",
  "states": [
    { "key": "quiet",
      "exits": [{ "key": "stepped", "on_event": "sensor.enter", "at": { "slot": "plate" }, "to": "trial" }] },
    { "key": "trial",
      "steps": [
        { "key": "begin", "on_enter": true, "next": "pause" },
        { "key": "pause", "wait": { "param": "pause" }, "next": "ask" },
        { "key": "ask", "wait_until": [{ "query": "claims.held", "arguments": { "holder": { "slot": "plate" },
            "group": { "tag": "Lift.Called" }, "claim": { "tag": "Lift.Called" } } }], "next": "take" },
        { "key": "take", "verb": "inventory.take", "as": "taken",
          "arguments": { "pickup": { "slot": "plate" }, "into": { "slot": "spare" } },
          "on_refused": { "*": "fail" }, "next": "wear" },
        { "key": "wear", "verb": "equipment.equip",
          "arguments": { "wearer": { "slot": "plate" }, "entry": { "result": "taken" } }, "next": "drive" },
        { "key": "drive", "hold": "movement.burst",
          "arguments": { "target": { "slot": "plate" }, "direction": { "const": [0, 0, 1] } }, "next": "over" },
        { "key": "over", "wait_hold": "drive", "next": "win", "failed": "fail" },
        { "key": "win", "go_to": "won" },
        { "key": "fail", "go_to": "lost" } ] },
    { "key": "won" },
    { "key": "lost",
      "exits": [{ "key": "marked", "when": [{ "entity": { "slot": "plate" }, "tags": { "any": ["Lift.Called"] } }], "to": "quiet" },
                { "key": "gone", "when": [{ "gone": { "slot": "plate" } }], "end": true }] } ]
})";

struct RehearsedGraph : LiftGraphContent
{
    RehearsedGraph()
    {
        Write("graphs/trial.sdata", LogicGraphDocument(kTrialData));
        Discover();
    }
};
