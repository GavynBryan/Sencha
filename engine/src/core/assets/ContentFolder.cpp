#include <core/assets/ContentFolder.h>

bool IsHiddenContentFolder(const std::filesystem::path& folder)
{
    return folder.filename().string().starts_with('.');
}

std::error_code VisitContentFiles(const std::filesystem::path& root,
                                  const std::function<void(const std::filesystem::path&)>& visit)
{
    std::error_code walk;
    // A failed step leaves the iterator at the end, so the error is read after the loop.
    for (std::filesystem::recursive_directory_iterator it(root, walk), end; it != end; it.increment(walk))
    {
        std::error_code ec;
        if (it->is_regular_file(ec))
            visit(it->path());
        else if (IsHiddenContentFolder(it->path()))
            it.disable_recursion_pending();
    }
    return walk;
}
