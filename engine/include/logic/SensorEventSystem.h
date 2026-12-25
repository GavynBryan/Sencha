#pragma once

#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <vector>

class AuthoredEventDispatcher;
class EngineSchedule;
class Logger;
class LoggingProvider;
class SensorOverlaps;
class SystemOrder;
class World;
struct FixedLogicContext;
struct ZoneResidencyContext;

// Activators asking to interact with the volumes they stand in, admitted by
// trigger.interact and announced at the first pass after the tick they asked in.
// A World resource so the verb's provider needs nothing but the World.
struct SensorInteractions
{
    struct Request
    {
        EntityId Activator;
        std::uint64_t Tick = 0;
    };

    std::vector<Request> Requests;
    std::size_t Capacity = 64;
    std::uint64_t Refused = 0;

    [[nodiscard]] bool Admit(EntityId activator, std::uint64_t tick)
    {
        if (Requests.size() >= Capacity)
        {
            ++Refused;
            return false;
        }
        Requests.push_back(Request{ activator, tick });
        return true;
    }
};

// Announces, at each sensor, what the last physics sample saw cross it and who
// inside asked to interact. Every machine announces what its own physics saw.
class SensorEventSystem
{
public:
    SensorEventSystem(AuthoredEventDispatcher& events, Logger& log)
        : Events(events)
        , Log(log)
    {
    }

    static void Order(SystemOrder& order);

    void FixedLogic(FixedLogicContext& ctx);
    void ZoneResidency(ZoneResidencyContext& ctx);

private:
    void ReportLosses(const SensorOverlaps& overlaps);
    void AnnounceSample(const SensorOverlaps& overlaps);
    void AnnounceInteractions(SensorInteractions& requests, const SensorOverlaps* overlaps, std::uint64_t now);

    AuthoredEventDispatcher& Events;
    Logger& Log;
    std::uint64_t NextSampleTick = 0;
    std::uint64_t ReportedOverflows = 0;
    std::uint64_t ReportedRefusedSeeds = 0;
};

// The system and its World's interaction queue.
SensorEventSystem& RegisterSensorEventSystem(EngineSchedule& schedule, World& world, AuthoredEventDispatcher& events,
                                             LoggingProvider& logging);
