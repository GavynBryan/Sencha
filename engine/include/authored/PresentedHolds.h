#pragma once

#include <authored/VerbBinding.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>

#include <compare>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

class VerbDispatcher;
class World;

// Which of a presenter's holds one is.
struct PresentedHoldName
{
    // Who it is shown for: the hold is this entity's, and goes with it.
    EntityId Of;
    std::uint64_t What = 0;
    std::uint64_t Part = 0;

    friend auto operator<=>(const PresentedHoldName&, const PresentedHoldName&) = default;
};

// Why one was refused may pass by itself: an asset still loading, every voice in use.
inline constexpr std::uint64_t kRefusedHoldRetryTicks = 60;

// The holds one machine takes to show something that lasts. Whoever knows what is going on names, in
// each pass, everything there is to show; whatever goes unnamed is let go of as the pass ends.
class PresentedHolds
{
public:
    // `kind` keeps its leases apart from those another holder takes for the same entity.
    explicit PresentedHolds(std::string_view kind)
        : Kind(kind)
    {
    }

    void BeginPass(std::uint64_t tick);
    // False when it is to be taken: it is new, what it is on was not here or has gone, or it was refused
    // kRefusedHoldRetryTicks ago.
    [[nodiscard]] bool Keep(VerbDispatcher& verbs, const World& world, const PresentedHoldName& name);
    // It is taken as the pass ends, in place of what went by `name`: refused, nothing is held by it. `source` names no
    // gravity frame: what a lease shows falls as what it is on.
    void Take(VerbDispatcher& verbs, const PresentedHoldName& name, const CompiledVerbBinding& binding,
              std::span<const AuthoredValue> inputs, const VerbInvocationSource& source);
    // A held one whose lease updates is updated as the pass ends when `inputs` differ from those it was
    // given; one that does not update keeps what it was taken with.
    void Follow(VerbDispatcher& verbs, const PresentedHoldName& name, const CompiledVerbBinding& binding,
                std::span<const AuthoredValue> inputs, const VerbInvocationSource& source);
    // It cannot be taken as it was named.
    void Refuse(VerbDispatcher& verbs, const PresentedHoldName& name);
    // Lets go, newest first, and only then takes, so that two of one thing are never held at once. One
    // taken again while held is updated when its lease updates, and acquired again when it does not.
    void EndPass(VerbDispatcher& verbs, const VerbInvocationSource& source);

    [[nodiscard]] std::size_t Count() const { return Holds.size(); }
    [[nodiscard]] std::size_t HeldNow() const { return CountOf(Status::Held); }
    [[nodiscard]] std::size_t RefusedNow() const { return CountOf(Status::Refused); }

private:
    enum class Status : std::uint8_t
    {
        Held,
        Waiting,
        Refused,
    };

    struct Hold
    {
        PresentedHoldName Name;
        LeaseOwner Owner;
        CompiledVerbBinding Binding{};
        std::vector<AuthoredValue> Inputs{};
        VerbInvocationSource Source{};
        // Counts up with each hold taken.
        std::uint64_t Order = 0;
        std::uint64_t RefusedAt = 0;
        Status Is = Status::Waiting;
        bool Named = false;
        bool Asked = false;
    };

    // The one that goes by `name`, new or not.
    Hold& Name(const PresentedHoldName& name);
    void LetGo(VerbDispatcher& verbs, const VerbInvocationSource& source);
    void TakeAsked(VerbDispatcher& verbs);
    // Updated when it is held already and its lease updates; acquired otherwise.
    static VerbAdmission Taken(VerbDispatcher& verbs, const Hold& hold);
    static void Release(VerbDispatcher& verbs, Hold& hold);
    [[nodiscard]] std::size_t CountOf(Status status) const;

    std::string_view Kind;
    // By name.
    std::vector<Hold> Holds;
    // Places in Holds.
    std::vector<std::size_t> Turns;
    std::uint64_t LastOrder = 0;
    std::uint64_t Tick = 0;
};
