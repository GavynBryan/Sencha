#pragma once

#include <authored/AuthoredEvaluator.h>
#include <logic/graph/LogicGraphRunner.h>
#include <logic/steps/LogicStepRun.h>

#include <cstdint>
#include <vector>

// Where in the table something stands: which instance of which frame.
struct LogicPlace
{
    std::uint16_t Frame = 0;
    std::uint16_t Instance = 0;
};

// What a running graph reads and writes from one place in it.
class LogicGraphMemory final : public LogicStepMemory
{
public:
    LogicGraphMemory(LogicGraphRun& run, const World& world, LogicPlace place, std::vector<std::uint32_t>* written = nullptr)
        : Run(run)
        , Entities(world)
        , Place(place)
        , Written(written)
    {
    }

    // Answers `value` for `input`, as if it were already kept there.
    void Offer(std::uint16_t input, const AuthoredValue& value)
    {
        OfferedInput = input;
        Offered = &value;
    }

    // Answers that `input` is not known, whatever is kept there.
    void OfferUnheard(std::uint16_t input)
    {
        OfferedInput = input;
        Offered = nullptr;
    }

    [[nodiscard]] AuthoredReading Find(std::uint16_t input, AuthoredValue& scratch) const override;
    [[nodiscard]] AuthoredValue* Writable(std::uint16_t input) override;

private:
    LogicGraphRun& Run;
    const World& Entities;
    LogicPlace Place;
    std::vector<std::uint32_t>* Written;
    std::uint16_t OfferedInput = kNoAuthoredInput;
    const AuthoredValue* Offered = nullptr;
};

[[nodiscard]] AuthoredReadContext LogicReadContext(const LogicGraphHost& host, const LogicGraphMemory& memory);

// Every entity inside `value` by its identity, so that it can be told apart from one whose
// zone is not loaded, and followed when that comes back. Gives one to an entity that has none.
void NameEntitiesByIdentity(World& world, AuthoredValue& value);

// Appends what `run` did in the tick `host` is at.
void KeepLogicGraphRecord(const LogicGraphRun& run, const LogicGraphHost& host, LogicGraphRecord record,
                          std::vector<LogicGraphRecord>& records);

// Fills the slots of the graph itself from its entity's EntitySlots, when those are not what filled them last.
void FillLogicGraphSlots(LogicGraphRun& run, const LogicGraphHost& host, std::vector<LogicGraphRecord>& records);

// Leaves the input as one that was never set.
void ForgetLogicValue(LogicGraphRun& run, const DataFieldSchema& field, std::uint32_t place);
