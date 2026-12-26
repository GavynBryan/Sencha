#include <authored/VerbDispatcher.h>

#include <assets/data/DataAssetCache.h>
#include <authored/CosmeticVerbLog.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistentEntityIndex.h>

#include <cassert>
#include <utility>

namespace
{
// Whether `step` takes or keeps a hold.
bool Holds(LeaseStep step)
{
    return step == LeaseStep::Acquire || step == LeaseStep::Update;
}

// Whether `step` is one `definition` takes: an instant verb none, a lease a hold, and an update only if it declares one.
bool StepFits(const VerbDefinition& definition, LeaseStep step)
{
    if (step == LeaseStep::Update && !definition.Updates)
        return false;
    return (definition.Kind == VerbKind::Lease) == Holds(step);
}

bool ShowsOnce(const VerbDefinition& definition)
{
    return definition.Kind == VerbKind::Instant && definition.Scope == AuthoredScope::Cosmetic;
}
} // namespace

const char* VerbAdmissionName(VerbAdmission admission)
{
    switch (admission)
    {
    case VerbAdmission::Accepted: return "accepted";
    case VerbAdmission::UnresolvedBinding: return "unresolved binding";
    case VerbAdmission::StaleBinding: return "stale binding";
    case VerbAdmission::Unavailable: return "no implementation";
    case VerbAdmission::InvalidArguments: return "invalid arguments";
    case VerbAdmission::Refused: return "refused";
    case VerbAdmission::QueueFull: return "queue full";
    case VerbAdmission::Reentrant: return "reentrant dispatch";
    case VerbAdmission::UnresolvedReference: return "unresolved reference";
    case VerbAdmission::ScopeMismatch: return "scope mismatch";
    case VerbAdmission::KindMismatch: return "kind mismatch";
    case VerbAdmission::NotAuthority: return "not the authority";
    }
    return "unknown";
}

VerbDispatcher::VerbDispatcher(const VerbRegistry& registry)
    : Verbs(registry)
    , Link(std::make_shared<VerbBindingToken::Link>())
{
    Link->Target = this;
}

VerbDispatcher::~VerbDispatcher()
{
    // Tokens outliving this become inert rather than dangling. Whichever way a
    // host declared its members, unbinding late is safe and unbinding early is
    // correct.
    Link->Target = nullptr;
}

VerbDispatcher::Implementation* VerbDispatcher::Find(VerbId verb)
{
    if (!verb.IsValid() || VerbRegistry::IndexOf(verb) >= Implementations.size())
        return nullptr;
    Implementation& entry = Implementations[VerbRegistry::IndexOf(verb)];
    return entry.Invoke != nullptr ? &entry : nullptr;
}

const VerbDispatcher::Implementation* VerbDispatcher::Find(VerbId verb) const
{
    if (!verb.IsValid() || VerbRegistry::IndexOf(verb) >= Implementations.size())
        return nullptr;
    const Implementation& entry = Implementations[VerbRegistry::IndexOf(verb)];
    return entry.Invoke != nullptr ? &entry : nullptr;
}

bool VerbDispatcher::HasImplementation(VerbId verb) const
{
    return Find(verb) != nullptr;
}

VerbBindingToken VerbDispatcher::BindErased(VerbId verb, void* target, InvokeFn invoke)
{
    // Replacing an implementation under a call that is running inside it would
    // leave the frame executing code the dispatcher no longer points at.
    assert(!Dispatching && "an implementation cannot be bound from inside a dispatch");
    if (Dispatching || target == nullptr || invoke == nullptr || !Verbs.IsLive(verb))
        return {};

    const std::size_t slot = VerbRegistry::IndexOf(verb);
    if (slot >= Implementations.size())
        Implementations.resize(slot + 1);

    Implementation& entry = Implementations[slot];
    entry.Target = target;
    entry.Invoke = invoke;
    entry.Generation = VerbBindingGeneration{ ++NextGeneration };
    entry.Revision = Verbs.Revision(verb);

    return VerbBindingToken(Link, verb, entry.Generation);
}

void VerbDispatcher::Deliver(const VerbDefinition& definition, VerbId verb, AuthoredValue& result)
{
    if (AuthoredValueSatisfiesField(result, *definition.Result))
        return;
    result = AuthoredValue{};
    const std::size_t slot = VerbRegistry::IndexOf(verb);
    if (ResultDefectReported.size() <= slot)
        ResultDefectReported.resize(slot + 1, false);
    if (ResultDefectReported[slot] || Log == nullptr)
        return;
    ResultDefectReported[slot] = true;
    Log->Error("'{}' accepted without answering the result it declares, or with one of the wrong kind; the "
               "producer received none",
               definition.Name);
}

void VerbDispatcher::Release(VerbId verb, VerbBindingGeneration generation)
{
    assert(!Dispatching && "an implementation cannot be unbound from inside a dispatch");
    if (Dispatching)
        return;

    Implementation* entry = Find(verb);
    // A token from the previous implementation must not remove the one that
    // replaced it.
    if (entry == nullptr || entry->Generation != generation)
        return;

    *entry = Implementation{};
}

void VerbDispatcher::RecordTrace(VerbTraceEvent event,
                                 VerbAnswer answer,
                                 const VerbInvocation& invocation)
{
    if (Trace_ == nullptr)
        return;
    Trace_->Record(VerbTraceRecord{
        .Event = event,
        .Status = answer.Status,
        .Detail = answer.Detail,
        .Verb = invocation.Verb,
        .Id = invocation.Id,
        .Parent = invocation.Parent,
        .Binding = invocation.Binding,
        .Producer = invocation.Producer,
        .Instigator = invocation.Instigator,
    });
}

VerbInvocation VerbDispatcher::Begin(VerbId verb, const VerbInvocationSource& source)
{
    // Every attempt takes its own id, accepted or not, so a refusal in the
    // trace can never share a number with an execution that came later. An
    // operation that queues work has the id to put in the record it queues;
    // the accepted sequence simply has gaps where refusals were.
    VerbInvocation invocation;
    invocation.Verb = verb;
    invocation.Id = InvocationId{ ++NextInvocation };
    invocation.Parent = source.Parent;
    invocation.Producer = source.Producer;
    invocation.Instigator = source.Instigator;
    invocation.Tick = source.Tick;
    return invocation;
}

bool VerbDispatcher::IsRelayed(const VerbDefinition& definition, const VerbInvocationSource& source) const
{
    return CosmeticLog != nullptr && source.RelayToPeers && definition.Scope == AuthoredScope::Cosmetic;
}

GravityFrame VerbDispatcher::GravityFrameShownWith(const VerbInvocationSource& source) const
{
    if (source.GravityFrame != nullptr)
        return GravityFrameForEffect(*source.GravityFrame);
    return SourceWorld != nullptr ? GravityFrameForEffect(GravityFrameOfRoot(*SourceWorld, source.Producer)) : GravityFrame{};
}

VerbAnswer VerbDispatcher::Call(Implementation& entry, const VerbInvocation& invocation)
{
    // Scoped rather than a pair of assignments: an implementation that throws
    // would otherwise leave the dispatcher permanently refusing every later
    // request as reentrant.
    struct DispatchScope
    {
        explicit DispatchScope(bool& flag) : Flag(flag) { Flag = true; }
        ~DispatchScope() { Flag = false; }
        bool& Flag;
    };

    const DispatchScope scope(Dispatching);
    return entry.Invoke(entry.Target, invocation);
}

VerbInvocationResult VerbDispatcher::Invoke(const CompiledVerbBinding& binding,
                                            std::span<const AuthoredValue> inputs,
                                            const VerbInvocationSource& source,
                                            AuthoredValue* result)
{
    return Dispatch(binding, inputs, source, {}, LeaseStep::None, result);
}

VerbInvocationResult VerbDispatcher::AcquireLease(const CompiledVerbBinding& binding,
                                                  std::span<const AuthoredValue> inputs,
                                                  const LeaseOwner& owner,
                                                  const VerbInvocationSource& source)
{
    const VerbInvocationResult result = Dispatch(binding, inputs, source, owner, LeaseStep::Acquire, nullptr);
    if (result.Accepted())
        TakeHold(binding.Verb, owner, source);
    return result;
}

void VerbDispatcher::TakeHold(VerbId lease, const LeaseOwner& owner, const VerbInvocationSource& source)
{
    HeldLease held{ .Lease = lease, .Owner = owner };
    if (const std::optional<std::size_t> target = Verbs.Get(lease)->HeldOn)
        (void)Scratch.TryGetEntity(*target, held.Target);
    if (source.RelayToPeers && Verbs.Get(lease)->Scope == AuthoredScope::Cosmetic)
        held.ToRelay = std::make_shared<const AuthoredArguments>(WithPlacedIdentities(SourceWorld, Scratch));
    Leases.Take(std::move(held));
}

VerbInvocationResult VerbDispatcher::UpdateLease(const CompiledVerbBinding& binding,
                                                 std::span<const AuthoredValue> inputs,
                                                 const LeaseOwner& owner,
                                                 const VerbInvocationSource& source)
{
    const VerbInvocationResult result = Dispatch(binding, inputs, source, owner, LeaseStep::Update, nullptr);
    if (result.Accepted())
        TakeHold(binding.Verb, owner, source);
    return result;
}

VerbAdmission VerbDispatcher::ReleaseLease(VerbId lease, const LeaseOwner& owner, const VerbInvocationSource& source)
{
    VerbInvocation invocation = Begin(lease, source);
    invocation.Owner = owner;
    invocation.Step = LeaseStep::Release;

    const VerbDefinition* definition = Verbs.IsLive(lease) ? Verbs.Get(lease) : nullptr;
    VerbAdmission status = VerbAdmission::Accepted;
    Implementation* entry = Find(lease);
    if (Dispatching)
        status = VerbAdmission::Reentrant;
    else if (definition == nullptr || entry == nullptr || entry->Revision != Verbs.Revision(lease))
        status = VerbAdmission::Unavailable;
    else if (definition->Kind != VerbKind::Lease)
        status = VerbAdmission::KindMismatch;
    else if (!owner.IsSet())
        status = VerbAdmission::InvalidArguments;
    else
        status = Call(*entry, invocation).Status;
    if (status != VerbAdmission::Reentrant)
        Leases.LetGo(lease, owner);

    RecordTrace(status == VerbAdmission::Accepted ? VerbTraceEvent::Released : VerbTraceEvent::Rejected, status,
                invocation);
    return status;
}

void VerbDispatcher::ReleaseNewestFirst(std::vector<HeldLease>& going, const VerbInvocationSource& source)
{
    std::ranges::sort(going, std::ranges::greater{}, &HeldLease::Order);
    for (const HeldLease& held : going)
        (void)ReleaseLease(held.Lease, held.Owner, source);
}

LeaseStanding VerbDispatcher::StandingOf(const World& world, VerbId lease, const LeaseOwner& owner)
{
    const VerbDefinition* definition = Verbs.IsLive(lease) ? Verbs.Get(lease) : nullptr;
    if (definition == nullptr || definition->Kind != VerbKind::Lease || !owner.IsSet())
        return LeaseStanding::Failed;
    if (!definition->Completes || Dispatching)
        return LeaseStanding::Held;
    Implementation* entry = Find(lease);
    if (entry == nullptr || entry->Revision != Verbs.Revision(lease))
        return LeaseStanding::Failed;
    if (IsHeld(lease, owner) && HasLostTarget(world, lease, owner))
        return LeaseStanding::Failed;
    VerbInvocation invocation;
    invocation.Verb = lease;
    invocation.Owner = owner;
    invocation.Step = LeaseStep::Probe;
    const VerbAnswer answer = Call(*entry, invocation);
    if (answer.Accepted())
        return LeaseStanding::Held;
    return answer.Detail == VerbAnswerOf(LeaseStanding::Completed).Detail ? LeaseStanding::Completed
                                                                          : LeaseStanding::Failed;
}

bool VerbDispatcher::HasLostTarget(const World& world, VerbId lease, const LeaseOwner& owner) const
{
    const HeldLease* held = Leases.Find(lease, owner);
    return held == nullptr || (held->Target.IsValid() && !world.IsAlive(held->Target));
}

void VerbDispatcher::ReleaseAbandoned(const World& world, std::uint64_t starting)
{
    const std::uint64_t ended = starting > 0 ? starting - 1 : 0;
    Abandoned.clear();
    Leases.CollectAbandoned(world, Abandoned);
    for (const HeldLease& held : Abandoned)
        (void)ReleaseLease(held.Lease, held.Owner, VerbInvocationSource{ .Producer = held.Owner.Entity, .Tick = ended });
}

bool VerbDispatcher::HoldsDeclaredSubtype(const DataFieldSchema& field, const AuthoredValue& input) const
{
    const DataFieldSchema& expected = UnwrapDataField(field);
    const AssetRef* reference = nullptr;
    if (expected.Kind != DataFieldKind::DataAssetRef || expected.Reference.DataSubtype.empty()
        || !input.TryGetDataAsset(reference))
        return true;
    const DataAssetHandle resident = DataAssets != nullptr ? DataAssets->Find(reference->Path) : DataAssetHandle{};
    return resident.IsValid() && DataAssets->GetSubtype(resident) == expected.Reference.DataSubtype;
}

VerbAnswer VerbDispatcher::ResolveArguments(const CompiledVerbBinding& binding, std::span<const AuthoredValue> inputs)
{
    if (inputs.size() != binding.Inputs.size())
        return VerbAdmission::InvalidArguments;

    Scratch.Resize(binding.Constants.Size());
    for (std::size_t slot = 0; slot < binding.Constants.Size(); ++slot)
    {
        const AuthoredValue& constant = binding.Constants.At(slot);
        PersistentEntityId identity;
        if (!constant.TryGetPersistentEntity(identity))
        {
            Scratch.Set(slot, constant);
            continue;
        }
        // Whichever entity carries the identity now. A target that is absent refuses this request and does not
        // wait for a later one.
        const EntityId entity = Entities != nullptr ? Entities->TryResolve(identity) : EntityId{};
        if (!entity.IsValid())
            return VerbArgumentAnswer(VerbAdmission::UnresolvedReference, slot);
        Scratch.Set(slot, AuthoredValue::Entity(entity));
    }

    for (std::size_t index = 0; index < binding.Inputs.size(); ++index)
        for (const VerbInputDestination& destination : binding.Inputs[index].Destinations)
        {
            if (!AuthoredValueSatisfiesField(inputs[index], destination.Expected)
                || !HoldsDeclaredSubtype(destination.Expected, inputs[index]))
                return VerbArgumentAnswer(VerbAdmission::InvalidArguments, destination.ArgumentSlot);
            Scratch.Set(destination.ArgumentSlot, inputs[index]);
        }
    return VerbAdmission::Accepted;
}

VerbInvocationResult VerbDispatcher::Dispatch(const CompiledVerbBinding& binding,
                                              std::span<const AuthoredValue> inputs,
                                              const VerbInvocationSource& source,
                                              const LeaseOwner& owner,
                                              LeaseStep step,
                                              AuthoredValue* result)
{
    VerbInvocation invocation = Begin(binding.Verb, source);
    invocation.Binding = binding.Key;
    invocation.Owner = owner;
    invocation.Step = step;
    if (result != nullptr)
        *result = AuthoredValue{};

    const auto reject = [&](VerbAnswer answer) {
        RecordTrace(VerbTraceEvent::Rejected, answer, invocation);
        return VerbInvocationResult{ .Status = answer.Status, .Id = InvocationId{}, .Detail = answer.Detail };
    };

    if (Dispatching)
        return reject(VerbAdmission::Reentrant);
    if (!Admitting)
        return reject(VerbAdmission::Unavailable);
    if (!binding.IsValid() || binding.Catalog != Verbs.Catalog())
        return reject(VerbAdmission::UnresolvedBinding);
    if (!Verbs.IsLive(binding.Verb) || Verbs.Revision(binding.Verb) != binding.Revision)
        return reject(VerbAdmission::StaleBinding);

    const VerbDefinition& definition = *Verbs.Get(binding.Verb);
    if (!StepFits(definition, step))
        return reject(VerbAdmission::KindMismatch);
    if (Holds(step) && !owner.IsSet())
        return reject(VerbAdmission::InvalidArguments);
    if (source.Scope == AuthoredScope::Cosmetic && definition.Scope != AuthoredScope::Cosmetic)
        return reject(VerbAdmission::ScopeMismatch);
    if (definition.Prediction == AuthoredPrediction::AuthorityOnly && SourceWorld != nullptr
        && !IsSimulationAuthority(*SourceWorld))
        return reject(VerbAdmission::NotAuthority);

    const bool relayed = IsRelayed(definition, source);
    Implementation* entry = Find(binding.Verb);
    // An implementation bound against an older contract is not offered a newer
    // binding: the catalog moved, the content recompiled, and the code that
    // reads the arguments has not said it did.
    const bool implemented = entry != nullptr && entry->Revision == binding.Revision;
    if (!implemented && !relayed)
        return reject(VerbAdmission::Unavailable);

    if (const VerbAnswer resolved = ResolveArguments(binding, inputs); !resolved.Accepted())
        return reject(resolved);
    GravityFrame shownWith;
    if (ShowsOnce(definition))
    {
        shownWith = GravityFrameShownWith(source);
        invocation.GravityFrame = &shownWith;
        if (relayed)
            CosmeticLog->Record(SourceWorld, binding.Verb, Scratch, source.Tick, shownWith);
    }

    invocation.Arguments = &Scratch;
    invocation.Result = definition.Result.has_value() ? result : nullptr;
    VerbAnswer answer = implemented ? Call(*entry, invocation) : VerbAnswer(VerbAdmission::Unavailable);
    // The other machines are told of it, so a host that cannot present it itself did not fail.
    if (relayed && answer.Status == VerbAdmission::Unavailable)
    {
        answer = VerbAdmission::Accepted;
        invocation.Result = nullptr;
    }

    if (!answer.Accepted())
    {
        if (invocation.Result != nullptr)
            *invocation.Result = AuthoredValue{};
        return reject(answer);
    }
    if (invocation.Result != nullptr)
        Deliver(definition, binding.Verb, *invocation.Result);

    RecordTrace(VerbTraceEvent::Admitted, answer, invocation);
    return VerbInvocationResult{ .Status = answer.Status, .Id = invocation.Id };
}
