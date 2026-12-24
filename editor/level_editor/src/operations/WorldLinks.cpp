#include "WorldLinks.h"

#include "DiagnosticRecords.h"
#include "EntityRecords.h"
#include "LevelJson.h"
#include "LevelTarget.h"
#include "WorldZones.h"
#include "authoring/RuntimeFieldText.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"

#include <core/metadata/DataSchemaFields.h>
#include <core/metadata/RuntimeSchema.h>
#include <zone/WorldConnectionComponents.h>

#include <cassert>
#include <optional>
#include <string>
#include <vector>

namespace
{
    std::uint32_t DirectionsNamed(std::string_view name)
    {
        return name == "a_to_b" ? DockDirectionAToB : name == "b_to_a" ? DockDirectionBToA : DockDirectionBoth;
    }

    JsonValue EndJson(WorldDocument& world, ZoneId zone, PersistentEntityId aperture)
    {
        const LinkEnd end = FindLinkEnd(world, zone, aperture);
        return end.Loaded() ? EntityNameJson(*end.Document, end.Entity) : JsonValue{};
    }

    std::optional<Vec3d> TopHintOf(const JsonValue& arguments, std::string_view key)
    {
        const JsonValue* hint = arguments.Find(key);
        return hint != nullptr ? AxisDirection(hint->AsString()) : std::nullopt;
    }

    void AddIgnoredTopHint(std::vector<ContentRiskRecord>& problems, LinkId link, std::string_view parameter,
                           const LinkFace& face, const std::optional<Vec3d>& hint)
    {
        if (!hint || TopFollowsHint(face, *hint))
            return;
        problems.push_back({ .Severity = ContentRiskSeverity::Warning,
                             .Kind = ContentRiskSourceKind::Link,
                             .SourceId = link.Value,
                             .RuleId = "link.top_hint_ignored",
                             .Message = std::string(parameter)
                                      + " was ignored: only a floor or ceiling takes it, and not along its normal" });
    }

    DataFieldSchema GravityParameter()
    {
        const RuntimeField& field = WorldLinkField("gravity");
        return DataField::Enum("gravity", {}, std::string(field.Tooltip), RuntimeFieldChoices(field), false);
    }

    WorldLink SettingsIn(const JsonValue& arguments)
    {
        WorldLink settings;
        if (const JsonValue* directions = arguments.Find("directions"); directions != nullptr)
            settings.Directions = DirectionsNamed(directions->AsString());
        if (const JsonValue* rise = arguments.Find("minimum_exit_rise"); rise != nullptr)
            settings.MinimumExitRise = static_cast<float>(rise->AsNumber());
        if (const JsonValue* gravity = arguments.Find("gravity"); gravity != nullptr)
        {
            [[maybe_unused]] const bool isGravity =
                ParseRuntimeField(WorldLinkField("gravity"), gravity->AsString(), &settings);
            assert(isGravity && "the parameter's schema refuses any other name");
        }
        return settings;
    }

    EditorOperationEntry PlaceLink(LevelTarget& level)
    {
        EditorOperationEntry entry;
        entry.Definition.Name = "link.place_at";
        entry.Definition.Kind = EditorOperationKind::Mutation;
        entry.Definition.Category = "World";
        entry.Definition.Description =
            "Links two brush faces, at any angle, as one undoable step: what goes in at the front of one opening "
            "comes out at the front of the other. An opening lies on each face, as wide and tall as the smaller of "
            "the two. On a wall or slope it stands on the middle of the face's bottom edge. A floor or ceiling has "
            "no bottom, so there it lies in the middle, its top along the edge nearest up_a or up_b. An opening "
            "looks into the air its face borders: from a solid brush's face the side the face is seen from (a "
            "room's wall from inside it), from a volume's or cutter's the inside. The brushes may be in one zone "
            "or two, both open. In a world, focus the world scene first (world.focus target=world); a level "
            "without a world holds the link itself. The link writes up to three documents, so no draft can hold it.";
        const auto optionalAxisDirection = [](std::string key, std::string summary) {
            DataFieldSchema field = AxisDirectionField(std::move(key), std::move(summary));
            field.Required = false;
            return field;
        };
        entry.Definition.Parameters = DataField::Record({}, {}, {}, {
            DataField::Field("brush_a", DataFieldKind::String, {}, "a brush's id or '@<name>', in any open zone"),
            AxisDirectionField("face_a", "the face of brush_a looking this way"),
            optionalAxisDirection("up_a", "where the top of the opening points on a floor or ceiling, snapped to the "
                                          "nearest edge of the face; the longest edge when absent. On any other face, "
                                          "or straight through the floor or ceiling, it is ignored and problems "
                                          "says so"),
            DataField::Field("brush_b", DataFieldKind::String, {}, "the other brush, likewise"),
            AxisDirectionField("face_b", "the face of brush_b looking this way"),
            optionalAxisDirection("up_b", "likewise for face_b"),
            DataField::Enum("directions", {}, "which way a traveller may pass; both when absent",
                            { { "both", "Both", {} }, { "a_to_b", "A to B", {} }, { "b_to_a", "B to A", {} } },
                            false),
            DataField::OptionalNumber("minimum_exit_rise", {}, std::string(WorldLinkField("minimum_exit_rise").Tooltip),
                                      WorldLink{}.MinimumExitRise, 0.0),
            GravityParameter(),
        });
        entry.Definition.Result = MutationResultSchema({
            EntityNameSchema("link", "the link, in the world scene or the level"),
            EntityNameSchema("aperture_a", "the aperture on face_a"),
            EntityNameSchema("aperture_b", "the aperture on face_b"),
            ContentRiskRecordsSchema("problems"),
        });
        entry.Execute = [&level](const JsonValue& arguments) {
            WorldDocument& world = level.LevelWorld();
            if (&level.FocusLevel() != &world.LinkHostDocument())
                return EditorOperationOutcome::Refused("link.needs_world_scene",
                                                       "links live in the world scene; world.focus target=world first");
            EditorOperationOutcome refusal;
            const std::optional<Vec3d> topA = TopHintOf(arguments, "up_a");
            const std::optional<Vec3d> topB = TopHintOf(arguments, "up_b");
            const std::optional<ZoneFace> a = FaceInOpenZones(world, arguments.Find("brush_a")->AsString(),
                                                              arguments.Find("face_a")->AsString(), topA, refusal);
            if (!a)
                return refusal;
            const std::optional<ZoneFace> b = FaceInOpenZones(world, arguments.Find("brush_b")->AsString(),
                                                              arguments.Find("face_b")->AsString(), topB, refusal);
            if (!b)
                return refusal;
            if (a->Document == b->Document && a->Entity == b->Entity && a->Face == b->Face)
                return EditorOperationOutcome::Refused("link.same_face", "a link joins two different faces");

            const WorldLink settings = SettingsIn(arguments);
            PersistentEntityId link, apertureA, apertureB;
            EditorDocument& host = world.LinkHostDocument();
            EditorOperationOutcome outcome = level.RunAcrossDocuments([&] {
                PlacedLink placed = MakeLinkBetweenFaces(world, { a->Zone, a->Shape }, { b->Zone, b->Shape }, settings,
                                                         nullptr);
                link = placed.Link;
                apertureA = placed.ApertureA;
                apertureB = placed.ApertureB;
                return LevelTarget::CrossDocumentEdit{ std::move(placed.Command),
                                                       { { &host, link }, { a->Document, apertureA },
                                                         { b->Document, apertureB } } };
            });
            if (outcome.Status != EditorOperationStatus::Ok)
                return outcome;

            const EntityId made = host.GetScene().EntityWithPersistentId(link);
            std::vector<ContentRiskRecord> problems;
            if (const WorldLink* value = host.GetRegistry().Components.TryGet<WorldLink>(made))
            {
                for (const ContentRiskRecord& record : world.ValidationRecords())
                    if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == value->Id.Value)
                        problems.push_back(record);
                AddIgnoredTopHint(problems, value->Id, "up_a", a->Shape, topA);
                AddIgnoredTopHint(problems, value->Id, "up_b", b->Shape, topB);
            }
            JsonValue::Object& answer = outcome.Data.AsObject();
            answer.emplace_back("link", EntityNameJson(host, made));
            answer.emplace_back("aperture_a", EndJson(world, a->Zone, apertureA));
            answer.emplace_back("aperture_b", EndJson(world, b->Zone, apertureB));
            answer.emplace_back("problems", ContentRiskRecordsJson(problems));
            return outcome;
        };
        return entry;
    }
}

std::vector<EditorOperationEntry> WorldLinkOperations(LevelTarget& level)
{
    std::vector<EditorOperationEntry> entries;
    entries.push_back(PlaceLink(level));
    return entries;
}
