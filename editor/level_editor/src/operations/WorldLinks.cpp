#include "WorldLinks.h"

#include "DiagnosticRecords.h"
#include "EntityRecords.h"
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
            "Joins two openings with a world link, as one undoable step: an aperture stands in each, as wide and "
            "tall as the smaller opening and facing into the opening's space, and what goes in at the front of one "
            "comes out at the front of the other. The openings may be in one zone or two, both open. In a world "
            "the world scene must be focused (world.focus target=world); a level without a world holds the link "
            "itself. The link writes up to three documents, so no draft can hold it.";
        entry.Definition.Parameters = DataField::Record({}, {}, {}, {
            DataField::Field("opening_a", DataFieldKind::String, {}, "an opening's id or '@<name>', in any open zone"),
            DataField::Field("opening_b", DataFieldKind::String, {}, "the other opening, likewise"),
            DataField::Enum("directions", {}, "which way a traveller may pass; both when absent",
                            { { "both", "Both", {} }, { "a_to_b", "A to B", {} }, { "b_to_a", "B to A", {} } },
                            false),
        });
        entry.Definition.Result = MutationResultSchema({
            EntityNameSchema("link", "the link, in the world scene or the level"),
            EntityNameSchema("aperture_a", "the aperture in opening_a"),
            EntityNameSchema("aperture_b", "the aperture in opening_b"),
            ContentRiskRecordsSchema("problems"),
        });
        entry.Execute = [&level](const JsonValue& arguments) {
            WorldDocument& world = level.LevelWorld();
            if (&level.FocusLevel() != &world.LinkHostDocument())
                return EditorOperationOutcome::Refused("link.needs_world_scene",
                                                       "links live in the world scene; world.focus target=world first");
            EditorOperationOutcome refusal;
            const std::optional<ZoneOpening> a = OpeningInOpenZones(world, arguments.Find("opening_a")->AsString(), refusal);
            if (!a)
                return refusal;
            const std::optional<ZoneOpening> b = OpeningInOpenZones(world, arguments.Find("opening_b")->AsString(), refusal);
            if (!b)
                return refusal;
            if (a->Document == b->Document && a->Entity == b->Entity)
                return EditorOperationOutcome::Refused("link.same_opening", "a link joins two different openings");

            const JsonValue* directions = arguments.Find("directions");
            PersistentEntityId link, apertureA, apertureB;
            EditorDocument& host = world.LinkHostDocument();
            EditorOperationOutcome outcome = level.RunAcrossDocuments([&] {
                PlacedLink placed = MakeLinkBetweenOpenings(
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
