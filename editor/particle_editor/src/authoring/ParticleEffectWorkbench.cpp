#include "authoring/ParticleEffectWorkbench.h"

#include "authoring/ParticleEmitterEdits.h"
#include "data/DataDocument.h"
#include "data/JsonObjectEdit.h"

#include <particles/ParticleEffect.h>

namespace
{
DataDocumentSetConfig ConfigFor(const std::vector<std::filesystem::path>& roots)
{
    return { .ContentRoot = roots.empty() ? std::filesystem::path{} : roots.front(),
             .Subtypes = { std::string(kParticleEffectType) } };
}
} // namespace

ParticleEffectWorkbench::ParticleEffectWorkbench(DataDocumentStore& store, std::vector<std::filesystem::path> roots)
    : Documents(store, ConfigFor(roots))
    , Roots(std::move(roots))
{
    RefreshAssets();
}

void ParticleEffectWorkbench::RefreshAssets()
{
    EffectFiles.clear();
    for (ProjectFile& file : ScanProjectFiles(Roots))
        if (file.Subtype == kParticleEffectType)
            EffectFiles.push_back(std::move(file));
}

DataDocument* ParticleEffectWorkbench::Effect()
{
    return const_cast<DataDocument*>(static_cast<const ParticleEffectWorkbench*>(this)->Effect());
}

const DataDocument* ParticleEffectWorkbench::Effect() const
{
    const DataDocument* effect = EffectPath.empty() ? nullptr : Documents.Find(EffectPath);
    return effect != nullptr && effect->Subtype() == kParticleEffectType ? effect : nullptr;
}

const JsonValue* ParticleEffectWorkbench::EffectData() const
{
    const DataDocument* effect = Effect();
    return effect != nullptr ? effect->Data() : nullptr;
}

bool ParticleEffectWorkbench::Open(std::string_view path, std::string& error)
{
    if (Documents.OpenOrFocus(path, error) == nullptr)
        return false;
    FollowActive();
    return true;
}

void ParticleEffectWorkbench::FollowActive()
{
    const DataDocument* active = Documents.Active();
    if (active == nullptr || active->Subtype() != kParticleEffectType || active->VirtualPath() == EffectPath)
        return;
    EffectPath = active->VirtualPath();
    SelectEmitter(ParticleEmitterCount(*active->Data()) > 0 ? std::optional<std::size_t>(0) : std::nullopt);
}

std::optional<std::size_t> ParticleEffectWorkbench::SelectedEmitter() const
{
    const JsonValue* data = EffectData();
    if (data == nullptr || !UnkeyedPlace)
        return std::nullopt;
    if (const std::optional<std::size_t> keyed = FindParticleEmitter(*data, SelectedKey))
        return keyed;
    // A key that is gone, as after undoing the step that minted it, leaves the
    // emitter where it stood unkeyed.
    if (*UnkeyedPlace < ParticleEmitterCount(*data) && ParticleEmitterKey(*data, *UnkeyedPlace).empty())
        return UnkeyedPlace;
    return std::nullopt;
}

void ParticleEffectWorkbench::SelectEmitter(std::optional<std::size_t> index)
{
    const JsonValue* data = EffectData();
    UnkeyedPlace = data != nullptr && index && *index < ParticleEmitterCount(*data) ? index : std::nullopt;
    SelectedKey = UnkeyedPlace ? ParticleEmitterKey(*data, *UnkeyedPlace) : std::string{};
}

std::string ParticleEffectWorkbench::SelectedEmitterPath() const
{
    const std::optional<std::size_t> selected = SelectedEmitter();
    return selected ? ParticleEmitterPath(*selected) : std::string{};
}

bool ParticleEffectWorkbench::Edit(const std::function<bool(JsonValue& data)>& change)
{
    DataDocument* effect = Effect();
    if (effect == nullptr)
        return false;
    JsonValue root = effect->CopyRoot();
    JsonValue* data = root.Find("data");
    if (data == nullptr)
        return false;
    // Keyed before the change, so the selection holds its emitter by key through it.
    const std::optional<std::size_t> selected = SelectedEmitter();
    if (KeyParticleEmitters(*data) && selected)
    {
        SelectedKey = ParticleEmitterKey(*data, *selected);
        UnkeyedPlace = selected;
    }
    if (!change(*data))
        return false;
    Documents.ApplyEdit(*effect, std::move(root), DataEdit::Step);
    return true;
}

bool ParticleEffectWorkbench::EditEmitters(
    const std::function<bool(JsonValue& emitters, const DataFieldSchema& field)>& change)
{
    const DataDocument* effect = Effect();
    const DataSchema* schema = effect != nullptr ? Documents.Store().SchemaOf(*effect) : nullptr;
    const DataFieldSchema* field = schema != nullptr ? ParticleEmittersField(*schema) : nullptr;
    if (field == nullptr)
        return false;
    return Edit([&](JsonValue& data) {
        if (FindMember(data, "emitters") == nullptr)
            SetMember(data, "emitters", JsonValue(JsonValue::Array{}));
        JsonValue* emitters = FindMember(data, "emitters");
        return emitters != nullptr && change(*emitters, *field);
    });
}

bool ParticleEffectWorkbench::PreviewEdit(const std::function<bool(JsonValue& data)>& change)
{
    DataDocument* effect = Effect();
    if (effect == nullptr)
        return false;
    JsonValue root = effect->CopyRoot();
    JsonValue* data = root.Find("data");
    if (data == nullptr || !change(*data))
        return false;
    Documents.ApplyEdit(*effect, std::move(root), DataEdit::Preview);
    return true;
}

void ParticleEffectWorkbench::CommitEdit()
{
    if (DataDocument* effect = Effect())
        Documents.Store().CommitEdit(*effect);
}

void ParticleEffectWorkbench::CancelEdit()
{
    if (DataDocument* effect = Effect())
        Documents.Store().CancelEdit(*effect);
}

bool ParticleEffectWorkbench::IsEditing() const
{
    const DataDocument* effect = Effect();
    return effect != nullptr && effect->IsEditing();
}
