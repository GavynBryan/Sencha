#include <assets/cook/SourceRoots.h>

#include <assets/runtime/EngineContentRoot.h>

#include <system_error>

SourceRoots::SourceRoots(const std::filesystem::path& assetsRoot)
    : Own(assetsRoot.lexically_normal())
{
    const std::filesystem::path engine = EngineContentRoot();
    std::error_code ec;
    if (!engine.empty() && !std::filesystem::equivalent(engine, assetsRoot, ec))
        Engine = engine.lexically_normal();
}

std::filesystem::path SourceRoots::Find(std::string_view relPath) const
{
    if (relPath.empty())
        return {};
    for (const std::filesystem::path* root : { &Own, &Engine })
    {
        if (root->empty())
            continue;
        const std::filesystem::path full = (*root / std::filesystem::path(relPath)).lexically_normal();
        if (full.generic_string().rfind(root->generic_string(), 0) != 0)
            return {};
        std::error_code ec;
        if (std::filesystem::is_regular_file(full, ec))
            return full;
    }
    return {};
}
