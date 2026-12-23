#pragma once

#include "document/DocumentSerialization.h"
#include "project/CookSession.h"

#include "../support/SidecarFiles.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A content folder of its own with what a cook of the level "hall" publishes. Its acoustics are one stone floor until
// others are published.
struct PublishedHall
{
    PublishedHall()
    {
        std::filesystem::remove_all(Root);
        PublishScene(HallSidecars().Acoustics);
        PublishAcoustics(EncodeAcousticZoneFile(AcousticsOver("surface.stone")));
    }

    ~PublishedHall()
    {
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    PublishedHall(const PublishedHall&) = delete;
    PublishedHall& operator=(const PublishedHall&) = delete;

    static void Write(const std::filesystem::path& path, std::span<const std::byte> bytes)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    void PublishScene(std::optional<AssetRef> acoustics) const
    {
        SmapContents scene;
        scene.Sidecars.Acoustics = std::move(acoustics);
        std::vector<std::byte> bytes;
        ASSERT_TRUE(WriteSmap(scene, EditorSceneSerializers(), bytes));
        Write(ScenePath(), bytes);
    }

    void PublishAcoustics(std::span<const std::byte> bytes) const { Write(AcousticsPath(), bytes); }

    [[nodiscard]] std::filesystem::path ScenePath() const { return Root / ".cooked/levels/hall.smap"; }
    [[nodiscard]] std::filesystem::path AcousticsPath() const { return Root / ".cooked/levels/hall/acoustics.sacoustic"; }

    // By a cook that read revision `cooked` of the level.
    [[nodiscard]] CookSession::Publication Published(std::optional<std::uint64_t> cooked = 0) const
    {
        return { .Scene = ScenePath(), .ContentRoot = Root, .ThisSession = cooked.has_value(), .AcousticsRevision = cooked };
    }

    const std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_published_hall_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
};
