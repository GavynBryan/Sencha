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
            "Joins two brush faces with a world link, as one undoable step: an aperture stands on each, its "
            "bottom edge on the middle of the face's, as wide and tall as the smaller face. Its front looks "
            "into the air the face borders: the side a solid brush's face is seen from (a room's wall from "
            "inside it), or the inside of a volume or cutter. What goes in at the front of one comes out at the "
            "front of the other. Each face must be upright, within 10 degrees. The brushes may be in one zone or two, both "
            "open. In a world the world scene must be focused (world.focus target=world); a level without a world "
            "holds the link itself. The link writes up to three documents, so no draft can hold it.";
        entry.Definition.Parameters = DataField::Record({}, {}, {}, {
            DataField::Field("brush_a", DataFieldKind::String, {}, "a brush's id or '@<name>', in any open zone"),
            AxisDirectionField("face_a", "the face of brush_a looking this way"),
            DataField::Field("brush_b", DataFieldKind::String, {}, "the other brush, likewise"),
            AxisDirectionField("face_b", "the face of brush_b looking this way"),
            DataField::Enum("directions", {}, "which way a traveller may pass; both when absent",
                            { { "both", "Both", {} }, { "a_to_b", "A to B", {} }, { "b_to_a", "B to A", {} } },
                            false),
            DataField::OptionalNumber("minimum_exit_rise", {},
                                      "how high, in metres, a character always rises out of an end that lies in a "
                                      "floor; 0 for no help",
                                      WorldLink{}.MinimumExitRise, 0.0),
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
            const std::optional<ZoneFace> a = FaceInOpenZones(world, arguments.Find("brush_a")->AsString(),
                                                              arguments.Find("face_a")->AsString(), refusal);
            if (!a)
                return refusal;
            const std::optional<ZoneFace> b = FaceInOpenZones(world, arguments.Find("brush_b")->AsString(),
                                                              arguments.Find("face_b")->AsString(), refusal);
            if (!b)
                return refusal;
            if (a->Document == b->Document && a->Entity == b->Entity && a->Face == b->Face)
                return EditorOperationOutcome::Refused("link.same_face", "a link joins two different faces");

            WorldLink settings;
            if (const JsonValue* directions = arguments.Find("directions"); directions != nullptr)
                settings.Directions = DirectionsNamed(directions->AsString());
            if (const JsonValue* rise = arguments.Find("minimum_exit_rise"); rise != nullptr)
                settings.MinimumExitRise = static_cast<float>(rise->AsNumber());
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
