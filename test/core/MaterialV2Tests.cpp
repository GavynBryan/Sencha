#include <assets/material/MaterialLoader.h>
#include <assets/material/MaterialWriter.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace
{
    JsonValue ParseMaterialText(std::string_view text)
    {
        const std::optional<JsonValue> parsed = JsonParse(std::string(text));
        EXPECT_TRUE(parsed.has_value());
        return parsed.value_or(JsonValue{});
    }
}

TEST(MaterialV2, RejectsVersionOne)
{
    MaterialDescription description;
    MaterialParseError error;
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({"version": 1})"),
                                   description, &error));
    EXPECT_FALSE(error.Message.empty());
}

TEST(MaterialV2, CurrentVersionUsesStandardLitDefaults)
{
    MaterialDescription description;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(ParseMaterialText(R"({"version": 2})"),
                                  description, &error)) << error.Message;

    EXPECT_EQ(description.Shading, MaterialShading::StandardLit);
    EXPECT_FLOAT_EQ(description.SpecularIntensity, 0.5f);
    EXPECT_FLOAT_EQ(description.EmissiveStrength, 1.0f);
    EXPECT_FALSE(description.DoubleSided);
    EXPECT_TRUE(description.ReceiveShadows);
    EXPECT_TRUE(description.CastShadows);
}

TEST(MaterialV2, ParsesCompleteMaterialFields)
{
    MaterialDescription description;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(ParseMaterialText(R"({
        "version": 2,
        "shading": "unlit",
        "specular_factor": 0.25,
        "emissive_strength": 4.0,
        "double_sided": true,
        "receive_shadows": false,
        "cast_shadows": false
    })"), description, &error)) << error.Message;

    EXPECT_EQ(description.Shading, MaterialShading::Unlit);
    EXPECT_FLOAT_EQ(description.SpecularIntensity, 0.25f);
    EXPECT_FLOAT_EQ(description.EmissiveStrength, 4.0f);
    EXPECT_TRUE(description.DoubleSided);
    EXPECT_FALSE(description.ReceiveShadows);
    EXPECT_FALSE(description.CastShadows);
}

TEST(MaterialV2, RejectsUnknownShading)
{
    MaterialDescription description;
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({
        "version": 2,
        "shading": "lit_but_spooky"
    })"), description));
}

TEST(MaterialV2, ValidatesStandardLitFieldRanges)
{
    MaterialDescription description;
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({
        "version": 2,
        "specular_factor": 1.25
    })"), description));
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({
        "version": 2,
        "emissive_strength": -1.0
    })"), description));
}

TEST(MaterialV2, WriterRoundTripsCompleteMaterialFields)
{
    MaterialDescription written;
    written.Shading = MaterialShading::Unlit;
    written.SpecularIntensity = 0.7f;
    written.EmissiveStrength = 3.5f;
    written.DoubleSided = true;
    written.ReceiveShadows = false;
    written.CastShadows = false;
    written.Surface = "surface.metal";

    const JsonValue json = WriteMaterialJson(written);
    const JsonValue* version = json.Find("version");
    ASSERT_NE(version, nullptr);
    EXPECT_EQ(static_cast<uint32_t>(version->AsNumber()), kSmatVersion);

    MaterialDescription parsed;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(json, parsed, &error)) << error.Message;
    EXPECT_EQ(parsed.Shading, MaterialShading::Unlit);
    EXPECT_FLOAT_EQ(parsed.SpecularIntensity, 0.7f);
    EXPECT_FLOAT_EQ(parsed.EmissiveStrength, 3.5f);
    EXPECT_TRUE(parsed.DoubleSided);
    EXPECT_FALSE(parsed.ReceiveShadows);
    EXPECT_FALSE(parsed.CastShadows);
    EXPECT_EQ(parsed.Surface, "surface.metal");
}

TEST(MaterialV2, WriterRoundTripsEveryAlphaMode)
{
    for (const MaterialAlphaMode mode :
         { MaterialAlphaMode::Opaque, MaterialAlphaMode::Mask, MaterialAlphaMode::Blend, MaterialAlphaMode::Decal })
    {
        MaterialDescription written;
        written.AlphaMode = mode;
        MaterialDescription parsed;
        MaterialParseError error;
        ASSERT_TRUE(ParseMaterialJson(WriteMaterialJson(written), parsed, &error)) << error.Message;
        EXPECT_EQ(parsed.AlphaMode, mode);
    }
    MaterialDescription parsed;
    ASSERT_TRUE(ParseMaterialJson(ParseMaterialText(R"({ "version": 2, "alpha_mode": "decal" })"), parsed));
    EXPECT_EQ(parsed.AlphaMode, MaterialAlphaMode::Decal);
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({ "version": 2, "alpha_mode": "sticker" })"), parsed));
}

TEST(MaterialV2, WriterRoundTripsAMaterialShader)
{
    MaterialDescription written;
    written.Shader = "game.surface";
    written.ShaderParams = { Vec4(1.0f, 2.0f, 3.0f, 4.0f), Vec4(0.5f, 0.0f, 0.0f, 0.0f) };

    MaterialDescription parsed;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(WriteMaterialJson(written), parsed, &error)) << error.Message;
    EXPECT_EQ(parsed.Shader, "game.surface");
    EXPECT_FLOAT_EQ(parsed.ShaderParams[0].W, 4.0f);
    EXPECT_FLOAT_EQ(parsed.ShaderParams[1].X, 0.5f);
}

TEST(MaterialV2, ASurfaceIsATagsName)
{
    MaterialDescription desc;
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({ "version": 2, "surface": 3 })"), desc));
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({ "version": 2, "surface": "" })"), desc));
}

TEST(MaterialV2, ShaderParamsNeedAShader)
{
    MaterialDescription desc;
    MaterialParseError error;
    EXPECT_FALSE(ParseMaterialJson(ParseMaterialText(R"({ "version": 2, "shader_params": [[1, 1, 1, 1]] })"), desc,
                                   &error));
    EXPECT_NE(error.Message.find("shader_params"), std::string::npos);
}

TEST(MaterialV2, RejectsMoreShaderParamsThanTheBlockHolds)
{
    MaterialDescription desc;
    MaterialParseError error;
    EXPECT_FALSE(ParseMaterialJson(
        ParseMaterialText(R"({ "version": 2, "shader": "s", "shader_params": [[0,0,0,0], [0,0,0,0], [0,0,0,0]] })"),
        desc, &error));
}
