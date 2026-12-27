#include <core/io/FilesByAge.h>

#include <algorithm>
#include <system_error>
#include <tuple>

namespace fs = std::filesystem;

std::vector<fs::path> FilesNewestFirst(const fs::path& folder, const std::function<bool(const fs::path&)>& isWanted)
{
	std::vector<std::tuple<fs::file_time_type, fs::path>> found;
	std::error_code failure;
	for (fs::directory_iterator entry(folder, failure), end; !failure && entry != end; entry.increment(failure))
	{
		std::error_code unreadable;
		if (entry->is_regular_file(unreadable) && isWanted(entry->path()))
			found.emplace_back(entry->last_write_time(unreadable), entry->path());
	}
	std::ranges::sort(found, std::ranges::greater{});
	std::vector<fs::path> files;
	for (auto& [written, file] : found)
		files.push_back(std::move(file));
	return files;
}
