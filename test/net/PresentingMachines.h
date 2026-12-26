#pragma once

#include "JoinedSessions.h"

#include <authored/CosmeticVerbLog.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <ecs/LeaseOwner.h>
#include <ecs/World.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetCosmeticVerb.h>
#include <world/GravityFrame.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Two machines that share a vocabulary of sounds, each with a world of its own.

inline DataFieldSchema Optional(DataFieldSchema inner)
{
    DataFieldSchema field = MakeDataField(DataFieldKind::Optional, inner.Key, inner.Key);
    field.Required = false;
    field.Children.push_back(std::move(inner));
    return field;
}

inline VerbDefinition Verb(std::string name, AuthoredScope scope, VerbKind kind = VerbKind::Instant)
{
    VerbDefinition verb;
    verb.Name = std::move(name);
    verb.Scope = scope;
    verb.Kind = kind;
    verb.Prediction = scope == AuthoredScope::Cosmetic ? AuthoredPrediction::Presentation
                                                       : AuthoredPrediction::AuthorityOnly;
    verb.Arguments.Children.push_back(MakeDataField(DataFieldKind::String, "sound", "Sound"));
    verb.Arguments.Children.push_back(Optional(MakeDataField(DataFieldKind::Entity, "target", "Target")));
    verb.Arguments.Children.back().Reference.OmitUnreplicated = true;
    return verb;
}

struct HeardSound
{
    std::string Sound;
    EntityId Target;
    std::optional<::GravityFrame> GravityFrame;
};

struct LoopedSound
{
    LeaseOwner Owner;
    HeardSound Is;
    std::uint64_t Tick = 0;
};

// One machine: its world, its vocabulary, and what it was asked to present.
struct Machine
{
    Machine()
    {
        WorldState.RegisterComponent<PersistentIdComponent>();
        WorldState.RegisterComponent<GravityFrame>();
        WorldState.RegisterComponent<Parent>();
        Index = &WorldState.AddResource<PersistentEntityIndex>();
        VerbRegistrationScope scope(Verbs, "test");
        (void)scope.Declare(Verb("test.sound", AuthoredScope::Cosmetic));
        VerbDefinition loop = Verb("test.loop", AuthoredScope::Cosmetic, VerbKind::Lease);
        loop.HeldOn = 1;
        (void)scope.Declare(std::move(loop));
        (void)scope.Declare(Verb("test.damage", AuthoredScope::Gameplay));
        // As camera.shake: with no target it is for every view.
        VerbDefinition viewOf = Verb("test.view_of", AuthoredScope::Cosmetic);
        viewOf.Arguments.Children[1].Reference.OmitUnreplicated = false;
        (void)scope.Declare(std::move(viewOf));
        EXPECT_TRUE(scope.Commit());
        Dispatcher.SetEntityIndex(Index);
        Dispatcher.SetWorld(&WorldState);
    }

    void Present()
    {
        for (const char* name : { "test.sound", "test.loop", "test.damage", "test.view_of" })
            Tokens.push_back(Dispatcher.Bind(Verbs.Find(name), *this));
    }

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        TimesAsked += invocation.Step != LeaseStep::Release ? 1 : 0;
        if (invocation.Step != LeaseStep::Release && Answers != VerbAdmission::Accepted)
            return Answers;
        if (invocation.Step != LeaseStep::None)
            std::erase_if(Looped, [&](const LoopedSound& looped) { return looped.Owner == invocation.Owner; });
        if (invocation.Step == LeaseStep::Release)
            return VerbAdmission::Accepted;
        std::string_view sound;
        HeardSound heard;
        (void)invocation.Arguments->TryGetString(0, sound);
        (void)invocation.Arguments->TryGetEntity(1, heard.Target);
        heard.Sound = sound;
        if (invocation.GravityFrame != nullptr)
            heard.GravityFrame = *invocation.GravityFrame;
        if (invocation.Step == LeaseStep::Acquire)
            Looped.push_back({ invocation.Owner, heard, invocation.Tick });
        else
            Heard.push_back(heard);
        return VerbAdmission::Accepted;
    }

    EntityId Placed(std::uint64_t id)
    {
        const EntityId entity = WorldState.CreateEntity();
        WorldState.AddComponent<PersistentIdComponent>(entity, { PersistentEntityId{ id } });
        return entity;
    }

    VerbInvocationResult Run(std::string sound, AuthoredValue target = {}, std::uint64_t tick = 1,
                             std::string_view verb = "test.sound", bool authorityAlone = true)
    {
        return RunAs({ .Tick = tick, .RelayToPeers = authorityAlone }, std::move(sound), std::move(target), verb);
    }

    VerbInvocationResult RunAs(const VerbInvocationSource& source, std::string sound, AuthoredValue target = {},
                               std::string_view verb = "test.sound")
    {
        return Dispatcher.Invoke(BindingOf(std::move(sound), std::move(target), verb), {}, source);
    }

    VerbInvocationResult Loop(std::string sound, const LeaseOwner& owner, AuthoredValue target = {},
                              bool authorityAlone = true)
    {
        return Dispatcher.AcquireLease(BindingOf(std::move(sound), std::move(target), "test.loop"), {}, owner,
                                       { .Tick = 1, .RelayToPeers = authorityAlone });
    }

    CompiledVerbBinding BindingOf(std::string sound, AuthoredValue target, std::string_view verb)
    {
        CompiledVerbBinding binding;
        binding.Catalog = Verbs.Catalog();
        binding.Verb = Verbs.Find(verb);
        binding.Revision = Verbs.Revision(binding.Verb);
        binding.Constants.Resize(2);
        binding.Constants.Set(0, AuthoredValue::String(std::move(sound)));
        binding.Constants.Set(1, std::move(target));
        return binding;
    }

    World WorldState;
    PersistentEntityIndex* Index = nullptr;
    VerbRegistry Verbs;
    VerbDispatcher Dispatcher{ Verbs };
    std::vector<VerbBindingToken> Tokens;
    // What it says to all it is asked to present.
    VerbAdmission Answers = VerbAdmission::Accepted;
    int TimesAsked = 0;
    std::vector<HeardSound> Heard;
    // Held now, in the order they were taken.
    std::vector<LoopedSound> Looped;
};

// A host and a client machine joined by real sessions.
struct JoinedMachines : JoinedSessions
{
    JoinedMachines()
    {
        Host.Present();
        Client.Present();
        Host.Dispatcher.SetCosmeticLog(&HostRelay.Log());
    }

    NetCosmeticRelay::PublishStats Publish(std::uint64_t tick)
    {
        return HostRelay.Publish(HostSession, Host.Verbs, HostNames, { tick, kTickSeconds });
    }

    void RunReceived(std::uint64_t appliedTick = 0)
    {
        for (const std::vector<std::byte>& payload : Received)
            EXPECT_TRUE(ClientRelay.Receive(payload, Client.Dispatcher, ClientNames, { appliedTick, kTickSeconds }));
        Received.clear();
    }

    Machine Host;
    Machine Client;
    NetCosmeticRelay HostRelay;
    NetCosmeticRelay ClientRelay;
    NetWireNames HostNames;
    NetWireNames ClientNames;
};
