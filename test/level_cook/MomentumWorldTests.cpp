// The momentum world (templates/fps/assets/momentum.sworld) as authored.

#include "AuthoredLinkWorld.h"

#include <gtest/gtest.h>

using namespace AuthoredLinkWorldTest;

TEST(MomentumWorld, ItsLinksValidate)
{
    const AuthoredLinkWorld world("momentum");
    ASSERT_EQ(world.Links.size(), 5u);
    ASSERT_EQ(world.Apertures.size(), 10u);
    world.ExpectLinksValidate();
}
