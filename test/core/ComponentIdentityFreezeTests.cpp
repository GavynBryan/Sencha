#include <core/serialization/FourCC.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/WorldComponentSchema.h>
#include <net/ReplicationLayout.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

// Frozen identity contract for the engine's component vocabulary.
//
// Each value here escapes the build: a ComponentTypeId names a component in
// cooked content and in the replication handshake, a JSON key names it in scene
// text, and a chunk id names it in binary scenes. Moving a schema between
// translation units must move none of them.
//
// The ids are written as literals on purpose. Recomputing one from the name it
// is checked against would agree with itself whatever the name became, which is
// exactly the drift this table exists to catch.
//
// Updating the table is a deliberate act: run core_tests with
// --gtest_also_run_disabled_tests and
// --gtest_filter=ComponentIdentityFreeze.DISABLED_PrintFrozenTable,
// then paste the output, having satisfied yourself that every moved value was
// meant to move. A component that disappears from the engine is removed here in
// the same commit that removes it.

namespace
{

struct FrozenComponent
{
    std::string_view Name;
    std::uint64_t    TypeId;
};

struct FrozenSerializer
{
    std::string_view JsonKey;
    std::uint64_t    TypeId;
    std::uint32_t    ChunkId;
    // How a cooked scene stores the component's fields. The cook makes scenes again when it moves.
    std::uint64_t    SchemaFingerprint;
};

// clang-format off
constexpr FrozenComponent kFrozenComponents[] = {
    { "Transform",                            0xC1FFF4F356DFB2FBull },
    { "sencha.world_transform",               0xADA13F3A30FD12F8ull },
    { "sencha.parent",                        0x7E1914B78AE2CEA5ull },
    { "sencha.world_transform_history",       0x1F8E43B74AB5D91Full },
    { "persistent_id",                        0xBB21CC0122FC1DD8ull },
    { "scene_instance",                       0x17084CA474E1957Full },
    { "sencha.relocation_serial",             0x66FC12F5AE8C21B4ull },
    { "sencha.gravity_frame",                 0x05A704BE9AC6CFC7ull },
    { "StaticMesh",                           0xC8A13ED72D0FBD7Eull },
    { "SkinnedMesh",                          0x1EE6CB7FBD7486D6ull },
    { "ZoneLightmap",                         0xC85ECD44D42C5D5Dull },
    { "IrradianceVolume",                     0xB477A83303BC3F19ull },
    { "ReflectionVolume",                     0x8E05C64F460E6116ull },
    { "PointLight",                           0x6A79ACB9CBC5CDDBull },
    { "SpotLight",                            0x553229AC9C575AC7ull },
    { "AudioSource",                          0x917CF03FFE5623A4ull },
    { "AudioCaption",                         0x4513D14CA77A1639ull },
    { "MusicSource",                          0x73BC10D4B3991E51ull },
    { "World Dock",                           0xBC443581184484CEull },
    { "World Link",                           0x9046133F6F99B85Dull },
    { "sencha.link_aperture",                 0x7DBAD880B2B0E0FAull },
    { "Dock Gate Binding",                    0x9D8D4FD13397EBFCull },
    { "sencha.crosses_zones",                 0x1AA60A2E97015933ull },
    { "sencha.zone_hunt",                     0xEA7CCC3654319E0Dull },
    { "sencha.navigation.link",               0xCCCBA53DADE6C9F3ull },
    { "sencha.navigation.link_state",         0xC634FEDD79698D79ull },
    { "sencha.navigation.agent",              0x775C60F13B8FA8C4ull },
    { "sencha.navigation.agent_request",      0x6F37578BCE0A31B6ull },
    { "sencha.navigation.agent_progress",     0x2A3EC3789676632Aull },
    { "sencha.navigation.geometry",           0xA464D6E2743D20F7ull },
    { "Camera",                               0x54D1B2A64667E32Eull },
    { "sencha.camera_exclusion",              0x89656FFE274865DDull },
    { "sencha.camera_subject",                0xDE0D3B8A97EE7B69ull },
    { "sencha.physics.collider",              0x4956A40D955D2368ull },
    { "sencha.physics.rigid_body",            0x9A16533E4A7370C4ull },
    { "sencha.physics.character_controller",  0x9F1D2CE24A903B74ull },
    { "sencha.physics.body_link",             0x8B840E7CC819CCC9ull },
    { "sencha.physics.mover_link",            0xAC0202E5DE0803D2ull },
    { "sencha.physics.mover_suspended",       0x826FBD205F0C3D27ull },
    { "sencha.physics.joint",                 0x996E6E8007672A78ull },
    { "sencha.physics.vehicle",               0xF6243C79E187B964ull },
    { "sencha.physics.vehicle_controls",      0xCECBD4C1E3457C7Bull },
    { "sencha.physics.vehicle_state",         0x72F72F12F4FB89B2ull },
    { "sencha.physics.vehicle_wheel_visual",  0x318F23F452E47C81ull },
    { "sencha.body_carry",                    0xBCB563517DCE41F5ull },
    { "sencha.seat",                          0xF66572FE246AE5E0ull },
    { "sencha.seat_occupancy",                0xBE3E0C469DE692EEull },
    { "sencha.limb_goals",                    0x981572A77FE3B102ull },
    { "sencha.posed_hit_body",                0x7F6F4B2019389F67ull },
    { "sencha.posed_limbs",                   0x712E6B3B192E512Eull },
    { "sencha.gameplay_tag_container",        0x8AD70174123D7D06ull },
    { "sencha.attribute_set",                 0xCBAB285D411E9BC8ull },
    { "sencha.ability_grants",                0xED200FDB07495669ull },
    { "sencha.active_abilities",              0x2429C868EFBEF956ull },
    { "sencha.actor_time",                    0x779CF32D6039B666ull },
    { "sencha.aim_origin",                    0x15FDEA7DFC8BE3DDull },
    { "sencha.active_effect",                 0xE29C7992C1DB0669ull },
    { "sencha.movement_intent",               0x0F43CD9973AE4EB3ull },
    { "sencha.jump_state",                    0x13238ECE2DCCCF73ull },
    { "sencha.kinematic_state",               0x912794F991AC3D64ull },
    { "sencha.support_state",                 0x99E14A8B98F4C26Eull },
    { "sencha.immersion",                     0x4994E4DE11A9E224ull },
    { "sencha.character_movement",            0xD1A31FA332384D88ull },
    { "sencha.character_crouch",              0xC52B9E165E5AB87Bull },
    { "sencha.movement_tuning_source",        0xF266148A7AF04584ull },
    { "sencha.resolved_movement_tuning",      0xD2DD0F275ACF40C1ull },
    { "sencha.locomotion_output",             0x7666C21F460A9000ull },
    { "sencha.motion_axis_override",          0x870F610964B49382ull },
    { "sencha.motion_impulse",                0xF5F90F367BD2C763ull },
    { "sencha.motion_request",                0xEEE111979D546B91ull },
    { "sencha.mode_transition_request",       0x182610060AE27BEAull },
    { "sencha.cling_session",                 0x78AA21E9EB51419Dull },
    { "sencha.fluid_solid",                   0x384872FD8F901103ull },
    { "sencha.fluid_solid_tile",              0x078B4CD44520C460ull },
    { "sencha.flight_session",                0xACD1FA3B9ACE52F8ull },
    { "sencha.look_orientation",              0x457DFC612E50E277ull },
    { "sencha.local_look_control",            0xE888F26C210DFF94ull },
    { "sencha.aim_facing",                    0xA70764228D1A908Dull },
    { "sencha.input_action_source_ref",       0x44FC82E3E41D495Cull },
    { "sencha.participant_control",           0x9450F63E453A5E6Cull },
    { "sencha.local_participant",             0x83A186C072919ED6ull },
    { "sencha.net_replicated",                0x3DB3201913065DD8ull },
    { "sencha.net_owner",                     0x036BDB97E879B99Cull },
    { "sencha.net_driven_by",                 0xFF4CAA5385294CD1ull },
    { "sencha.net_spawn_prefab",              0x83F9926C441E229Bull },
    { "sencha.net_participant_identity",      0xE57E247501B6AB85ull },
    { "SoundBlocker",                         0x477635D61118FCBEull },
    { "AcousticRoom",                         0xAD66A623E847B1B1ull },
    { "AcousticEdge",                         0x162138D610C1DABBull },
};

constexpr FrozenSerializer kFrozenSerializers[] = {
    { "AbilityGrants",       0xED200FDB07495669ull, MakeFourCC('A','B','G','R'), 0x2BD2B28870E6133Aull },
    { "AcousticEdge",        0x162138D610C1DABBull, MakeFourCC('A','C','E','D'), 0x6074171723AECDE3ull },
    { "AcousticRoom",        0xAD66A623E847B1B1ull, MakeFourCC('A','C','R','M'), 0xCFE9963A169AB4D4ull },
    { "AimOrigin",           0x15FDEA7DFC8BE3DDull, MakeFourCC('A','I','M','O'), 0x9EC0B639A8AFC9ACull },
    { "AimFacing",           0xA70764228D1A908Dull, MakeFourCC('A','I','M','F'), 0x141188942D7459D8ull },
    { "AppliedEffects",      0xE27A50938E1A35B3ull, MakeFourCC('A','E','F','X'), 0x129283A64B3BC0A4ull },
    { "Attributes",          0xCBAB285D411E9BC8ull, MakeFourCC('A','T','T','R'), 0x0DB13B4D4DCFF19Cull },
    { "AudioCaption",        0x4513D14CA77A1639ull, MakeFourCC('A','C','A','P'), 0x5263032F1B6EA0C4ull },
    { "AudioSource",         0x917CF03FFE5623A4ull, MakeFourCC('A','S','R','C'), 0xBC8B1B0FC5425787ull },
    { "MusicSource",         0x73BC10D4B3991E51ull, MakeFourCC('M','U','S','C'), 0x5B303B68AD71B34Bull },
    { "BodyCarry",           0xBCB563517DCE41F5ull, MakeFourCC('B','C','R','Y'), 0x6052802FC23031A0ull },
    { "Camera",              0x54D1B2A64667E32Eull, MakeFourCC('C','A','M','R'), 0x08956283BF854566ull },
    { "CharacterController", 0x9F1D2CE24A903B74ull, MakeFourCC('C','H','C','T'), 0x1C247604AEA528CFull },
    { "CharacterCrouch",     0xC52B9E165E5AB87Bull, MakeFourCC('C','C','R','H'), 0xA822FF25412D619Bull },
    { "CharacterMovement",   0xD1A31FA332384D88ull, MakeFourCC('C','H','M','V'), 0xB2A6DCD66CBC2053ull },
    { "CrossesZones",        0x1AA60A2E97015933ull, MakeFourCC('X','Z','O','N'), 0x5FF8014A732A4142ull },
    { "DecisionAgent",       0xCCDF07E040670BB4ull, MakeFourCC('D','C','A','G'), 0x343C2E608FCE2010ull },
    { "Dock Gate Binding",   0x9D8D4FD13397EBFCull, MakeFourCC('D','G','A','T'), 0xEC2836867FE6523Full },
    { "GameplayTags",        0x8AD70174123D7D06ull, MakeFourCC('G','T','A','G'), 0x8CAB70CB062B6AF0ull },
    { "GravityFrame",        0x05A704BE9AC6CFC7ull, MakeFourCC('G','R','V','F'), 0x23D5D49BC00D2CAEull },
    { "IrradianceVolume",    0xB477A83303BC3F19ull, MakeFourCC('I','R','V','L'), 0x6225092380EBD0DAull },
    { "ReflectionVolume",    0x8E05C64F460E6116ull, MakeFourCC('R','F','V','L'), 0x635550ABC699ABA3ull },
    { "KinematicState",      0x912794F991AC3D64ull, MakeFourCC('K','N','S','T'), 0xA1549DC738487EA1ull },
    { "LookOrientation",     0x457DFC612E50E277ull, MakeFourCC('L','O','O','K'), 0x42326AC66D25F127ull },
    { "MovementTuning",      0xF266148A7AF04584ull, MakeFourCC('M','T','U','N'), 0x0F4870543AA7BA87ull },
    { "Nav Agent",           0x775C60F13B8FA8C4ull, MakeFourCC('N','A','G','T'), 0xA6DB65FF49543B86ull },
    { "Nav Agent Request",   0x6F37578BCE0A31B6ull, MakeFourCC('N','A','G','R'), 0xBE257C2468E6865Aull },
    { "Nav Geometry",        0xA464D6E2743D20F7ull, MakeFourCC('N','V','G','M'), 0xC366CE5E8FFD3AEEull },
    { "Nav Link",            0xCCCBA53DADE6C9F3ull, MakeFourCC('N','L','N','K'), 0x7E17A84B5E194C97ull },
    { "Nav Link State",      0xC634FEDD79698D79ull, MakeFourCC('N','L','S','T'), 0xD038E7E00BFD14AEull },
    { "PhysicsJoint",        0x996E6E8007672A78ull, MakeFourCC('P','J','N','T'), 0xCC064287AFDC3C46ull },
    { "PointLight",          0x6A79ACB9CBC5CDDBull, MakeFourCC('P','L','G','T'), 0x3E845CABA115312Bull },
    { "Seat",                0xF66572FE246AE5E0ull, MakeFourCC('S','E','A','T'), 0x163FE761A552C7FBull },
    { "SeatOccupancy",       0xBE3E0C469DE692EEull, MakeFourCC('S','O','C','C'), 0x4AC7FE6EF1E8CEF7ull },
    { "SkinnedMesh",         0x1EE6CB7FBD7486D6ull, MakeFourCC('S','K','I','N'), 0x9F237F538CAB8860ull },
    { "SoundBlocker",        0x477635D61118FCBEull, MakeFourCC('S','B','L','K'), 0x10427324EFF1C088ull },
    { "SpotLight",           0x553229AC9C575AC7ull, MakeFourCC('S','P','O','T'), 0x481468E36895B04Eull },
    { "StaticMesh",          0xC8A13ED72D0FBD7Eull, MakeFourCC('M','E','S','H'), 0x736DAFE90534837Eull },
    { "TargetAim",           0x4028ACFFB7BEB6CEull, MakeFourCC('T','A','I','M'), 0x262B457A7F20EC0Bull },
    { "Transform",           0xC1FFF4F356DFB2FBull, MakeFourCC('X','F','R','M'), 0x85BD2E2A25C84BF3ull },
    { "Vehicle",             0xF6243C79E187B964ull, MakeFourCC('V','H','C','L'), 0x2F358003864E196Bull },
    { "VehicleControls",     0xCECBD4C1E3457C7Bull, MakeFourCC('V','C','T','L'), 0xA9C1371616B78853ull },
    { "VehicleState",        0x72F72F12F4FB89B2ull, MakeFourCC('V','S','T','A'), 0x1C41C21D1B202840ull },
    { "VehicleWheelVisual",  0x318F23F452E47C81ull, MakeFourCC('V','W','H','L'), 0x12C7EC934F47185Aull },
    { "World Dock",          0xBC443581184484CEull, MakeFourCC('W','D','C','K'), 0xF9881A248F4095E0ull },
    { "World Link",          0x9046133F6F99B85Dull, MakeFourCC('W','L','N','K'), 0x0A2818974F236429ull },
    { "LinkAperture",        0x7DBAD880B2B0E0FAull, MakeFourCC('L','A','P','T'), 0x0A32C314A9C6E490ull },
    { "ZoneHunt",            0xEA7CCC3654319E0Dull, MakeFourCC('Z','H','N','T'), 0xFF81E3693AADE278ull },
    { "ZoneLightmap",        0xC85ECD44D42C5D5Dull, MakeFourCC('Z','L','M','P'), 0x6ADA8F68311FF9A2ull },
    { "fluid_solid",         0x384872FD8F901103ull, MakeFourCC('F','S','L','D'), 0x711795716BE08A41ull },
    { "fluid_solid_tile",    0x078B4CD44520C460ull, MakeFourCC('F','S','T','L'), 0xA4CA1F9ED57C71C8ull },
    { "persistent_id",       0xBB21CC0122FC1DD8ull, MakeFourCC('P','S','I','D'), 0x90C7B65C7C437615ull },
    { "scene_instance",      0x17084CA474E1957Full, MakeFourCC('S','N','I','N'), 0x7CBC4D3D4F625039ull },
};
// clang-format on

// Components whose lifecycle hooks are load-bearing, and the fact that the
    // engine's own registration captures them.
    //
    // Whether a component has hooks is decided where it is registered, from the
    // ComponentTraits that registration can see. A registration site that cannot
    // see them registers the component with no hooks at all, and nothing says so:
    // the component still stores, still serializes, still replicates, and only the
    // behaviour the hooks carried goes missing -- an asset never retained, an index
    // never populated. That is what this table is for.
    constexpr std::string_view kComponentsWithLifecycleHooks[] = {
        "StaticMesh",
        "SkinnedMesh",
        "ZoneLightmap",
        "AudioSource",
        "AudioCaption",
        "MusicSource",
        "persistent_id",
        "scene_instance",
        "sencha.movement_tuning_source",
        "sencha.navigation.agent",
        "sencha.mesh_overrides",
        "sencha.attachment_set",
        "sencha.attachment",
        "sencha.physics.vehicle",
        "sencha.posed_hit_body",
    };

    // The wire contract: two builds refuse each other unless these agree. Moving
    // it is a deliberate act with a reason, never a side effect: the last move was
    // LimbGoals, what the limbs of a character look at and reach for.
    constexpr std::uint64_t kFrozenReplicationTableHash = 0xB9B809846189CD9DULL;

    struct EngineVocabulary
    {
        EngineVocabulary() : Registrar(&Schema, &Serializers, &Replication)
        {
            RegisterEngineComponents(Registrar);
            Schema.Seal();
        }

        WorldComponentSchema Schema;
        ComponentSerializerRegistry Serializers;
        ReplicationLayout Replication;
        ComponentRegistrar Registrar;
    };

std::string HexLiteral(std::uint64_t value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "0x%016llXull",
                  static_cast<unsigned long long>(value));
    return buffer;
}

std::string FourCcLiteral(std::uint32_t chunk)
{
    const auto glyph = [chunk](int shift) {
        return static_cast<char>((chunk >> shift) & 0xFFu);
    };
    // MakeFourCC packs the first character into the low byte.
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "MakeFourCC('%c','%c','%c','%c')",
                  glyph(0), glyph(8), glyph(16), glyph(24));
    return buffer;
}

} // namespace

// A frozen component must still be registered under the same name and id.
// Components absent from the table are tolerated so that adding one is not an
// unrelated test failure; a renamed, re-keyed, or removed component is not,
// because its frozen entry goes missing.
TEST(ComponentIdentityFreeze, EveryFrozenComponentKeepsItsIdentity)
{
    EngineVocabulary vocabulary;

    for (const FrozenComponent& frozen : kFrozenComponents)
    {
        const auto entries = vocabulary.Schema.Entries();
        const auto found = std::find_if(
            entries.begin(), entries.end(),
            [&](const WorldComponentSchema::Entry& entry) { return entry.Name == frozen.Name; });

        ASSERT_NE(found, entries.end())
            << "component vanished from the engine vocabulary: " << frozen.Name;
        EXPECT_EQ(found->Type.Value, frozen.TypeId)
            << "stable identity moved for " << frozen.Name
            << ": cooked content and replication peers name it by this value";
    }
}

// The persisted half of the same contract.
TEST(ComponentIdentityFreeze, EveryFrozenSerializerKeepsItsKeyAndChunk)
{
    EngineVocabulary vocabulary;

    for (const FrozenSerializer& frozen : kFrozenSerializers)
    {
        IComponentSerializer* serializer = vocabulary.Serializers.FindByJsonKey(frozen.JsonKey);

        ASSERT_NE(serializer, nullptr)
            << "no serializer answers to the scene key " << frozen.JsonKey
            << ": every scene already written names it";
        EXPECT_EQ(serializer->TypeId().Value, frozen.TypeId) << "for " << frozen.JsonKey;
        EXPECT_EQ(serializer->BinaryChunkId(), frozen.ChunkId)
            << "binary chunk id moved for " << frozen.JsonKey;
        EXPECT_EQ(ComponentSchemaFingerprint(*serializer), frozen.SchemaFingerprint)
            << "the cooked schema shape moved for " << frozen.JsonKey
            << ": every scene that holds this component will be cooked again";
    }
}

TEST(ComponentIdentityFreeze, ReplicationTableHashIsUnchanged)
{
    EngineVocabulary vocabulary;

    ASSERT_EQ(vocabulary.Replication.Error(), ReplicationLayoutError::None)
        << ReplicationLayoutErrorToString(vocabulary.Replication.Error()) << ": "
        << vocabulary.Replication.ErrorDetail();

    EXPECT_EQ(vocabulary.Replication.TableHash(), kFrozenReplicationTableHash)
        << "the replication handshake compares this value: a build whose hash "
           "moved refuses every peer that has not moved with it";
}

TEST(ComponentIdentityFreeze, LifecycleHooksSurviveRegistration)
{
    EngineVocabulary vocabulary;

    World world;
    vocabulary.Schema.Apply(world);

    for (const std::string_view name : kComponentsWithLifecycleHooks)
    {
        const auto entries = vocabulary.Schema.Entries();
        const auto found = std::find_if(
            entries.begin(), entries.end(),
            [&](const WorldComponentSchema::Entry& entry) { return entry.Name == name; });
        ASSERT_NE(found, entries.end()) << "component vanished: " << name;

        const ComponentMeta* meta = world.GetMeta(world.GetComponentIdByType(found->Type));
        ASSERT_NE(meta, nullptr) << name;
        EXPECT_TRUE(meta->OnAddHook != nullptr || meta->OnRemoveHook != nullptr)
            << name << " registered without its lifecycle hooks: whatever they "
                       "retained or indexed is now silently unowned";
    }
}

// Not a test. Prints the table above in source form; see the header comment.
TEST(ComponentIdentityFreeze, DISABLED_PrintFrozenTable)
{
    EngineVocabulary vocabulary;

    std::cout << "constexpr FrozenComponent kFrozenComponents[] = {\n";
    for (const WorldComponentSchema::Entry& entry : vocabulary.Schema.Entries())
    {
        std::cout << "    { \"" << entry.Name << "\", " << HexLiteral(entry.Type.Value) << " },\n";
    }
    std::cout << "};\n\nconstexpr FrozenSerializer kFrozenSerializers[] = {\n";

    std::vector<const IComponentSerializer*> serializers;
    for (const auto& entry : vocabulary.Serializers.Entries())
        serializers.push_back(entry.get());
    std::sort(serializers.begin(), serializers.end(),
              [](const IComponentSerializer* a, const IComponentSerializer* b) {
                  return a->JsonKey() < b->JsonKey();
              });

    for (const IComponentSerializer* serializer : serializers)
    {
        std::cout << "    { \"" << serializer->JsonKey() << "\", "
                  << HexLiteral(serializer->TypeId().Value) << ", "
                  << FourCcLiteral(serializer->BinaryChunkId()) << ", "
                  << HexLiteral(ComponentSchemaFingerprint(*serializer)) << " },\n";
    }
    std::cout << "};\n\nconstexpr std::uint64_t kFrozenReplicationTableHash = "
              << HexLiteral(vocabulary.Replication.TableHash()) << ";\n";
}
