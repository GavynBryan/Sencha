#pragma once

#include <ecs/EntityId.h>

class World;
struct FrameUpdateContext;

// The body this machine drives is the one whose LookOrientation takes this
// machine's look input. The engine says which entity that is
// (LocalControlSubjectOf); this moves the LocalLookControl tag to follow it.
// `tagged` is the body carrying the tag now, held across frames, so the move is
// an edge rather than a scan. Returns true when it moved. Look input pending
// while the tag was on no body waits in PendingLookInput for the next one.
bool FollowLocalLookControl(World& world, EntityId& tagged);

// Opt-in for a game whose players aim: registered alone, it is the only thing
// that adds or removes LocalLookControl. Runs after the pawn kit settles a
// body and before a camera looks through it.
struct LocalLookFollowSystem
{
    void FrameUpdate(FrameUpdateContext& ctx);

private:
    EntityId Tagged;
};
