#pragma once

// A unit quad as glTF text with its data inside, for tests that import a mesh.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace QuadGltfText
{
inline std::string Base64Encode(std::span<const std::byte> bytes)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3)
    {
        uint32_t chunk = static_cast<uint32_t>(bytes[i]) << 16;
        if (i + 1 < bytes.size())
            chunk |= static_cast<uint32_t>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size())
            chunk |= static_cast<uint32_t>(bytes[i + 2]);

        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(i + 1 < bytes.size() ? kAlphabet[(chunk >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < bytes.size() ? kAlphabet[chunk & 0x3F] : '=');
    }
    return out;
}

template <typename T>
inline void AppendRaw(std::vector<std::byte>& blob, const T& value)
{
    const auto* begin = reinterpret_cast<const std::byte*>(&value);
    blob.insert(blob.end(), begin, begin + sizeof(T));
}

// One unit quad in the XY plane, +Z normal, U along +X and V along +Y:
//   positions (0,0,0) (1,0,0) (1,1,0) (0,1,0)
//   uvs       (0,0)   (1,0)   (1,1)   (0,1)
//   authored tangent stream (when referenced): (0,1,0,-1)
//   indices   0 1 2  0 2 3   (u16)
// Regions: pos @0 x48, nrm @48 x48, uv @96 x32, tan @128 x64, idx @192 x12.
inline std::vector<std::byte> BuildQuadBlob()
{
    std::vector<std::byte> blob;
    const float positions[] = { 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0 };
    const float normals[] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
    const float uvs[] = { 0, 0, 1, 0, 1, 1, 0, 1 };
    const float tangents[] = { 0, 1, 0, -1, 0, 1, 0, -1, 0, 1, 0, -1, 0, 1, 0, -1 };
    const uint16_t indices[] = { 0, 1, 2, 0, 2, 3 };
    for (float f : positions) AppendRaw(blob, f);
    for (float f : normals) AppendRaw(blob, f);
    for (float f : uvs) AppendRaw(blob, f);
    for (float f : tangents) AppendRaw(blob, f);
    for (uint16_t i : indices) AppendRaw(blob, i);
    return blob;
}

// One node placing mesh 0 at the origin, named like the quad mesh.
inline constexpr std::string_view kQuadNode = R"([{"name":"Quad","mesh":0}])";

// Accessor indices into the fixture: 0=pos, 1=nrm, 2=uv, 3=tan, 4=idx.
inline std::string QuadGltfSkeleton(std::string_view meshesJson, std::string_view bufferJson,
                                    std::string_view nodesJson = kQuadNode)
{
    return std::string(R"({"asset":{"version":"2.0"},)")
        + R"("nodes":)" + std::string(nodesJson) + ","
        + R"("buffers":[)" + std::string(bufferJson) + R"(],)"
        + R"("bufferViews":[)"
          R"({"buffer":0,"byteOffset":0,"byteLength":48},)"
          R"({"buffer":0,"byteOffset":48,"byteLength":48},)"
          R"({"buffer":0,"byteOffset":96,"byteLength":32},)"
          R"({"buffer":0,"byteOffset":128,"byteLength":64},)"
          R"({"buffer":0,"byteOffset":192,"byteLength":12}],)"
          R"("accessors":[)"
          R"({"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
          R"({"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},)"
          R"({"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},)"
          R"({"bufferView":3,"componentType":5126,"count":4,"type":"VEC4"},)"
          R"({"bufferView":4,"componentType":5123,"count":6,"type":"SCALAR"}],)"
        + R"("meshes":[)" + std::string(meshesJson) + "]}";
}

inline std::string QuadGltf(std::string_view meshesJson, std::string_view nodesJson = kQuadNode)
{
    const std::vector<std::byte> blob = BuildQuadBlob();
    const std::string buffer =
        R"({"byteLength":204,"uri":"data:application/octet-stream;base64,)"
        + Base64Encode(blob) + R"("})";
    return QuadGltfSkeleton(meshesJson, buffer, nodesJson);
}

inline std::span<const std::byte> AsBytes(const std::string& text)
{
    return { reinterpret_cast<const std::byte*>(text.data()), text.size() };
}

inline constexpr std::string_view kQuadMeshNoTangents =
    R"({"name":"Quad","primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":4}]})";
} // namespace QuadGltfText
