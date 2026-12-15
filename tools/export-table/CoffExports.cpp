#include "CoffExports.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::uint16_t kMachineX64 = 0x8664;
    constexpr std::uint32_t kSectionIsComdat = 0x00001000;
    constexpr std::uint32_t kSectionIsExecutable = 0x20000000;
    constexpr std::uint8_t kStorageExternal = 2;
    constexpr std::uint8_t kStorageStatic = 3;
    constexpr std::uint8_t kSelectNoDuplicates = 1;

    constexpr std::size_t kSectionHeaderSize = 40;
    constexpr std::size_t kShortNameSize = 8;

    // {D1BAA1C7-BAEE-4BA9-AF20-FAF66AA4DCB8}, what /bigobj writes.
    constexpr std::array<std::uint8_t, 16> kBigObjectClass{
        0xC7, 0xA1, 0xBA, 0xD1, 0xEE, 0xBA, 0xA9, 0x4B,
        0xAF, 0x20, 0xFA, 0xF6, 0x6A, 0xA4, 0xDC, 0xB8 };

    class ObjectBytes
    {
    public:
        explicit ObjectBytes(std::span<const std::byte> bytes) : Bytes(bytes) {}

        template <typename T>
        T Read(std::size_t offset) const
        {
            T value;
            std::memcpy(&value, Slice(offset, sizeof(T)).data(), sizeof(T));
            return value;
        }

        std::string_view Text(std::size_t offset, std::size_t limit) const
        {
            const auto field = Slice(offset, limit);
            const auto end = std::find(field.begin(), field.end(), std::byte{ 0 });
            return { reinterpret_cast<const char*>(field.data()),
                     static_cast<std::size_t>(end - field.begin()) };
        }

        std::size_t Size() const { return Bytes.size(); }

    private:
        std::span<const std::byte> Slice(std::size_t offset, std::size_t size) const
        {
            if (offset > Bytes.size() || size > Bytes.size() - offset)
                throw CoffError("truncated object");
            return Bytes.subspan(offset, size);
        }

        std::span<const std::byte> Bytes;
    };

    struct ObjectLayout
    {
        bool IsBig = false;
        std::size_t SectionCount = 0;
        std::size_t SectionTable = 0;
        std::size_t SymbolCount = 0;
        std::size_t SymbolTable = 0;

        std::size_t SymbolSize() const { return IsBig ? 20 : 18; }
        std::size_t StringTable() const { return SymbolTable + SymbolCount * SymbolSize(); }
    };

    struct Symbol
    {
        std::int32_t Section;
        std::uint8_t Storage;
        std::uint8_t AuxiliaryCount;
    };

    void RequireX64(std::uint16_t machine)
    {
        if (machine != kMachineX64)
            throw CoffError("not an x64 object");
    }

    bool HasBigObjectClass(const ObjectBytes& bytes)
    {
        return bytes.Read<std::array<std::uint8_t, 16>>(12) == kBigObjectClass;
    }

    ObjectLayout ReadLayout(const ObjectBytes& bytes)
    {
        const bool isAnonymous = bytes.Read<std::uint16_t>(0) == 0
            && bytes.Read<std::uint16_t>(2) == 0xFFFF;
        if (!isAnonymous)
        {
            RequireX64(bytes.Read<std::uint16_t>(0));
            return { .IsBig = false,
                     .SectionCount = bytes.Read<std::uint16_t>(2),
                     .SectionTable = 20u + bytes.Read<std::uint16_t>(16),
                     .SymbolCount = bytes.Read<std::uint32_t>(12),
                     .SymbolTable = bytes.Read<std::uint32_t>(8) };
        }

        if (!HasBigObjectClass(bytes))
            throw CoffError("no symbol table; objects compiled with /GL cannot be read");
        RequireX64(bytes.Read<std::uint16_t>(6));
        return { .IsBig = true,
                 .SectionCount = bytes.Read<std::uint32_t>(44),
                 .SectionTable = 56,
                 .SymbolCount = bytes.Read<std::uint32_t>(52),
                 .SymbolTable = bytes.Read<std::uint32_t>(48) };
    }

    Symbol ReadSymbol(const ObjectBytes& bytes, const ObjectLayout& layout, std::size_t offset)
    {
        const std::size_t storage = offset + (layout.IsBig ? 18 : 16);
        return { .Section = layout.IsBig ? bytes.Read<std::int32_t>(offset + 12)
                                         : bytes.Read<std::int16_t>(offset + 12),
                 .Storage = bytes.Read<std::uint8_t>(storage),
                 .AuxiliaryCount = bytes.Read<std::uint8_t>(storage + 1) };
    }

    std::string_view ReadSymbolName(const ObjectBytes& bytes, const ObjectLayout& layout,
                                    std::size_t offset)
    {
        if (bytes.Read<std::uint32_t>(offset) != 0)
            return bytes.Text(offset, kShortNameSize);

        const std::size_t name = layout.StringTable() + bytes.Read<std::uint32_t>(offset + 4);
        if (name >= bytes.Size())
            throw CoffError("symbol name outside the string table");
        return bytes.Text(name, bytes.Size() - name);
    }
}

void CollectExportedFunctions(std::span<const std::byte> object, std::set<std::string>& names)
{
    const ObjectBytes bytes(object);
    const ObjectLayout layout = ReadLayout(bytes);

    // Section numbers are one-based. A COMDAT section's selection comes from the
    // section's own symbol, which precedes every other symbol defined in it.
    std::vector<bool> holdsSoleDefinitions(layout.SectionCount + 1, false);
    std::vector<bool> isExecutable(layout.SectionCount + 1, false);
    std::vector<bool> awaitsSelection(layout.SectionCount + 1, false);
    for (std::size_t section = 1; section <= layout.SectionCount; ++section)
    {
        const auto flags = bytes.Read<std::uint32_t>(
            layout.SectionTable + (section - 1) * kSectionHeaderSize + 36);
        isExecutable[section] = (flags & kSectionIsExecutable) != 0;
        awaitsSelection[section] = (flags & kSectionIsComdat) != 0;
        holdsSoleDefinitions[section] = !awaitsSelection[section];
    }

    for (std::size_t index = 0; index < layout.SymbolCount;)
    {
        const std::size_t offset = layout.SymbolTable + index * layout.SymbolSize();
        const Symbol symbol = ReadSymbol(bytes, layout, offset);
        index += 1u + symbol.AuxiliaryCount;

        if (symbol.Section <= 0)
            continue;
        const auto section = static_cast<std::size_t>(symbol.Section);
        if (section > layout.SectionCount)
            throw CoffError("symbol in a section the object does not have");

        if (awaitsSelection[section] && symbol.Storage == kStorageStatic
            && symbol.AuxiliaryCount > 0)
        {
            const auto selection = bytes.Read<std::uint8_t>(offset + layout.SymbolSize() + 14);
            holdsSoleDefinitions[section] = selection == kSelectNoDuplicates;
            awaitsSelection[section] = false;
            continue;
        }

        if (symbol.Storage == kStorageExternal && isExecutable[section]
            && holdsSoleDefinitions[section])
            names.emplace(ReadSymbolName(bytes, layout, offset));
    }
}
