#include <core/assets/LooseFile.h>

#include <core/assets/AssetRegistry.h>
#include <core/io/FileBytes.h>

#include <utility>

namespace
{
    class LooseFileContent final : public IAssetContent
    {
    public:
        explicit LooseFileContent(std::filesystem::path file)
            : File(std::move(file))
        {
        }

        [[nodiscard]] bool Read(std::vector<std::byte>& out) const override { return ReadFileBytes(File, out); }

        const std::filesystem::path File;
    };
}

std::shared_ptr<const IAssetContent> LooseFile(std::filesystem::path file)
{
    return std::make_shared<LooseFileContent>(std::move(file));
}

std::filesystem::path LooseFileOf(const AssetRecord& record)
{
    const auto* loose = dynamic_cast<const LooseFileContent*>(record.Content.get());
    return loose != nullptr ? loose->File : std::filesystem::path{};
}
