#include <app/SessionParticipantProjection.h>

#include <ecs/World.h>
#include <input/InputActionSource.h>
#include <net/ClientPrediction.h>
#include <net/NetDrivenSubject.h>
#include <net/NetOwnership.h>
#include <net/NetParticipantIdentity.h>
#include <net/NetPeerInputSource.h>
#include <net/NetReplicationComponents.h>
#include <net/NetZoneStreaming.h>
#include <participant/LocalControl.h>
#include <participant/ParticipantControl.h>
#include <world/identity/PersistentIdMint.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <vector>

namespace
{
    std::uint32_t PeerOf(const World& world, EntityId participant)
    {
        const NetParticipantIdentity* identity =
            world.TryGet<NetParticipantIdentity>(participant);
        return identity == nullptr ? kNetAuthorityPeer : identity->Peer;
    }

    void SetIdentity(World& world, EntityId participant, std::uint32_t peer)
    {
        if (!world.IsRegistered<NetParticipantIdentity>())
            return;
        if (NetParticipantIdentity* identity =
                world.TryGet<NetParticipantIdentity>(participant))
        {
            identity->Peer = peer;
        }
        else
        {
            world.AddComponent<NetParticipantIdentity>(
                participant, NetParticipantIdentity{ .Peer = peer });
        }
    }

    void RemoveDrivenBy(World& world, EntityId subject, std::uint32_t peer)
    {
        if (!subject.IsValid() || !world.IsAlive(subject)
            || !world.IsRegistered<NetDrivenBy>())
        {
            return;
        }
        const NetDrivenBy* driven = world.TryGet<NetDrivenBy>(subject);
        if (driven != nullptr && driven->Peer == peer)
            world.RemoveComponent<NetDrivenBy>(subject);
    }

    ParticipantBodyChange DescribeExistingBody(
        const World& world, EntityId participant)
    {
        ParticipantBodyChange result;
        result.Participant = participant;
        const ParticipantControl* control =
            world.TryGet<ParticipantControl>(participant);
        if (control != nullptr && control->Body.IsValid()
            && world.IsAlive(control->Body))
        {
            result.Status = ParticipantBodyStatus::AlreadyAssigned;
            result.Body = control->Body;
        }
        else
        {
            result.Status = ParticipantBodyStatus::Unavailable;
        }
        return result;
    }
}

SessionParticipantAdmission SessionParticipantProjection::AdmitLocal(
    World& world, bool sessionActive)
{
    return Admit(world, PeerId{}, ParticipantPresence::Local,
                 kLocalInputActionSource, sessionActive);
}

SessionParticipantAdmission SessionParticipantProjection::AdmitSimulated(
    World& world, InputActionSourceId source, bool sessionActive)
{
    return Admit(world, PeerId{}, ParticipantPresence::Simulated, source,
                 sessionActive);
}

SessionParticipantAdmission SessionParticipantProjection::AdmitPeer(
    World& world, PeerId peer)
{
    if (!peer.IsValid() || !world.IsRegistered<ParticipantControl>())
        return {};

    if (const EntityId existing = NetParticipantForPeer(world, peer);
        existing.IsValid())
    {
        SessionParticipantAdmission result;
        result.Admission = ParticipantAdmission{
            .Status = ParticipantAdmissionStatus::Existing,
            .Participant = existing,
        };
        result.Body = DescribeExistingBody(world, existing);
        return result;
    }
    // A peer exists only inside a session, so its admission always stamps.
    return Admit(world, peer, ParticipantPresence::Simulated,
                 NetSourceForPeer(world, peer), true);
}

SessionParticipantAdmission SessionParticipantProjection::Admit(
    World& world, PeerId peer, ParticipantPresence presence,
    InputActionSourceId source, bool sessionActive)
{
    SessionParticipantAdmission result;
    result.Admission = Lifecycle.Admit(world, source, presence);
    const EntityId participant = result.Admission.Participant;
    if (!participant.IsValid())
        return result;

    if (sessionActive)
    {
        SetIdentity(world, participant,
                    peer.IsValid() ? peer.Value : kNetAuthorityPeer);
        MarkReplicated(world, participant);
    }

    // Re-admission is observation, not a lifecycle event. In particular it
    // neither recomposes game-owned state nor asks the game for a body again.
    // Respawn/content-ready callers use RequestBody explicitly.
    result.Body = result.Admission.Created()
        ? RequestBody(world, participant, sessionActive)
        : DescribeExistingBody(world, participant);
    return result;
}

ParticipantBodyChange SessionParticipantProjection::RequestBody(
    World& world, EntityId participant, bool sessionActive)
{
    const ParticipantBodyChange result = Lifecycle.RequestBody(world, participant);
    ProjectBody(world, result, sessionActive);
    return result;
}

ParticipantBodyChange SessionParticipantProjection::AssignBody(
    World& world, EntityId participant, EntityId body, bool sessionActive)
{
    const ParticipantBodyChange result =
        Lifecycle.AssignBody(world, participant, body);
    ProjectBody(world, result, sessionActive);
    return result;
}

void SessionParticipantProjection::ProjectBody(
    World& world, const ParticipantBodyChange& change, bool sessionActive)
{
    if (change.Status != ParticipantBodyStatus::Assigned)
        return;
    if (KeepsLevelState(world))
        (void)EnsurePersistentId(world, change.Body);

    const std::uint32_t peer = PeerOf(world, change.Participant);
    if (sessionActive)
        MarkReplicated(world, change.Body);
    if (peer != kNetAuthorityPeer)
        NetSetOwner(world, change.Body, PeerId{ peer });
    ProjectControl(world, change.Control, peer);
}

void SessionParticipantProjection::ProjectSessionStart(World& world)
{
    if (!world.IsRegistered<ParticipantControl>())
        return;

    std::vector<EntityId> participants;
    const World& reading = world;
    reading.ForEachComponent<ParticipantControl>(
        [&](EntityId participant, const ParticipantControl&) {
            participants.push_back(participant);
        });

    for (const EntityId participant : participants)
    {
        // Admitted before the session, so it is this machine's own: the
        // authority's. A peer's participant cannot predate the session it
        // arrived through.
        SetIdentity(world, participant, kNetAuthorityPeer);
        MarkReplicated(world, participant);
        const ParticipantBodyChange body = DescribeExistingBody(world, participant);
        if (body.Body.IsValid())
            MarkReplicated(world, body.Body);
    }
}

ParticipantControlChange SessionParticipantProjection::SetControlSubject(
    World& world, EntityId participant, EntityId subject)
{
    const std::uint32_t peer = PeerOf(world, participant);
    ParticipantControlChange change =
        Lifecycle.SetControlSubject(world, participant, subject);
    ProjectControl(world, change, peer);
    return change;
}

void SessionParticipantProjection::ProjectControl(
    World& world, const ParticipantControlChange& change, std::uint32_t peer)
{
    if (!change.Changed())
        return;

    RemoveDrivenBy(world, change.PreviousSubject, peer);

    if (change.DisplacedParticipant.IsValid())
    {
        const std::uint32_t displacedPeer =
            PeerOf(world, change.DisplacedParticipant);
        RemoveDrivenBy(world, change.CurrentSubject, displacedPeer);
    }

    if (peer == kNetAuthorityPeer || !change.CurrentSubject.IsValid()
        || !world.IsRegistered<NetDrivenBy>())
    {
        return;
    }

    if (NetDrivenBy* driven = world.TryGet<NetDrivenBy>(change.CurrentSubject))
        driven->Peer = peer;
    else
        world.AddComponent<NetDrivenBy>(change.CurrentSubject,
                                        NetDrivenBy{ .Peer = peer });
}

ParticipantBodyRelease SessionParticipantProjection::ReleaseBody(World& world, EntityId participant)
{
    const std::uint32_t peer = PeerOf(world, participant);
    ParticipantBodyRelease release = Lifecycle.ReleaseBody(world, participant);
    if (release.Released)
        RemoveDrivenBy(world, release.ReleasedSubject, peer);
    return release;
}

SessionParticipantRetirement SessionParticipantProjection::RetireParticipant(
    World& world, EntityId participant)
{
    if (PeerOf(world, participant) != kNetAuthorityPeer)
    {
        return SessionParticipantRetirement{
            .Status = SessionParticipantRetirementStatus::PeerBound,
            .Retirement = ParticipantRetirement{
                .Status = ParticipantRetirementStatus::NotFound,
                .Participant = participant,
                .ReleasedSubject = {},
                .Body = {},
                .BodyReaped = false,
            },
        };
    }

    const ParticipantControl* control =
        world.TryGet<ParticipantControl>(participant);
    const EntityId subject = control == nullptr
        ? EntityId{}
        : control->ControlSubject;
    ParticipantRetirement result = Lifecycle.Retire(world, participant);
    RemoveDrivenBy(world, subject, kNetAuthorityPeer);
    return SessionParticipantRetirement{
        .Status = result.Status == ParticipantRetirementStatus::Retired
            ? SessionParticipantRetirementStatus::Retired
            : SessionParticipantRetirementStatus::NotFound,
        .Retirement = result,
    };
}

SessionParticipantRetirement SessionParticipantProjection::RetirePeer(
    World& world, PeerId peer)
{
    if (!peer.IsValid())
        return {};

    const EntityId participant = NetParticipantForPeer(world, peer);
    const ParticipantControl* control =
        world.TryGet<ParticipantControl>(participant);
    const EntityId subject = control == nullptr
        ? EntityId{}
        : control->ControlSubject;

    ParticipantRetirement result = Lifecycle.Retire(world, participant);
    RemoveDrivenBy(world, subject, peer.Value);
    NetForgetOwnerPeer(world, peer);
    NetReleasePeerSource(world, peer);
    return SessionParticipantRetirement{
        .Status = result.Status == ParticipantRetirementStatus::Retired
            ? SessionParticipantRetirementStatus::Retired
            : SessionParticipantRetirementStatus::NotFound,
        .Retirement = result,
    };
}

void SessionParticipantProjection::ReconcileClientControl(
    World& world, PeerId self, ClientPrediction& prediction)
{
    if (self.IsValid())
        SetClientSubject(world, NetDrivenSubjectForPeer(world, self), prediction);
}

void SessionParticipantProjection::ReleaseClientControl(World& world, ClientPrediction& prediction)
{
    SetClientSubject(world, EntityId{}, prediction);
}

// A client has no participant whose binding would connect these.
void SessionParticipantProjection::SetClientSubject(World& world, EntityId subject, ClientPrediction& prediction)
{
    const LocalControlChange change = SetLocalControlSubject(world, subject);
    if (!change.Changed)
        return;
    ReleaseInputSource(world, change.Previous);
    if (change.Current.IsValid())
        AssignInputSource(world, change.Current, kLocalInputActionSource);
    prediction.SetPredicted(change.Current);
}

std::optional<FocusSourceId> FocusSourceFollowing(const World& world, EntityId entity)
{
    if (entity.IsValid() && LocalControlSubjectOf(world) == entity)
        return kPrimaryFocusSource;
    return PeerFocusSource(world, entity);
}

void FocusFollowedEntities(const World& world, std::vector<EntityId>& out)
{
    out.clear();
    const EntityId local = LocalControlSubjectOf(world);
    if (local.IsValid())
        out.push_back(local);
    if (!world.IsRegistered<NetOwner>())
        return;
    world.ForEachComponent<NetOwner>([&](EntityId entity, const NetOwner&) {
        if (entity != local && PeerFocusSource(world, entity).has_value())
            out.push_back(entity);
    });
}
