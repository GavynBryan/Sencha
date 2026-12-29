#include "data/DataTagUses.h"

#include "data/DataPath.h"

#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace
{
constexpr std::array<std::string_view, 3> kQueryLists{ "all", "any", "none" };

class TagUseFinder
{
public:
    std::vector<DataTagUse> Found;

    void Read(const JsonValue& value, const DataFieldSchema& field, const std::string& path)
    {
        switch (field.Kind)
        {
        case DataFieldKind::GameplayTag:
            Take(value, path);
            break;
        case DataFieldKind::Optional:
            if (!field.Children.empty())
                Read(value, field.Children.front(), path);
            break;
        case DataFieldKind::Array:
            if (value.IsArray() && !field.Children.empty())
                for (std::size_t i = 0; i < value.AsArray().size(); ++i)
                    Read(value.AsArray()[i], field.Children.front(), Element(path, i));
            break;
        case DataFieldKind::Record:
            ReadRecord(value, field, path);
            break;
        default:
            break;
        }
    }

private:
    static std::string Member(const std::string& path, std::string_view key) { return std::format("{}.{}", path, key); }
    static std::string Element(const std::string& path, std::size_t index) { return std::format("{}[{}]", path, index); }

    void Take(const JsonValue& value, const std::string& path)
    {
        if (value.IsString() && !value.AsString().empty())
            Found.push_back({ path, value.AsString() });
    }

    void ReadRecord(const JsonValue& value, const DataFieldSchema& field, const std::string& path)
    {
        if (!value.IsObject())
            return;
        for (const auto& [key, member] : value.AsObject())
        {
            const auto described = std::ranges::find(field.Children, key, &DataFieldSchema::Key);
            if (described != field.Children.end())
                Read(member, *described, Member(path, key));
            else if (field.OpenMembers)
                ReadUndescribed(member, Member(path, key));
        }
    }

    void ReadUndescribed(const JsonValue& value, const std::string& path)
    {
        if (value.IsArray())
            for (std::size_t i = 0; i < value.AsArray().size(); ++i)
                ReadUndescribed(value.AsArray()[i], Element(path, i));
        if (!value.IsObject())
            return;
        for (const auto& [key, member] : value.AsObject())
        {
            const std::string at = Member(path, key);
            if (key == "tag")
                Take(member, at);
            else if (member.IsArray() && std::ranges::find(kQueryLists, key) != kQueryLists.end())
                ReadQueryList(member.AsArray(), at);
            else
                ReadUndescribed(member, at);
        }
    }

    void ReadQueryList(const JsonValue::Array& list, const std::string& path)
    {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (list[i].IsString())
                Take(list[i], Element(path, i));
            else
                ReadUndescribed(list[i], Element(path, i));
    }
};
} // namespace

std::vector<DataTagUse> FindDataTagUses(const JsonValue& data, const DataFieldSchema& root)
{
    TagUseFinder finder;
    finder.Read(data, root, std::string(kDataPathRoot));
    return std::move(finder.Found);
}
