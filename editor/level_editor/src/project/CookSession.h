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

class ConsoleRegistry;
class EditorDocument;
class LoggingProvider;
class WorldDocument;
struct ProjectDescriptor;
struct RuntimeAssets;

enum class CookOutcome : std::uint8_t
{
    Cooked,
    Failed,
    Cancelled,
};

// Saved sources one cook brings up to date: the scenes, then the level or the
// world. A scene the world holds is left to the world's own cook, and one that is
// only ever extended or included has nothing to cook.
struct CookList
{
    std::vector<std::string> Scenes = {}; // asset paths
    std::string Level = {};               // an asset path, or none
    std::filesystem::path World = {};     // a .sworld, or none
};

// Owns the editor's one active cook: a run of units (documents or a world), each
// collected on the owner thread once the one before it has published, cooked
// through AsyncTaskQueue and published at the completion phase.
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
        std::string ProfileId;
        std::vector<std::string> ReusedSteps;
        bool CacheHit = false;
    };

    // A unit of a run that did not cook, and the cook's own reason.
    struct Failure
    {
        std::string Unit; // a scene's content-relative path, or a world's name
        std::string Reason;
    };

    struct Status
    {
        bool Active = false;
        bool Cancelling = false;
        std::string ProfileName;
        std::string UnitName; // what is being cooked, in a run of several
        std::uint32_t UnitNumber = 0;
        std::uint32_t UnitCount = 0;
        std::string StepName;
        std::uint32_t CompletedSteps = 0;
        std::uint32_t TotalSteps = 0;
        std::string LastError; // the last run's first failure
    };

    // Told once how a run ended, on the owner thread; Failures() says what
    // failed. Not told when the session goes first.
    using Finished = std::function<void(CookOutcome)>;

    CookSession(LoggingProvider& logging, ConsoleRegistry& console, AsyncTaskQueue& tasks,
                WorldDocument& world, ProjectDescriptor* project, RuntimeAssets* assets);
    ~CookSession();

    // The document or world being edited, saved first.
    [[nodiscard]] bool Start(const CookProfile& profile,
                             bool forceRebuild = false,
                             std::string levelName = {});
    [[nodiscard]] bool StartById(std::string_view profileId,
                                 bool forceRebuild = false,
                                 std::string levelName = {});
    // `list`, as it is on disk; whatever is up to date is found so by its
    // fingerprint. A unit that fails does not stop the run. `finished` may be
    // told before this returns; false, with LastError set and `finished` never
    // told, when the run could not start.
    [[nodiscard]] bool StartList(const CookList& list, std::string_view profileId, Finished finished);
    void Cancel();
    void RecookDependents(std::span<const std::string> savedSources);

    [[nodiscard]] std::vector<CookProfile> AvailableProfiles() const;
    void RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner);

    [[nodiscard]] bool IsActive() const;
    [[nodiscard]] Status GetStatus() const;
    // Every unit of the last run that failed, in the order they ran.
    [[nodiscard]] std::span<const Failure> Failures() const;
    [[nodiscard]] const Record* LastRecord() const;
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
        // EditorDocument::Revision of the focus document as the published acoustics were made from it.
        // Nothing when that was another session, or the document was not open then.
        std::optional<std::uint64_t> AcousticsRevision;

        friend bool operator==(const Publication&, const Publication&) = default;
    };
    // Looked up again only when the focus or the publication serial moves.
    [[nodiscard]] const std::optional<Publication>& FocusPublication();

    // Runs before a cook reads the disk; false stops the cook with `error`.
    void SetSaveGate(std::function<bool(std::string& error)> gate) { SaveGate = std::move(gate); }
    // Runs the save gate, for a caller about to read the disk before it cooks.
    [[nodiscard]] bool SaveSources(std::string& error);

    // Shown every scene a cook is about to collect, on the owner thread.
    void SetSceneObserver(std::function<void(const EditorDocument&)> observer) { SceneObserver = std::move(observer); }

private:
    struct SharedState;
    // What a worker hands back: run on the owner thread, it publishes the result
    // and returns why it could not, or nothing.
    using Publish = std::function<std::string(SharedState&)>;
    using Work = std::function<Publish()>;
    struct Unit
    {
        std::string Name;
        // Empty with no `error` when there is nothing here to cook on its own.
        std::function<Work(const DocumentCookOptions& options, std::string& error)> Collect;
    };

    [[nodiscard]] bool Run(const CookProfile& profile, bool forceRebuild, std::vector<Unit> units, Finished finished);
    [[nodiscard]] bool CanStart();
    [[nodiscard]] bool Refuse(std::string error);
    [[nodiscard]] std::optional<CookProfile> FindProfile(std::string_view profileId) const;
    void CollectNext();
    void Fail(const std::string& unit, std::string reason);
    void ListContentRoots();
    [[nodiscard]] Work CollectScene(const EditorDocument& document, std::string levelName, std::string sourceRel,
                                    const DocumentCookOptions& options, std::string& error);
    [[nodiscard]] Work CollectWorld(WorldDocument& world, const DocumentCookOptions& options, std::string& error);
    [[nodiscard]] Unit SceneUnit(std::string_view assetPath, bool skipAbstract);
    // Cooks the world open when it is `file` with nothing unsaved, and otherwise
    // `read`, or the file read when the unit runs.
    [[nodiscard]] Unit WorldUnit(std::filesystem::path file, std::shared_ptr<WorldDocument> read);
    [[nodiscard]] std::vector<Unit> ListUnits(const CookList& list, std::shared_ptr<WorldDocument> read);
    [[nodiscard]] bool HoldsSavedWorld(const std::filesystem::path& file) const;
    [[nodiscard]] std::shared_ptr<WorldDocument> ReadWorld(const std::filesystem::path& file, std::string& error);
    [[nodiscard]] double CellSize() const;

    std::function<bool(std::string& error)> SaveGate;
    std::function<void(const EditorDocument&)> SceneObserver;

    LoggingProvider& Logging;
    ConsoleRegistry& Console;
    AsyncTaskQueue& Tasks;
    WorldDocument& World_;
    ProjectDescriptor* Project_ = nullptr;
    RuntimeAssets* Assets_ = nullptr;
    std::shared_ptr<SharedState> State;
    AsyncTaskHandle Task;

    std::optional<Publication> FocusPublished;
    std::string FocusPublishedKey; // the focus and serial it was found for
};
