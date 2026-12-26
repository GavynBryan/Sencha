#pragma once

#include <authored/AuthoredBindingToken.h>
#include <authored/HeldLeases.h>
#include <authored/VerbBinding.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbRegistry.h>
#include <authored/VerbTrace.h>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

template<typename T>
concept IsVerbImplementation = requires(T& implementation, const VerbInvocation& invocation) {
    { implementation.Invoke(invocation) } -> std::convertible_to<VerbAnswer>;
};

class CosmeticVerbLog;
class DataAssetCache;
class Logger;
class PersistentEntityIndex;
class World;
class VerbDispatcher;
struct GravityFrame;

using VerbBindingToken = AuthoredBindingToken<VerbDispatcher, VerbId, VerbBindingGeneration>;

//=============================================================================
// VerbDispatcher
//
// The one entry point from an authored producer to a registered operation.
//
// It holds implementations, not behaviour: there is no switch here, no
// subsystem list, and nothing a new verb adds except a row. Adding the
// hundredth operation grows this table and the domain code behind it, and
// changes nothing in this file.
//
// One dispatcher is associated with one catalog, composed explicitly by the
// runtime host and handed to producers. It is not a World resource and is not
// discovered: a metadata World installs a registry and no dispatcher, which is
// what stops an editor acquiring the ability to quit the application because a
// module declared the name.
//
// Owner-thread only in v1. A worker publishes through the existing async drain
// and never reaches this.
//=============================================================================
class VerbDispatcher
{
public:
    explicit VerbDispatcher(const VerbRegistry& registry);
    ~VerbDispatcher();

    VerbDispatcher(const VerbDispatcher&) = delete;
    VerbDispatcher& operator=(const VerbDispatcher&) = delete;
    VerbDispatcher(VerbDispatcher&&) = delete;
    VerbDispatcher& operator=(VerbDispatcher&&) = delete;

    [[nodiscard]] const VerbRegistry& Registry() const { return Verbs; }

    // Puts one implementation behind one verb, against the verb's current
    // contract revision. An invalid or unknown verb, or a call made from inside
    // a dispatch, returns an invalid token and binds nothing. Binding over an
    // existing implementation replaces it and moves the generation, so the
    // previous owner's token can no longer remove it. A contract that changes
    // or is revived afterwards makes the implementation unavailable until its
    // owner binds it again: rebinding is the statement that it was updated.
    template<IsVerbImplementation T>
    [[nodiscard]] VerbBindingToken Bind(VerbId verb, T& implementation)
    {
        return BindErased(verb, &implementation, [](void* self, const VerbInvocation& invocation) {
            return VerbAnswer(static_cast<T*>(self)->Invoke(invocation));
        });
    }

    // Binds a free adapter, so one object can serve several verbs.
    template<auto Invoke, typename T>
        requires std::is_invocable_r_v<VerbAnswer, decltype(Invoke), T&, const VerbInvocation&>
    [[nodiscard]] VerbBindingToken Bind(VerbId verb, T& target)
    {
        return BindErased(verb, &target, [](void* self, const VerbInvocation& invocation) {
            return VerbAnswer(Invoke(*static_cast<T*>(self), invocation));
        });
    }

    [[nodiscard]] bool HasImplementation(VerbId verb) const;

    // Offers one request to the operation behind a compiled binding.
    //
    // `inputs` are the producer's values, in the order the binding declared its
    // input slots. The constants are already in place; this fills the dynamic
    // slots, checks them against what the binding recorded, and calls.
    // `result` receives a declared result an accepted call answered, and is otherwise left absent.
    [[nodiscard]] VerbInvocationResult Invoke(const CompiledVerbBinding& binding,
                                              std::span<const AuthoredValue> inputs,
                                              const VerbInvocationSource& source = {},
                                              AuthoredValue* result = nullptr);

    // Invoke's counterpart for a lease: the same checks, with `owner` recorded as
    // the holder that ReleaseLease later names.
    [[nodiscard]] VerbInvocationResult AcquireLease(const CompiledVerbBinding& binding,
                                                    std::span<const AuthoredValue> inputs,
                                                    const LeaseOwner& owner,
                                                    const VerbInvocationSource& source = {});

    // New arguments for what `owner` holds through the lease behind `binding`, with
    // AcquireLease's checks. KindMismatch for a lease that does not Update.
    [[nodiscard]] VerbInvocationResult UpdateLease(const CompiledVerbBinding& binding,
                                                   std::span<const AuthoredValue> inputs,
                                                   const LeaseOwner& owner,
                                                   const VerbInvocationSource& source = {});

    // Ends whatever `owner` holds through `lease`. Unavailable once the lease has no
    // implementation: an unbound provider holds nothing.
    VerbAdmission ReleaseLease(VerbId lease, const LeaseOwner& owner, const VerbInvocationSource& source = {});

    // What a holder holds under its keys, by key. Valid until a lease is taken or let go.
    [[nodiscard]] std::span<const HeldLease> LeasesUnder(const LeaseKeys& keys) const { return Leases.Under(keys); }
    // Lets go of each of them that `which` picks, newest first, so a hold taken on top of
    // another goes before it.
    template<std::predicate<const HeldLease&> Which>
    void ReleaseLeases(const LeaseKeys& keys, const VerbInvocationSource& source, Which&& which)
    {
        std::vector<HeldLease> going = std::exchange(LettingGo, {});
        going.clear();
        std::ranges::copy_if(LeasesUnder(keys), std::back_inserter(going), which);
        ReleaseNewestFirst(going, source);
        LettingGo = std::move(going);
    }
    void ReleaseLeases(const LeaseKeys& keys, const VerbInvocationSource& source)
    {
        ReleaseLeases(keys, source, [](const HeldLease&) { return true; });
    }

    // How what `owner` holds through `lease` stands: Held, for a lease that never
    // completes; Failed, once what it is held on has ended; otherwise as its
    // provider answers. Mints and traces nothing.
    [[nodiscard]] LeaseStanding StandingOf(const World& world, VerbId lease, const LeaseOwner& owner);

    [[nodiscard]] bool IsHeld(VerbId lease, const LeaseOwner& owner) const { return Leases.Find(lease, owner) != nullptr; }
    // Whether `owner` holds nothing through `lease` any more, or holds it on an entity that has ended.
    [[nodiscard]] bool HasLostTarget(const World& world, VerbId lease, const LeaseOwner& owner) const;
    // Every lease held, by holder. Valid until one is taken or let go.
    [[nodiscard]] std::span<const HeldLease> HeldNow() const { return Leases.All(); }

    // Called as `starting` starts: releases, as of the tick before, every lease whose
    // owner's entity has ended. Providers rely on it: none looks for holders that have gone.
    void ReleaseAbandoned(const World& world, std::uint64_t starting);
    [[nodiscard]] std::size_t LeasesHeld() const { return Leases.Count(); }

    // Where an entity constant resolves at each invocation. Borrowed and
    // outlived by its owner; null means a binding naming an entity is refused
    // with UnresolvedReference, never dispatched with an invalid handle.
    void SetEntityIndex(const PersistentEntityIndex* entities) { Entities = entities; }

    // The World whose SimulationAuthority admits an AuthorityOnly verb, and in which a producer's gravity is read. With
    // none every such verb is admitted, and what a producer shows falls the default way.
    void SetWorld(const World* world) { SourceWorld = world; }

    // Where a dynamic data-asset reference's subtype is read, for an input
    // whose field constrains one. Borrowed and outlived by its owner. Null
    // means such an input is refused as InvalidArguments rather than accepted
    // unchecked: the schema promised a subtype, and nothing here can keep it.
    void SetDataAssets(const DataAssetCache* dataAssets) { DataAssets = dataAssets; }
    // What data-asset arguments are checked against, for a provider that reads them.
    [[nodiscard]] const DataAssetCache* GetDataAssets() const { return DataAssets; }

    // Stops admitting anything. The first half of shutdown: producers are
    // refused before implementations are removed, so nothing is accepted by an
    // operation that is about to go.
    void CloseAdmission() { Admitting = false; }
    [[nodiscard]] bool IsAdmitting() const { return Admitting; }

    // Borrowed, and outlived by the ring's owner. Null disables tracing without
    // disabling identity: an invocation still gets its id and still carries its
    // parent.
    void SetTrace(VerbTraceRing* trace) { Trace_ = trace; }
    [[nodiscard]] VerbTraceRing* Trace() const { return Trace_; }

    // Where an instant cosmetic verb whose source says RelayToPeers is logged for the other machines. Borrowed;
    // null wherever no other machine listens. With one, such a verb or lease is accepted though this machine
    // cannot present it.
    void SetCosmeticLog(CosmeticVerbLog* log) { CosmeticLog = log; }

    // Where a provider's defects are reported, once per verb. Borrowed; null reports nothing.
    void SetLog(const Logger* log) { Log = log; }

    // Whether a call is in progress. Registration, unbinding, and destroying an
    // implementation are all forbidden while it is.
    [[nodiscard]] bool IsDispatching() const { return Dispatching; }

private:
    friend VerbBindingToken;

    using InvokeFn = VerbAnswer (*)(void*, const VerbInvocation&);

    struct Implementation
    {
        void* Target = nullptr;
        InvokeFn Invoke = nullptr;
        VerbBindingGeneration Generation;
        // The contract this implementation was written against. A binding
        // compiled against a newer one is not offered to it: the argument
        // layout it would read is not the layout it was handed.
        VerbContractRevision Revision;
    };

    [[nodiscard]] VerbInvocationResult Dispatch(const CompiledVerbBinding& binding,
                                                std::span<const AuthoredValue> inputs,
                                                const VerbInvocationSource& source,
                                                const LeaseOwner& owner,
                                                LeaseStep step,
                                                AuthoredValue* result);
    // Fills Scratch from the binding's constants and the producer's inputs. Accepted when every
    // argument is resolved and of its declared kind.
    [[nodiscard]] VerbAnswer ResolveArguments(const CompiledVerbBinding& binding, std::span<const AuthoredValue> inputs);
    [[nodiscard]] bool HoldsDeclaredSubtype(const DataFieldSchema& expected, const AuthoredValue& input) const;
    // Records the hold `owner` has of `lease`, on the target the arguments just resolved name, and with
    // them to relay when `source` relays a cosmetic one.
    void TakeHold(VerbId lease, const LeaseOwner& owner, const VerbInvocationSource& source);
    void ReleaseNewestFirst(std::vector<HeldLease>& going, const VerbInvocationSource& source);
    VerbAnswer Call(Implementation& entry, const VerbInvocation& invocation);
    void Deliver(const VerbDefinition& definition, VerbId verb, AuthoredValue& result);
    [[nodiscard]] VerbInvocation Begin(VerbId verb, const VerbInvocationSource& source);
    [[nodiscard]] bool IsRelayed(const VerbDefinition& definition, const VerbInvocationSource& source) const;
    // The one answer to which way what an instant cosmetic verb shows falls, on this machine and on those it is relayed to.
    [[nodiscard]] GravityFrame GravityFrameShownWith(const VerbInvocationSource& source) const;

    [[nodiscard]] VerbBindingToken BindErased(VerbId verb, void* target, InvokeFn invoke);
    void Release(VerbId verb, VerbBindingGeneration generation);

    [[nodiscard]] Implementation* Find(VerbId verb);
    [[nodiscard]] const Implementation* Find(VerbId verb) const;

    void RecordTrace(VerbTraceEvent event,
                     VerbAnswer answer,
                     const VerbInvocation& invocation);

    const VerbRegistry& Verbs;
    std::shared_ptr<VerbBindingToken::Link> Link;

    // Indexed by the verb's dense slot, grown as verbs acquire implementations.
    // A registry id is dense and one-based by contract, so this needs no map.
    std::vector<Implementation> Implementations;

    HeldLeases Leases;
    std::vector<HeldLease> Abandoned;
    std::vector<HeldLease> LettingGo;

    // Reused across calls so a warmed no-argument invocation allocates nothing.
    AuthoredArguments Scratch;

    VerbTraceRing* Trace_ = nullptr;
    CosmeticVerbLog* CosmeticLog = nullptr;
    const Logger* Log = nullptr;
    // Indexed like Implementations: whether a verb's defective result was reported.
    std::vector<bool> ResultDefectReported;
    const PersistentEntityIndex* Entities = nullptr;
    const World* SourceWorld = nullptr;
    const DataAssetCache* DataAssets = nullptr;
    std::uint64_t NextInvocation = 0;
    std::uint32_t NextGeneration = 0;
    bool Admitting = true;
    bool Dispatching = false;
};
