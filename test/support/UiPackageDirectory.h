#pragma once

#include <assets/cook/ContentManifestCook.h>
#include <assets/ui/UiPackage.h>
#include <assets/ui/UiPackageSerializer.h>
#include <core/logging/LoggingProvider.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A content root of UI packages a test writes from its own markup. Gone when this is.
class UiPackageDirectory
{
public:
    UiPackageDirectory()
        : Root(std::filesystem::temp_directory_path() / ("sencha_ui_packages_" + std::to_string(std::random_device{}())))
    {
        std::filesystem::create_directories(Root / "ui");
    }
    ~UiPackageDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }
    UiPackageDirectory(const UiPackageDirectory&) = delete;
    UiPackageDirectory& operator=(const UiPackageDirectory&) = delete;

    // The package is asset://ui/<name>.sui, and its markup links its sheet as <name>.rcss.
    void Write(const std::string& name, std::string_view markup, std::string_view style)
    {
        UiPackage package;
        package.RootDocumentName = name + ".rml";
        package.Blobs.push_back(MakeBlob(name + ".rml", UiBlobKind::Document, markup));
        package.Blobs.push_back(MakeBlob(name + ".rcss", UiBlobKind::StyleSheet, style));

        std::vector<std::byte> bytes;
        ASSERT_TRUE(WriteSuiToBytes(package, bytes));
        std::ofstream(Root / "ui" / (name + ".sui"), std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        LoggingProvider logging;
        ASSERT_TRUE(RefreshContentManifest(Root, logging.GetLogger<UiPackageDirectory>()));
    }

    [[nodiscard]] std::string PathString() const { return Root.generic_string(); }

private:
    static UiPackageBlob MakeBlob(const std::string& name, UiBlobKind kind, std::string_view text)
    {
        const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
        return { .VirtualName = name, .SourcePath = "ui/" + name, .Kind = kind, .Bytes = { bytes.begin(), bytes.end() } };
    }

    std::filesystem::path Root;
};
