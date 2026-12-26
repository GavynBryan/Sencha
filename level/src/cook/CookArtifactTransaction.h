#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Stages a set of cooked files under the assets root and replaces their active
// paths as one rollback-capable commit: in the order they were staged, then the
// withdrawals. A failed commit leaves its staging folder, which holds the backups,
// for ClearAndHoldCookedFolders.
class CookArtifactTransaction
{
public:
    CookArtifactTransaction(const std::filesystem::path& assetsRoot,
                            std::string_view target);
    ~CookArtifactTransaction();

    CookArtifactTransaction(const CookArtifactTransaction&) = delete;
    CookArtifactTransaction& operator=(const CookArtifactTransaction&) = delete;

    [[nodiscard]] const std::filesystem::path& StagingRoot() const { return Staging; }

    // Returns the staging path corresponding to an active path and registers it
    // for replacement. Repeated calls for the same active path return one path.
    [[nodiscard]] std::filesystem::path Stage(const std::filesystem::path& activePath);

    // Stages `bytes` as what the active path holds after the commit.
    [[nodiscard]] bool Write(const std::filesystem::path& activePath, std::span<const std::byte> bytes);
    // Stages a copy of `source` there.
    [[nodiscard]] bool Copy(const std::filesystem::path& source, const std::filesystem::path& activePath,
                            std::string* error = nullptr);

    // Copies an existing active file into staging before a writer updates it.
    // A missing source succeeds and leaves the staged path absent.
    [[nodiscard]] bool Seed(const std::filesystem::path& activePath,
                            std::string* error = nullptr);

    // Removes an active file on successful commit without discarding the
    // rollback copy until the entire transaction has completed.
    void Withdraw(const std::filesystem::path& activePath);

    [[nodiscard]] bool Commit(std::string* error = nullptr);
    void Discard();

private:
    struct Entry
    {
        std::filesystem::path Active;
        std::filesystem::path Staged;
        std::filesystem::path Backup;
        bool Withdrawn = false;
        bool HadActive = false;
        bool Installed = false;
    };

    [[nodiscard]] Entry* Find(const std::filesystem::path& activePath);
    void RollBack();

    std::filesystem::path Root;
    std::filesystem::path Staging;
    std::vector<Entry> Entries;
    bool Finished = false;
};

