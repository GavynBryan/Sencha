#pragma once

#include "PerceptionHarness.h"

#include <perception/HearingSensor.h>
#include <perception/ObservationMemory.h>

#include <cstddef>

// A World whose ears sit at their entity's origin unless a test says otherwise.
struct HearingHarness : PerceptionHarness
{
    HearingHarness()
    {
        Entities.RegisterComponent<HearingSensor>();
        Entities.RegisterComponent<ObservationMemory>();
    }

    EntityId Ear(const Vec3d& position, float sensitivity = 1.0f)
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<WorldTransform>(entity, WorldTransform{ Transform3f(position, Quatf::Identity(), Vec3d::One()) });
        Entities.AddComponent<HearingSensor>(entity, HearingSensor{ .Sensitivity = sensitivity, .EarOffset = Vec3d::Zero() });
        return entity;
    }

    const Observation* Heard(EntityId observer, EntityId subject) const
    {
        const PerceptionSenses* senses = Entities.TryGetResource<PerceptionSenses>();
        return senses != nullptr ? Frame().Find(observer, senses->Hearing, subject) : nullptr;
    }

    std::size_t HeardCount(EntityId observer) const
    {
        const PerceptionSenses* senses = Entities.TryGetResource<PerceptionSenses>();
        const SenseScan* scan = Frame().ScanOf(observer, senses->Hearing);
        return scan != nullptr ? scan->Count : 0;
    }

    ScanCoverage CoverageOf(EntityId observer) const
    {
        return Frame().CoverageOf(observer, Entities.GetResource<PerceptionSenses>().Hearing);
    }
};
