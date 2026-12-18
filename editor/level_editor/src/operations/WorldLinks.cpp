#include "WorldLinks.h"

#include "DiagnosticRecords.h"
#include "EntityRecords.h"
#include "LevelJson.h"
#include "LevelTarget.h"
#include "WorldZones.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"

#include <core/metadata/DataSchemaFields.h>
#include <zone/WorldConnectionComponents.h>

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

    EditorOperationEntry PlaceLink(LevelTarget& level)
    {
        EditorOperationEntry entry;
        entry.Definition.Name = "link.place_at";
        entry.Definition.Kind = EditorOperationKind::Mutation;
        entry.Definition.Category = "World";
        entry.Definition.Description =
            "Joins two brush faces at any angle with a world link, as one undoable step: an aperture lies on each, "
            "as wide and tall as the smaller face, its bottom edge on the middle of the face's, or in the middle "
            "of a level face, which has no bottom. Its front looks "
            "into the air the face borders: the side a solid brush's face is seen from (a room's wall from "
            "inside it), or the inside of a volume or cutter. What goes in at the front of one comes out at the "
            "front of the other. The brushes may be in one zone or two, both "
            "open. In a world the world scene must be focused (world.focus target=world); a level without a world "
            "holds the link itself. The link writes up to three documents, so no draft can hold it.";
        const auto levelFaceTop = [](std::string key, std::string summary) {
            DataFieldSchema field = AxisDirectionField(std::move(key), std::move(summary));
            field.Required = false;
            return field;
        };
        entry.Definition.Parameters = DataField::Record({}, {}, {}, {
            DataField::Field("brush_a", DataFieldKind::String, {}, "a brush's id or '@<name>', in any open zone"),
            AxisDirectionField("face_a", "the face of brush_a looking this way"),
            levelFaceTop("up_a", "where the top of the opening points on a floor or ceiling, read on a level face only; "
                                 "along its longest edge when absent"),
            DataField::Field("brush_b", DataFieldKind::String, {}, "the other brush, likewise"),
            AxisDirectionField("face_b", "the face of brush_b looking this way"),
            levelFaceTop("up_b", "likewise for face_b"),
            DataField::Enum("directions", {}, "which way a traveller may pass; both when absent",
                            { { "both", "Both", {} }, { "a_to_b", "A to B", {} }, { "b_to_a", "B to A", {} } },
                            false),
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
            const auto faceAt = [&](std::string_view brush, std::string_view facing, std::string_view top) {
                const JsonValue* levelTop = arguments.Find(top);
                return FaceInOpenZones(world, arguments.Find(brush)->AsString(), arguments.Find(facing)->AsString(),
                                       levelTop != nullptr ? AxisDirection(levelTop->AsString()) : std::nullopt,
                                       refusal);
            };
            const std::optional<ZoneFace> a = faceAt("brush_a", "face_a", "up_a");
            if (!a)
                return refusal;
            const std::optional<ZoneFace> b = faceAt("brush_b", "face_b", "up_b");
            if (!b)
                return refusal;
            if (a->Document == b->Document && a->Entity == b->Entity && a->Face == b->Face)
                return EditorOperationOutcome::Refused("link.same_face", "a link joins two different faces");

            const JsonValue* directions = arguments.Find("directions");
            PersistentEntityId link, apertureA, apertureB;
            EditorDocument& host = world.LinkHostDocument();
            EditorOperationOutcome outcome = level.RunAcrossDocuments([&] {
                PlacedLink placed = MakeLinkBetweenFaces(
                    world, { a->Zone, a->Shape }, { b->Zone, b->Shape },
                    DirectionsNamed(directions != nullptr ? directions->AsString() : std::string()), nullptr);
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
                for (const ContentRiskRecord& record : world.ValidationRecords())
                    if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == value->Id.Value)
                        problems.push_back(record);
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
