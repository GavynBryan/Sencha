#pragma once

class World;

// The engine's own answers to the zone layer (zone/ZoneRules.h), registered as
// its defaults: dynamic bodies cross docks and other bodies never do, a
// character stays home unless it carries CrossesZones, a projectile in flight
// crosses, a hunter travels on its own navigation profile and lands on that
// profile's floor beyond a dock (NavDockArrival), it hunts the focus subject
// it observed most recently, and, made where it thinks, it remembers that
// quarry and is sent after it.
// This unit is the one place that knows both zone/ and the modules that move
// and sense entities. Idempotent.
void RegisterEngineZoneRules(World& world);
