#pragma once

#include <cstddef>
#include <string_view>

namespace LogCategoryDetail
{
	template <typename T>
	constexpr std::string_view Signature()
	{
#if defined(_MSC_VER) && !defined(__clang__)
		return __FUNCSIG__;
#else
		return __PRETTY_FUNCTION__;
#endif
	}

	// What surrounds the type's name is the same for every type, so a known one measures it.
	inline constexpr std::string_view kProbeName = "double";
	inline constexpr std::size_t kPrefix = Signature<double>().find(kProbeName);
	inline constexpr std::size_t kSuffix = Signature<double>().size() - kPrefix - kProbeName.size();
	static_assert(kPrefix != std::string_view::npos);
}

// T's qualified name, from the last anonymous namespace inwards. The text lives
// in the module that asked, so keep a copy rather than the view.
template <typename T>
constexpr std::string_view LogCategoryOf()
{
	using namespace LogCategoryDetail;
	std::string_view name = Signature<T>();
	name.remove_prefix(kPrefix);
	name.remove_suffix(kSuffix);

	for (const std::string_view keyword : { "class ", "struct ", "enum ", "union " })
		if (name.starts_with(keyword))
			name.remove_prefix(keyword.size());

	for (const std::string_view anonymous :
	     { "{anonymous}::", "(anonymous namespace)::", "`anonymous-namespace'::" })
	{
		const std::size_t at = name.substr(0, name.find('<')).rfind(anonymous);
		if (at != std::string_view::npos)
			name.remove_prefix(at + anonymous.size());
	}
	return name;
}
