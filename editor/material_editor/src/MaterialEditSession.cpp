#include "MaterialEditSession.h"

#include <assets/material/MaterialLoader.h>
#include <assets/material/MaterialWriter.h>

namespace
{
    bool SameVec4(const Vec4& a, const Vec4& b)
    {
        return a.X == b.X && a.Y == b.Y && a.Z == b.Z && a.W == b.W;
    }

    bool SameTextures(const MaterialDescription& a, const MaterialDescription& b)
    {
        return a.BaseColorTexture.Path == b.BaseColorTexture.Path
            && a.NormalTexture.Path == b.NormalTexture.Path
            && a.OrmTexture.Path == b.OrmTexture.Path
            && a.EmissiveTexture.Path == b.EmissiveTexture.Path;
    }
}

bool SameMaterialDescription(const MaterialDescription& a, const MaterialDescription& b)
{
    return a.Shading == b.Shading
        && SameVec4(a.BaseColorFactor, b.BaseColorFactor)
        && SameTextures(a, b)
        && a.NormalScale == b.NormalScale
        && a.RoughnessFactor == b.RoughnessFactor
        && a.MetallicFactor == b.MetallicFactor
        && a.SpecularIntensity == b.SpecularIntensity
        && SameVec4(a.EmissiveFactor, b.EmissiveFactor)
        && a.EmissiveStrength == b.EmissiveStrength
        && a.AlphaMode == b.AlphaMode
        && a.AlphaCutoff == b.AlphaCutoff
        && a.DoubleSided == b.DoubleSided
        && a.ReceiveShadows == b.ReceiveShadows
        && a.CastShadows == b.CastShadows
        && a.Surface == b.Surface;
}

bool MaterialEditSession::Open(std::string virtualPath, std::string filePath, std::string* error)
{
    MaterialDescription loaded;
    MaterialParseError parseError;
    if (!LoadMaterialFromFile(filePath, loaded, &parseError))
    {
        if (error != nullptr)
            *error = parseError.Message;
        return false;
    }

    OpenVirtualPath = std::move(virtualPath);
    OpenFilePath = std::move(filePath);
    Baseline.Record(OpenFilePath);
    SavedState = loaded;
    WorkingState = loaded;
    Dirty = false;
    ++StateVersion;
    return true;
}

void MaterialEditSession::Close()
{
    OpenVirtualPath.clear();
    OpenFilePath.clear();
    SavedState = MaterialDescription{};
    WorkingState = MaterialDescription{};
    Dirty = false;
    ++StateVersion;
}

void MaterialEditSession::SetWorking(const MaterialDescription& description)
{
    if (SameMaterialDescription(WorkingState, description))
        return;
    WorkingState = description;
    Dirty = !SameMaterialDescription(WorkingState, SavedState);
    ++StateVersion;
}

bool MaterialEditSession::IsExternallyModified() const
{
    return HasOpen() && Baseline.FileChanged(OpenFilePath);
}

bool MaterialEditSession::Save(std::string* error)
{
    if (IsExternallyModified())
    {
        if (error != nullptr)
            *error = "the file changed on disk since it was read";
        return false;
    }
    return SaveOverFile(error);
}

bool MaterialEditSession::SaveOverFile(std::string* error)
{
    if (!HasOpen())
    {
        if (error != nullptr)
            *error = "no material is open";
        return false;
    }
    if (!SaveMaterialFile(OpenFilePath, WorkingState, error))
        return false;
    Baseline.Record(OpenFilePath);
    SavedState = WorkingState;
    Dirty = false;
    return true;
}

bool MaterialEditSession::ReloadFromFile(std::string* error)
{
    std::string virtualPath = OpenVirtualPath;
    std::string filePath = OpenFilePath;
    return Open(std::move(virtualPath), std::move(filePath), error);
}

bool MaterialEditSession::SaveTo(const std::string& filePath, std::string* error) const
{
    // A copy is a new asset, born with the id of where it is written.
    MaterialDescription copy = WorkingState;
    copy.Id = {};
    return SaveMaterialFile(filePath, copy, error);
}

bool MaterialEditSession::CreateNew(const std::string& filePath, std::string* error)
{
    return SaveMaterialFile(filePath, MaterialDescription{}, error);
}

void MaterialEditSession::RenameTo(std::string virtualPath, std::string filePath)
{
    if (!HasOpen())
        return;
    OpenVirtualPath = std::move(virtualPath);
    OpenFilePath = std::move(filePath);
    Baseline.Record(OpenFilePath);
}
