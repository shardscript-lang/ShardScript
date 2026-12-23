#pragma once
#include <gmt/Containers.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace shard::interpreter
{
	/// <summary>
	/// Matches a normalized relative path against a glob pattern supporting '*', '?', and '**' segments.
	/// </summary>
	bool match_glob_path(std::string_view pattern, std::string_view relativePath);

	/// <summary>
	/// Expands include and exclude glob patterns relative to rootDir into a sorted, deduplicated file list.
	/// </summary>
	gmt::vector<std::filesystem::path> expand_project_globs(
		const std::filesystem::path& rootDir,
		const gmt::vector<gmt::string>& includes,
		const gmt::vector<gmt::string>& excludes);
}
