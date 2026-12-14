#include <gtest/gtest.h>

#include <core/console/ConsoleRegistry.h>
#include <ecs/World.h>
#include <render/post/CrtEffect.h>
#include <render/post/CrtEffectCVars.h>
#include <render/post/EnginePostEffects.h>
#include <render/post/PostEffectContributions.h>

#include <string>

namespace
{
    struct Fixture
    {
        Fixture()
        {
            RegisterEnginePostEffects(Effects);
            RegisterCrtEffectCVars(Console, Entities, Effects);
        }

        void Set(std::string_view cvar, std::string_view value)
        {
            EXPECT_TRUE(Console.SetCVarFromString(cvar, value, ConsoleValueSource{ "test" },
                                                  ConsolePhase::GameplayStarted).Succeeded()) << cvar;
        }

        [[nodiscard]] PostEffectFrame Frame() const
        {
            PostEffectFrame frame;
            ExtractPostEffects(Entities, Camera, Effects, 0.0f, frame);
            return frame;
        }

        ConsoleRegistry Console;
        World Entities;
        EntityId Camera = Entities.CreateEntity();
        PostEffectCatalog Effects;
    };
}

TEST(CrtEffectCVars, TheEffectIsOffUntilEnabledAndHeldAtTheIntensity)
{
    Fixture f;
    EXPECT_TRUE(f.Frame().Entries.empty());

    f.Set("render.crt.intensity", "0.5");
    EXPECT_TRUE(f.Frame().Entries.empty()) << "the intensity alone does not turn it on";

    f.Set("render.crt.enabled", "on");
    const PostEffectFrame on = f.Frame();
    ASSERT_EQ(on.Entries.size(), 1u);
    EXPECT_EQ(on.Entries[0].Effect, f.Effects.Find(kCrtEffectName));
    EXPECT_EQ(on.Entries[0].Domain, PostEffectDomain::Screen);
    EXPECT_FLOAT_EQ(on.Entries[0].Weight, 0.5f);
    EXPECT_EQ(on.Entries[0].Params, CrtEffectParams{}.ToParams());

    f.Set("render.crt.enabled", "off");
    EXPECT_TRUE(f.Frame().Entries.empty());

    f.Set("render.crt.enabled", "on");
    f.Set("render.crt.intensity", "0");
    EXPECT_TRUE(f.Frame().Entries.empty()) << "zero intensity lets go of the effect";
}

TEST(CrtEffectCVars, ALookTunableReachesTheHeldEffect)
{
    Fixture f;
    f.Set("render.crt.enabled", "on");
    f.Set("render.crt.source_lines", "320");
    f.Set("render.crt.lines", "320");

    CrtEffectParams expected;
    expected.SourceLines = 320.0f;
    expected.LineCount = 320.0f;
    const PostEffectFrame frame = f.Frame();
    ASSERT_EQ(frame.Entries.size(), 1u);
    EXPECT_EQ(frame.Entries[0].Params, expected.ToParams());

    EXPECT_FALSE(f.Console.SetCVarFromString("render.crt.mask_pitch", "1", ConsoleValueSource{ "test" },
                                             ConsolePhase::GameplayStarted).Succeeded())
        << "mask pitch is at least 2 pixels";
}

TEST(CrtEffectCVars, AChoiceSavedBeforeRegistrationAppliesWhenItHappens)
{
    ConsoleRegistry console;
    console.QueuePendingAssignment("render.crt.enabled", "on", ConsoleValueSource{ "settings" });
    console.QueuePendingAssignment("render.crt.intensity", "0.3", ConsoleValueSource{ "settings" });
    World world;
    const EntityId camera = world.CreateEntity();
    PostEffectCatalog effects;
    RegisterEnginePostEffects(effects);
    RegisterCrtEffectCVars(console, world, effects);

    PostEffectFrame frame;
    ExtractPostEffects(world, camera, effects, 0.0f, frame);
    ASSERT_EQ(frame.Entries.size(), 1u);
    EXPECT_FLOAT_EQ(frame.Entries[0].Weight, 0.3f);
}

TEST(CrtEffectCVars, ACatalogWithoutTheEffectRegistersNoSettings)
{
    ConsoleRegistry console;
    World world;
    PostEffectCatalog none;
    RegisterCrtEffectCVars(console, world, none);
    EXPECT_EQ(console.FindCVar("render.crt.enabled"), nullptr);
}
