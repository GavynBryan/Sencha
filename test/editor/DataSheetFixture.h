#pragma once

#include "../support/LooseContent.h"
#include "data/DataDocumentSet.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

// Data files in a folder of their own, and the property sheet of whichever is shown.
struct DataSheetFixture : testing::Test
{
    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_data_sheet_" + std::to_string(std::random_device{}()));
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    std::unique_ptr<DataDocumentSet> Set;
    std::unique_ptr<DataProperties> Properties;
    DataDocument* Document = nullptr;
    mutable std::vector<PropertyNode> Nodes;

    // Once the first files are written; ones written later are found by Scan.
    void OpenContent(std::vector<std::string> subtypes)
    {
        Scan();
        Set = std::make_unique<DataDocumentSet>(
            Store, DataDocumentSetConfig{ .ContentRoot = Root, .Subtypes = std::move(subtypes) });
        Properties = std::make_unique<DataProperties>(*Set, [this] { return Document; });
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Properties.reset();
        Set.reset();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    void Write(const std::string& name, std::string_view text) const
    {
        std::filesystem::create_directories(Root / "data");
        std::ofstream(Root / "data" / name, std::ios::trunc) << text;
    }

    void Scan() { (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds()); }

    void Show(std::string_view name)
    {
        std::string error;
        Document = Set->OpenOrFocus("asset://data/" + std::string(name) + ".sdata", error);
        ASSERT_NE(Document, nullptr) << error;
    }

    static const PropertyNode* Within(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
        {
            if (node.Key == key)
                return &node;
            if (const PropertyNode* child = Within(node.Children, key))
                return child;
        }
        return nullptr;
    }

    [[nodiscard]] const PropertyNode* Find(std::string_view key) const
    {
        Nodes = Properties->Nodes();
        return Within(Nodes, key);
    }

    [[nodiscard]] PropertyNode Row(std::string_view key) const
    {
        const PropertyNode* row = Find(key);
        EXPECT_NE(row, nullptr) << key;
        return row != nullptr ? *row : PropertyNode{};
    }

    PropertyEditResult Commit(std::string_view key, std::string_view value)
    {
        return Properties->BeginEdit(key) ? Properties->CommitEdit(key, value) : PropertyEditResult::Refused;
    }
};
