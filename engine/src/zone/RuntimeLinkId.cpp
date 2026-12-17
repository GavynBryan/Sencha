#include <zone/RuntimeLinkId.h>

#include <world/identity/PersistentIdMint.h>

LinkId MintRuntimeLinkId(World& world)
{
    return LinkId{ MintRuntimePersistentId(world).Value };
}
