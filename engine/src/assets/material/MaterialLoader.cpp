#include <assets/material/MaterialLoader.h>

#include <core/assets/AssetIdentity.h>
#include <core/assets/AssetRefCodec.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <render/TargetTextures.h>

#include <format>
#include <fstream>
#include <sstream>

namespace
{
    bool Fail(MaterialParseError* error, std::string message)
    {
        if (error)
            error->Message = std::move(message);
        return false;
    }

    bool ReadBool(const JsonValue& value, std::string_view key,
                  bool& out, MaterialParseError* error)
    {
        if (!value.IsBool())
            return Fail(error, std::format("'{}' must be a boolean", key));
        out = value.AsBool();
        return true;
    }

    bool ReadFloat(const JsonValue& value, std::string_view key,
                   float& out, MaterialParseError* error)
    {
        if (!value.IsNumber())
            return Fail(error, std::format("'{}' must be a number", key));
        out = static_cast<float>(value.AsNumber());
        return true;
    }

    bool ReadFactor(const JsonValue& value, std::string_view key, std::size_t components,
                    Vec4& out, MaterialParseError* error)
    {
        if (!value.IsArray() || value.Size() != components)
            return Fail(error, std::format("'{}' must be an array of {} numbers", key, components));

        const JsonValue::Array& items = value.AsArray();
        float channels[4] = { out.X, out.Y, out.Z, out.W };
        for (std::size_t i = 0; i < components; ++i)
        {
            if (!items[i].IsNumber())
                return Fail(error, std::format("'{}' must be an array of {} numbers", key, components));
            channels[i] = static_cast<float>(items[i].AsNumber());
        }

        out = Vec4(channels[0], channels[1], channels[2], channels[3]);
        return true;
    }

    bool ReadTextureRef(const JsonValue& value, std::string_view key,
                        AssetRef& out, MaterialParseError* error)
    {
        // `target:NAME` names a texture drawn at runtime (render/TargetTextures.h).
        // It is not an asset, so it carries no id and the cook collects nothing
        // from it.
        if (value.IsString() && value.AsString().starts_with(kTargetTextureScheme))
        {
            if (!ParseTargetTextureRef(value.AsString()).has_value())
                return Fail(error, std::format("'{}' names no target after '{}'", key, kTargetTextureScheme));
            out = AssetRef{ AssetType::Texture, value.AsString() };
            return true;
        }
        std::optional<AssetRef> ref = AssetRefFromJson(value);
        if (!ref.has_value())
            return Fail(error, std::format("'{}' must be an asset path or an {{id, path}} reference", key));

        out = std::move(*ref);
        out.Type = AssetType::Texture;
        return true;
    }

    bool ReadName(const JsonValue& value, std::string& out, const char* expected, MaterialParseError* error)
    {
        if (!value.IsString() || value.AsString().empty())
            return Fail(error, expected);
        out = value.AsString();
        return true;
    }

    bool ReadShading(const JsonValue& value, MaterialShading& out, MaterialParseError* error)
    {
        if (!value.IsString())
            return Fail(error, "'shading' must be a string");

        const std::string& shading = value.AsString();
        if (shading == "standard_lit") { out = MaterialShading::StandardLit; return true; }
        if (shading == "unlit")        { out = MaterialShading::Unlit; return true; }
        return Fail(error, std::format(
            "unknown shading '{}' (expected standard_lit or unlit)", shading));
    }

    bool ReadShaderParams(const JsonValue& value, std::array<Vec4, kMaterialShaderParamCount>& out,
                          MaterialParseError* error)
    {
        if (!value.IsArray() || value.Size() > out.size())
            return Fail(error, std::format("'shader_params' must be an array of at most {} arrays of 4 numbers",
                                           out.size()));
        for (std::size_t i = 0; i < value.Size(); ++i)
            if (!ReadFactor(value.AsArray()[i], "shader_params", 4, out[i], error))
                return false;
        return true;
    }

    bool ReadAlphaMode(const JsonValue& value, MaterialAlphaMode& out, MaterialParseError* error)
    {
        if (!value.IsString())
            return Fail(error, "'alpha_mode' must be a string");

        const std::string& mode = value.AsString();
        if (mode == "opaque") { out = MaterialAlphaMode::Opaque; return true; }
        if (mode == "mask")   { out = MaterialAlphaMode::Mask; return true; }
        if (mode == "blend")  { out = MaterialAlphaMode::Blend; return true; }
        if (mode == "decal")  { out = MaterialAlphaMode::Decal; return true; }
        return Fail(error, std::format(
            "unknown alpha_mode '{}' (expected opaque, mask, blend, or decal)", mode));
    }
} // namespace

bool ParseMaterialJson(const JsonValue& root, MaterialDescription& out, MaterialParseError* error)
{
    if (!root.IsObject())
        return Fail(error, "material root must be a JSON object");

    const JsonValue* versionValue = root.Find("version");
    if (versionValue == nullptr || !versionValue->IsNumber())
        return Fail(error, "missing or non-numeric 'version'");

    const uint32_t version = static_cast<uint32_t>(versionValue->AsNumber());
    if (version != kSmatVersion)
        return Fail(error, std::format("unsupported material version {} (expected {})",
                                       versionValue->AsNumber(), kSmatVersion));

    MaterialDescription desc;
    bool hasShaderParams = false;
    for (const auto& [key, value] : root.AsObject())
    {
        bool ok = true;
        if (key == "version")
            continue;
        else if (key == kAssetIdKey)
        {
            const std::optional<AssetId> id = StatedAssetId(root);
            if (!id.has_value())
                return Fail(error, "'id' must be 16 lowercase hex digits");
            desc.Id = *id;
        }
        else if (key == "shading")
            ok = ReadShading(value, desc.Shading, error);
        else if (key == "base_color_factor")
            ok = ReadFactor(value, key, 4, desc.BaseColorFactor, error);
        else if (key == "base_color_texture")
            ok = ReadTextureRef(value, key, desc.BaseColorTexture, error);
        else if (key == "normal_texture")
            ok = ReadTextureRef(value, key, desc.NormalTexture, error);
        else if (key == "normal_scale")
            ok = ReadFloat(value, key, desc.NormalScale, error);
        else if (key == "orm_texture")
            ok = ReadTextureRef(value, key, desc.OrmTexture, error);
        else if (key == "roughness_factor")
            ok = ReadFloat(value, key, desc.RoughnessFactor, error);
        else if (key == "metallic_factor")
            ok = ReadFloat(value, key, desc.MetallicFactor, error);
        else if (key == "specular_factor")
            ok = ReadFloat(value, key, desc.SpecularIntensity, error);
        else if (key == "emissive_factor")
            ok = ReadFactor(value, key, 3, desc.EmissiveFactor, error);
        else if (key == "emissive_texture")
            ok = ReadTextureRef(value, key, desc.EmissiveTexture, error);
        else if (key == "emissive_strength")
            ok = ReadFloat(value, key, desc.EmissiveStrength, error);
        else if (key == "alpha_mode")
            ok = ReadAlphaMode(value, desc.AlphaMode, error);
        else if (key == "alpha_cutoff")
            ok = ReadFloat(value, key, desc.AlphaCutoff, error);
        else if (key == "double_sided")
            ok = ReadBool(value, key, desc.DoubleSided, error);
        else if (key == "receive_shadows")
            ok = ReadBool(value, key, desc.ReceiveShadows, error);
        else if (key == "cast_shadows")
            ok = ReadBool(value, key, desc.CastShadows, error);
        else if (key == "surface")
            ok = ReadName(value, desc.Surface, "'surface' must be a gameplay tag's name", error);
        else if (key == "shader")
            ok = ReadName(value, desc.Shader, "'shader' must be a shader's registered name", error);
        else if (key == "shader_params")
        {
            ok = ReadShaderParams(value, desc.ShaderParams, error);
            hasShaderParams = true;
        }
        else
            return Fail(error, std::format("unknown material key '{}'", key));

        if (!ok)
            return false;
    }

    if (desc.SpecularIntensity < 0.0f || desc.SpecularIntensity > 1.0f)
        return Fail(error, "'specular_factor' must be between 0 and 1");
    if (desc.EmissiveStrength < 0.0f)
        return Fail(error, "'emissive_strength' must be non-negative");
    if (hasShaderParams && desc.Shader.empty())
        return Fail(error, "'shader_params' needs a 'shader' to read them");

    out = desc;
    return true;
}

bool DecodeMaterial(std::span<const std::byte> bytes, MaterialDescription& out, MaterialParseError* error)
{
    JsonParseError parseError;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const std::optional<JsonValue> root = JsonParse(text, &parseError);
    if (!root.has_value())
        return Fail(error, std::format("material JSON parse error at {}: {}",
                                       parseError.Position, parseError.Message));

    return ParseMaterialJson(*root, out, error);
}

bool LoadMaterialFromFile(std::string_view path, MaterialDescription& out, MaterialParseError* error)
{
    std::ifstream file{ std::string(path) };
    if (!file.is_open())
        return Fail(error, std::format("could not open material file '{}'", path));

    std::ostringstream buffer;
    buffer << file.rdbuf();

    const std::string text = buffer.str();
    return DecodeMaterial(std::as_bytes(std::span(text)), out, error);
}
