#include "GlobMatcher.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <system_error>

namespace shard::interpreter
{
	namespace
	{
		gmt::string normalize_slashes(std::string_view text)
		{
			gmt::string result(text);
			for (char& ch : result)
			{
				if (ch == '\\')
					ch = '/';
			}

			while (result.size() >= 2 && result[0] == '.' && result[1] == '/')
				result.erase(0, 2);

			while (!result.empty() && result.front() == '/')
				result.erase(0, 1);

			return result;
		}

		gmt::vector<std::string_view> split_segments(std::string_view path)
		{
			gmt::vector<std::string_view> segments;
			std::size_t start = 0;

			while (start <= path.size())
			{
				const std::size_t slash = path.find('/', start);
				const std::size_t end = (slash == std::string_view::npos) ? path.size() : slash;
				if (end > start)
					segments.push_back(path.substr(start, end - start));

				if (slash == std::string_view::npos)
					break;

				start = slash + 1;
			}

			return segments;
		}

		bool chars_equal(char a, char b)
		{
#if defined(_WIN32)
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
#else
			return a == b;
#endif
		}

		bool match_segment(std::string_view pattern, std::string_view text)
		{
			std::size_t pi = 0;
			std::size_t ti = 0;
			std::size_t starIdx = std::string_view::npos;
			std::size_t matchIdx = 0;

			while (ti < text.size())
			{
				if (pi < pattern.size() && (pattern[pi] == '?' || chars_equal(pattern[pi], text[ti])))
				{
					++pi;
					++ti;
				}
				else if (pi < pattern.size() && pattern[pi] == '*')
				{
					starIdx = pi++;
					matchIdx = ti;
				}
				else if (starIdx != std::string_view::npos)
				{
					pi = starIdx + 1;
					ti = ++matchIdx;
				}
				else
				{
					return false;
				}
			}

			while (pi < pattern.size() && pattern[pi] == '*')
				++pi;

			return pi == pattern.size();
		}

		bool match_segments(
			const gmt::vector<std::string_view>& patSegs,
			std::size_t pi,
			const gmt::vector<std::string_view>& pathSegs,
			std::size_t ti)
		{
			while (pi < patSegs.size())
			{
				if (patSegs[pi] == "**")
				{
					while (pi + 1 < patSegs.size() && patSegs[pi + 1] == "**")
						++pi;

					if (pi + 1 == patSegs.size())
						return true;

					for (std::size_t nextTi = ti; nextTi <= pathSegs.size(); ++nextTi)
					{
						if (match_segments(patSegs, pi + 1, pathSegs, nextTi))
							return true;
					}

					return false;
				}

				if (ti >= pathSegs.size() || !match_segment(patSegs[pi], pathSegs[ti]))
					return false;

				++pi;
				++ti;
			}

			return ti == pathSegs.size();
		}

		bool has_glob_wildcard(std::string_view pattern)
		{
			return pattern.find('*') != std::string_view::npos || pattern.find('?') != std::string_view::npos;
		}
	}

	bool match_glob_path(std::string_view pattern, std::string_view relativePath)
	{
		const gmt::string normPat = normalize_slashes(pattern);
		const gmt::string normPath = normalize_slashes(relativePath);

		const gmt::vector<std::string_view> patSegs = split_segments(normPat);
		const gmt::vector<std::string_view> pathSegs = split_segments(normPath);
		return match_segments(patSegs, 0, pathSegs, 0);
	}

	gmt::vector<std::filesystem::path> expand_project_globs(
		const std::filesystem::path& rootDir,
		const gmt::vector<gmt::string>& includes,
		const gmt::vector<gmt::string>& excludes)
	{
		gmt::vector<gmt::string> normalizedIncludes;
		normalizedIncludes.reserve(includes.size());
		for (const gmt::string& pat : includes)
			normalizedIncludes.push_back(normalize_slashes(pat));

		gmt::vector<gmt::string> normalizedExcludes;
		normalizedExcludes.reserve(excludes.size());
		for (const gmt::string& pat : excludes)
			normalizedExcludes.push_back(normalize_slashes(pat));

		std::set<std::filesystem::path> matched;

		auto is_excluded = [&](std::string_view relPath) -> bool
		{
			for (const gmt::string& ex : normalizedExcludes)
			{
				if (match_glob_path(ex, relPath))
					return true;
			}

			return false;
		};

		bool needsWalk = false;
		for (const gmt::string& inc : normalizedIncludes)
		{
			if (has_glob_wildcard(inc))
			{
				needsWalk = true;
				continue;
			}

			std::error_code ec;
			const std::filesystem::path direct = std::filesystem::weakly_canonical(rootDir / std::filesystem::path(inc), ec);
			if (!ec && std::filesystem::is_regular_file(direct, ec) && !is_excluded(inc))
				matched.insert(direct);
		}

		if (needsWalk)
		{
			std::error_code ec;
			std::filesystem::recursive_directory_iterator it(
				rootDir,
				std::filesystem::directory_options::skip_permission_denied,
				ec);
			const std::filesystem::recursive_directory_iterator end;

			while (!ec && it != end)
			{
				const std::filesystem::path entryPath = it->path();
				const gmt::string filename{ entryPath.filename().string() };

				if (it->is_directory(ec))
				{
					if (filename == ".git" || filename == "out" || filename == "build")
						it.disable_recursion_pending();

					it.increment(ec);
					continue;
				}

				if (it->is_regular_file(ec))
				{
					const std::filesystem::path rel = std::filesystem::relative(entryPath, rootDir, ec);
					if (!ec)
					{
						const gmt::string relStr = normalize_slashes(rel.generic_string());
						bool included = false;
						for (const gmt::string& inc : normalizedIncludes)
						{
							if (has_glob_wildcard(inc) && match_glob_path(inc, relStr))
							{
								included = true;
								break;
							}
						}

						if (included && !is_excluded(relStr))
						{
							const std::filesystem::path canonical = std::filesystem::weakly_canonical(entryPath, ec);
							matched.insert(ec ? entryPath : canonical);
						}
					}
				}

				it.increment(ec);
			}
		}

		return gmt::vector<std::filesystem::path>(matched.begin(), matched.end());
	}
}
