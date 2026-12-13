#include "WorldZones.h"

#include "LevelJson.h"
#include "LevelSubjects.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include <core/metadata/DataSchemaFields.h>
#include <zone/WorldPartitionManifest.h>

#include <string>

std::optional<ZoneId> ZoneNamed(const WorldPartitionManifest& manifest, std::string_view text)
{
    if (const std::optional<ZoneId> id = ZoneIdFromString(text))
        for (const ZoneHeader& header : manifest.Zones)
            if (header.Id == *id)
                return id;
    return ZoneDisplayedAs(manifest, text);
}

JsonValue ZoneJson(const WorldPartitionManifest& manifest, ZoneId zone)
{
    return JsonValue(JsonValue::Object{ { "id", JsonValue(ZoneIdToString(zone)) },
                                        { "name", JsonValue(ZoneDisplayName(manifest, zone)) } });
}

std::optional<ZoneFace> FaceInOpenZones(WorldDocument& world, std::string_view subject, std::string_view facing,
                                        EditorOperationOutcome& refusal)
{
    std::optional<ZoneFace> found;
    refusal = EditorOperationOutcome::Refused("subject.not_found", "no open zone holds that brush");
    const std::optional<Vec3d> direction = AxisDirection(facing);
    world.VisitOpenZones([&](ZoneId zone, EditorDocument& document, auto&) {
        const SubjectResolution resolved = ResolveEntitySubject(document, subject);
        if (found || !resolved.Resolved())
            return;
        const EntityId entity = resolved.Entities.front();
        const EditorScene& scene = document.GetScene();
        const std::optional<std::uint32_t> face = direction ? FaceToward(scene, entity, *direction) : std::nullopt;
        if (!face)
        {
            refusal = EditorOperationOutcome::Refused("brush.no_face", "it has no brush face looking that way");
            return;
        }
        const LinkFaceResult shape = LinkFaceOf(scene, entity, *face);
        if (shape.Status == LinkFaceStatus::NotUpright)
        {
            refusal = EditorOperationOutcome::Refused("link.face_not_upright",
                                                      "that face leans more than 10 degrees from upright; a link end "
                                                      "stands on an upright face");
            return;
        }
        if (!shape.Face)
        {
            refusal = EditorOperationOutcome::Refused("brush.no_face", "it has no brush face looking that way");
            return;
        }
        found = ZoneFace{ zone, &document, entity, *face, *shape.Face };
    });
    return found;
}

DataFieldSchema ZoneSchema(std::string key)
{
    return DataField::Record(std::move(key), {}, {}, {
        DataField::Field("id", DataFieldKind::String, {}, {}), DataField::Field("name", DataFieldKind::String, {}, {}) });
}

namespace
{
    EditorOperationEntry Focus(WorldDocument& world)
    {
        EditorOperationEntry entry;
        entry.Definition.Name = "world.focus";
        entry.Definition.Kind = EditorOperationKind::Session;
        entry.Definition.Category = "World";
        entry.Definition.Description =
            "Chooses which document of the world the level operations read and write: a zone, by id or name, "
            "or 'world' for the world scene, which holds the docks. Opens the zone when it is closed. Live, it "
            "moves the designer's focus too.";
        entry.Definition.Parameters = DataField::Record({}, {}, {}, {
            DataField::Field("target", DataFieldKind::String, {}, "a zone's id or name, or 'world'"),
        });
        entry.Definition.Result = DataField::Record({}, {}, {}, {
            DataField::Field("focus", DataFieldKind::String, {}, "the zone's id, or 'world'"),
        });
        entry.Execute = [&world](const JsonValue& arguments) {
            if (!world.IsWorld())
                return EditorOperationOutcome::Refused("world.none", "a single level is open, not a world");
            const std::string& target = arguments.Find("target")->AsString();
            if (target == "world")
            {
                if (!world.FocusWorldScene())
                    return EditorOperationOutcome::Refused("world.no_scene", "the world has no world scene");
                return EditorOperationOutcome::Ok(JsonValue(JsonValue::Object{ { "focus", JsonValue("world") } }));
            }
            const std::optional<ZoneId> zone = ZoneNamed(world.Manifest(), target);
            if (!zone)
                return EditorOperationOutcome::Refused("world.zone_unknown", "the world has no zone '" + target + "'");
            if (!world.SetFocusZone(*zone))
                return EditorOperationOutcome::Refused("world.zone_unopenable", "the zone '" + target + "' could not be opened");
            return EditorOperationOutcome::Ok(JsonValue(JsonValue::Object{ { "focus", JsonValue(ZoneIdToString(*zone)) } }));
        };
        return entry;
    }
}

std::vector<EditorOperationEntry> WorldFocusOperations(WorldDocument& world)
{
    std::vector<EditorOperationEntry> entries;
    entries.push_back(Focus(world));
    return entries;
}
