#pragma once

#include "document/DocumentCook.h"

#include <jobs/AsyncTaskQueue.h>
#include <project/CookProfile.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Engine;
class WorldDocument;
class ConsoleRegistry;
struct ProjectDescriptor;
struct RuntimeAssets;

// Owns the editor's one active cook transaction. Input collection happens on
// the owner thread; the immutable backend input runs through AsyncTaskQueue and
// publishes its result at the engine completion phase.
class CookSession
{
public:
    struct Record
    {
        std::filesystem::path CookedScenePath;
        std::filesystem::path ContentRoot; // the assets root the cook read and wrote under
        std::uint64_t ContentHash = 0;
        std::uint64_t Serial = 0;
        std::uint32_t ProbeVolumeCount = 0;
        std::uint32_t ProbeCount = 0;
        std::string Map;
        std::string ProfileId;
        std::vector<std::string> ReusedSteps;
        bool CacheHit = false;
    };

    struct Status
    {
        bool Active = false;
        bool Cancelling = false;
        std::string ProfileName;
        std::string StepName;
        std::uint32_t CompletedSteps = 0;
        std::uint32_t TotalSteps = 0;
        std::string LastError;
    };

    CookSession(Engine& engine, WorldDocument& world,
                ProjectDescriptor* project, RuntimeAssets* assets);
    ~CookSession();

    [[nodiscard]] bool Start(const CookProfile& profile,
                             bool forceRebuild = false,
                             std::string levelName = {});
    [[nodiscard]] bool StartById(std::string_view profileId,
                                 bool forceRebuild = false,
                                 std::string levelName = {});
    void Cancel();
    void RecookDependents(std::span<const std::string> savedSources);

    [[nodiscard]] std::vector<CookProfile> AvailableProfiles() const;
    void RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner);

    [[nodiscard]] bool IsActive() const;
    [[nodiscard]] Status GetStatus() const;
    [[nodiscard]] const Record* LastRecord() const;
    [[nodiscard]] const std::string& LastCookedWorld() const;
    [[nodiscard]] const std::string& LastCookedZone() const;
    [[nodiscard]] std::uint64_t PublicationSerial() const;

    // The cook the compiled view shows for the focus document: the scene its
    // last cook published, found on disk, so a cook from an earlier session
    // shows as well. A level cook publishes .cooked/<dir>/<name>.smap; a world
    // cook names each zone's scene in the cooked world manifest. ThisSession:
    // a cook since the editor started published it, so it is the document as
    // saved for that cook; otherwise it may predate the last edits.
    struct Publication
    {
        std::filesystem::path Scene;
        std::filesystem::path ContentRoot;
        bool ThisSession = false;

        friend bool operator==(const Publication&, const Publication&) = default;
    };
    // Looked up again only when the focus or the publication serial moves.
    [[nodiscard]] const std::optional<Publication>& FocusPublication();

    // Runs before a cook reads the disk; false stops the cook with `error`.
    void SetSaveGate(std::function<bool(std::string& error)> gate) { SaveGate = std::move(gate); }

private:
    std::function<bool(std::string& error)> SaveGate;
    struct SharedState;

    Engine& Engine_;
    WorldDocument& World_;
    ProjectDescriptor* Project_ = nullptr;
    RuntimeAssets* Assets_ = nullptr;
    std::shared_ptr<SharedState> State;
    AsyncTaskHandle Task;

    std::optional<Publication> FocusPublished;
    std::string FocusPublishedKey; // the focus and serial it was found for
};
