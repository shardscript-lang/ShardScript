#include "ProjectManifest.hpp"
#include "GlobMatcher.hpp"

#include "../utilities/glob.h"
#include "../utilities/whereami.h"

#include <gmt/Containers.hpp>
#include <gmt/Strings.hpp>

#include <nlohmann/json.hpp>
#include <toml.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace shard::interpreter
{
	namespace
	{
#if defined(_WIN32)
		constexpr std::string_view SharedLibExt = ".dll";
#else
		constexpr std::string_view SharedLibExt = ".so";
#endif

		std::filesystem::path normalize_path(const std::filesystem::path& path)
		{
			std::error_code ec;
			const std::filesystem::path resolved = std::filesystem::weakly_canonical(path, ec);
			return ec ? path.lexically_normal() : resolved;
		}

		bool read_string_array(const toml::table& table, std::string_view key, gmt::vector<gmt::string>& out, gmt::string& errorMessage)
		{
			const toml::node* node = table.get(key);
			if (node == nullptr)
				return true;

			const toml::array* arr = node->as_array();
			if (arr == nullptr)
			{
				errorMessage = "Expected '" + gmt::string(key) + "' to be an array of strings";
				return false;
			}

			out.clear();
			out.reserve(arr->size());
			for (const toml::node& item : *arr)
			{
				const std::optional<gmt::string> value = item.value<gmt::string>();
				if (!value.has_value())
				{
					errorMessage = "Expected every entry in '" + gmt::string(key) + "' to be a string";
					return false;
				}

				out.push_back(value.value());
			}

			return true;
		}

		void collect_system_libraries(gmt::vector<std::filesystem::path>& out, std::set<std::filesystem::path>& seen)
		{
			const std::filesystem::path systemDir = std::filesystem::path(whereami::executable_dir()) / "system";
			std::error_code ec;
			if (!std::filesystem::exists(systemDir, ec))
				return;

			gmt::vector<std::filesystem::path> found;
			for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(systemDir, ec))
			{
				if (ec || !entry.is_regular_file(ec))
					continue;

				if (entry.path().extension().string() != SharedLibExt)
					continue;

				found.push_back(normalize_path(entry.path()));
			}

			std::sort(found.begin(), found.end());
			for (const std::filesystem::path& path : found)
			{
				if (seen.insert(path).second)
					out.push_back(path);
			}
		}

		std::optional<std::filesystem::path> probe_library_path(const std::filesystem::path& rawPath, const std::filesystem::path& baseDir)
		{
			std::error_code ec;
			const std::filesystem::path candidate = rawPath.is_absolute() ? rawPath : (baseDir / rawPath);

			if (std::filesystem::is_regular_file(candidate, ec))
				return normalize_path(candidate);

			if (!candidate.has_extension())
			{
				std::filesystem::path withExt = candidate;
				withExt += SharedLibExt;
				
				if (std::filesystem::is_regular_file(withExt, ec))
					return normalize_path(withExt);

				const std::filesystem::path parent = candidate.parent_path();
				const gmt::string stem{ candidate.filename().string() };
				const std::filesystem::path withLibPrefix = parent / ("lib" + stem + gmt::string(SharedLibExt));
				
				if (std::filesystem::is_regular_file(withLibPrefix, ec))
					return normalize_path(withLibPrefix);
			}

			return std::nullopt;
		}

		bool append_resolved_libraries(
			const gmt::vector<gmt::string>& requested,
			const std::filesystem::path& baseDir,
			gmt::vector<std::filesystem::path>& out,
			std::set<std::filesystem::path>& seen,
			gmt::string& errorMessage)
		{
			for (const gmt::string& lib : requested)
			{
				const std::optional<std::filesystem::path> resolved = probe_library_path(std::filesystem::path(lib), baseDir);
				if (!resolved.has_value())
				{
					errorMessage = "Library not found: " + lib;
					return false;
				}

				if (seen.insert(resolved.value()).second)
					out.push_back(resolved.value());
			}

			return true;
		}

		bool expand_cli_source_targets(
			const gmt::vector<gmt::string>& targets,
			gmt::vector<std::filesystem::path>& out,
			gmt::string& errorMessage)
		{
			std::set<std::filesystem::path> seen;

			for (const gmt::string& target : targets)
			{
				bool globbed = false;
				glob::glob matcher(target.c_str());
				matcher.use_full_paths(true);

				while (matcher)
				{
					globbed = true;
					const std::filesystem::path path = normalize_path(std::filesystem::path(matcher.current_match().c_str()));
					if (seen.insert(path).second)
						out.push_back(path);

					matcher.next();
				}

				if (!globbed)
				{
					errorMessage = "Source file not found '" + target + "'";
					return false;
				}
			}

			return true;
		}

		bool read_env_table(const toml::table& envTbl, std::map<gmt::string, gmt::string>& out, gmt::string& errorMessage)
		{
			for (const auto& [key, node] : envTbl)
			{
				const gmt::string keyStr(key.str());
				if (keyStr.empty() || keyStr.find('=') != gmt::string::npos)
				{
					errorMessage = "Invalid environment variable name '[env]." + keyStr + "'";
					return false;
				}

				if (const auto strVal = node.value_exact<gmt::string>())
				{
					out[keyStr] = strVal.value();
				}
				else if (const auto boolVal = node.value_exact<bool>())
				{
					out[keyStr] = boolVal.value() ? "true" : "false";
				}
				else if (const auto intVal = node.value_exact<std::int64_t>())
				{
					out[keyStr] = std::to_string(intVal.value());
				}
				else if (const auto floatVal = node.value_exact<double>())
				{
					std::ostringstream oss;
					oss << floatVal.value();
					out[keyStr] = oss.str();
				}
				else
				{
					errorMessage = "Expected '[env]." + keyStr + "' to be a string, integer, boolean, or float";
					return false;
				}
			}

			return true;
		}

		std::optional<ResolvedProject> build_from_manifest(
			const ProjectManifest& manifest,
			const CliOptions& options,
			const gmt::vector<std::filesystem::path>* overrideSources,
			gmt::string& errorMessage)
		{
			ResolvedProject project;
			project.rootDir = manifest.rootDir;
			project.manifestPath = manifest.manifestPath;
			project.name = manifest.name;
			project.version = manifest.version;
			project.noStd = manifest.noStd || options.excludeStd;
			project.env = manifest.env;

			if (overrideSources != nullptr)
				project.sources = *overrideSources;
			else
				project.sources = expand_project_globs(manifest.rootDir, manifest.sources, manifest.exclude);

			std::set<std::filesystem::path> seenLibs;
			if (!project.noStd)
				collect_system_libraries(project.libraries, seenLibs);

			if (!append_resolved_libraries(manifest.libraries, manifest.rootDir, project.libraries, seenLibs, errorMessage))
				return std::nullopt;

			if (!append_resolved_libraries(options.libraries, std::filesystem::current_path(), project.libraries, seenLibs, errorMessage))
				return std::nullopt;

			return project;
		}
	}

	std::optional<std::filesystem::path> find_manifest_upwards(const std::filesystem::path& startDir)
	{
		std::error_code ec;
		std::filesystem::path current = normalize_path(startDir);
		if (std::filesystem::is_regular_file(current, ec))
			current = current.parent_path();

		while (!current.empty())
		{
			const std::filesystem::path candidate = current / ManifestFileName;
			if (std::filesystem::is_regular_file(candidate, ec))
				return normalize_path(candidate);

			const std::filesystem::path parent = current.parent_path();
			if (parent == current)
				break;

			current = parent;
		}

		return std::nullopt;
	}

	std::optional<ProjectManifest> load_manifest(const std::filesystem::path& manifestFile, gmt::string& errorMessage)
	{
		std::error_code ec;
		std::filesystem::path resolvedFile = manifestFile;
		if (std::filesystem::is_directory(resolvedFile, ec))
			resolvedFile /= ManifestFileName;

		if (!std::filesystem::is_regular_file(resolvedFile, ec))
		{
			errorMessage = "Manifest not found: " + resolvedFile.string();
			return std::nullopt;
		}

		resolvedFile = normalize_path(resolvedFile);

		toml::table tbl;
		try
		{
			tbl = toml::parse_file(resolvedFile.string());
		}
		catch (const toml::parse_error& err)
		{
			errorMessage = gmt::format("Failed to parse '{}': {}", resolvedFile.string(), err.description());
			return std::nullopt;
		}

		ProjectManifest manifest;
		manifest.manifestPath = resolvedFile;
		manifest.rootDir = resolvedFile.parent_path();
		manifest.name = manifest.rootDir.filename().string();
		manifest.version = "0.0.0";
		manifest.sources = { "**/*.shard" };

		if (const toml::table* projectTbl = tbl["project"].as_table())
		{
			if (const auto name = (*projectTbl)["name"].value<gmt::string>())
				manifest.name = name.value();

			if (const auto version = (*projectTbl)["version"].value<gmt::string>())
				manifest.version = version.value();
		}

		if (const toml::table* buildTbl = tbl["build"].as_table())
		{
			if (!read_string_array(*buildTbl, "sources", manifest.sources, errorMessage))
				return std::nullopt;

			if (!read_string_array(*buildTbl, "exclude", manifest.exclude, errorMessage))
				return std::nullopt;

			if (!read_string_array(*buildTbl, "libraries", manifest.libraries, errorMessage))
				return std::nullopt;

			if (const auto noStd = (*buildTbl)["no_std"].value<bool>())
				manifest.noStd = noStd.value();
		}

		if (const toml::node* envNode = tbl.get("env"))
		{
			const toml::table* envTbl = envNode->as_table();
			if (envTbl == nullptr)
			{
				errorMessage = "Expected '[env]' to be a table";
				return std::nullopt;
			}

			if (!read_env_table(*envTbl, manifest.env, errorMessage))
				return std::nullopt;
		}

		return manifest;
	}

	std::optional<ResolvedProject> resolve_project(
		const CliOptions& options,
		bool allowLooseDirectory,
		bool autoDiscoverFromFile,
		gmt::string& errorMessage)
	{
		std::error_code ec;

		// 1. Explicit --manifest path
		if (!options.manifestPath.empty())
		{
			const auto manifestOpt = load_manifest(std::filesystem::path(options.manifestPath), errorMessage);
			if (!manifestOpt.has_value())
				return std::nullopt;

			if (!options.targets.empty())
			{
				gmt::vector<std::filesystem::path> explicitSources;
				if (!expand_cli_source_targets(options.targets, explicitSources, errorMessage))
					return std::nullopt;

				return build_from_manifest(manifestOpt.value(), options, &explicitSources, errorMessage);
			}

			return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
		}

		// 2. No positional targets: discover shard.toml walking up from current directory
		if (options.targets.empty())
		{
			const auto found = find_manifest_upwards(std::filesystem::current_path());
			if (!found.has_value())
			{
				errorMessage = "No shard.toml found in current or parent directories, and no source files were specified";
				return std::nullopt;
			}

			const auto manifestOpt = load_manifest(found.value(), errorMessage);
			if (!manifestOpt.has_value())
				return std::nullopt;

			return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
		}

		// 3. Single target pointing to a manifest file or a directory
		if (options.targets.size() == 1)
		{
			const std::filesystem::path singleTarget(options.targets[0]);

			if (singleTarget.extension() == ".toml")
			{
				const auto manifestOpt = load_manifest(singleTarget, errorMessage);
				if (!manifestOpt.has_value())
					return std::nullopt;

				return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
			}

			if (std::filesystem::is_directory(singleTarget, ec))
			{
				const std::filesystem::path dirPath = normalize_path(singleTarget);
				const std::filesystem::path directManifest = dirPath / ManifestFileName;

				if (std::filesystem::is_regular_file(directManifest, ec))
				{
					const auto manifestOpt = load_manifest(directManifest, errorMessage);
					if (!manifestOpt.has_value())
						return std::nullopt;

					return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
				}

				if (allowLooseDirectory)
				{
					if (const auto upward = find_manifest_upwards(dirPath))
					{
						const auto manifestOpt = load_manifest(upward.value(), errorMessage);
						if (!manifestOpt.has_value())
							return std::nullopt;

						return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
					}

					ResolvedProject loose;
					loose.rootDir = dirPath;
					loose.name = dirPath.filename().string();
					loose.version = "0.0.0";
					loose.noStd = options.excludeStd;
					loose.sources = expand_project_globs(dirPath, { "**/*.shard" }, {});

					std::set<std::filesystem::path> seenLibs;
					if (!loose.noStd)
						collect_system_libraries(loose.libraries, seenLibs);

					if (!append_resolved_libraries(options.libraries, std::filesystem::current_path(), loose.libraries, seenLibs, errorMessage))
						return std::nullopt;

					return loose;
				}

				errorMessage = "No shard.toml found in '" + dirPath.string() + "'";
				return std::nullopt;
			}

			// For tooling ('metadata path/to/file.shard'), resolve the enclosing project if one exists
			if (autoDiscoverFromFile && std::filesystem::is_regular_file(singleTarget, ec))
			{
				const std::filesystem::path filePath = normalize_path(singleTarget);
				if (const auto upward = find_manifest_upwards(filePath.parent_path()))
				{
					const auto manifestOpt = load_manifest(upward.value(), errorMessage);
					if (!manifestOpt.has_value())
						return std::nullopt;

					return build_from_manifest(manifestOpt.value(), options, nullptr, errorMessage);
				}
			}
		}

		// 4. Explicit source files / globs (zero-config script mode)
		ResolvedProject adhoc;
		adhoc.rootDir = normalize_path(std::filesystem::current_path());
		adhoc.noStd = options.excludeStd;

		if (!expand_cli_source_targets(options.targets, adhoc.sources, errorMessage))
			return std::nullopt;

		if (adhoc.sources.size() == 1)
			adhoc.rootDir = adhoc.sources[0].parent_path();

		std::set<std::filesystem::path> seenLibs;
		if (!adhoc.noStd)
			collect_system_libraries(adhoc.libraries, seenLibs);

		if (!append_resolved_libraries(options.libraries, std::filesystem::current_path(), adhoc.libraries, seenLibs, errorMessage))
			return std::nullopt;

		return adhoc;
	}

	std::optional<ResolvedProject> resolve_repl_project(
		const CliOptions& options,
		gmt::string& errorMessage)
	{
		std::optional<ProjectManifest> manifest;

		if (!options.manifestPath.empty())
		{
			manifest = load_manifest(std::filesystem::path(options.manifestPath), errorMessage);
			if (!manifest.has_value())
				return std::nullopt;
		}
		else if (const auto found = find_manifest_upwards(std::filesystem::current_path()))
		{
			// Opportunistically inherit manifest libraries and env when starting REPL inside a project
			gmt::string ignoredError;
			manifest = load_manifest(found.value(), ignoredError);
		}

		ResolvedProject project;
		project.rootDir = manifest.has_value() ? manifest->rootDir : normalize_path(std::filesystem::current_path());
		project.noStd = options.excludeStd || (manifest.has_value() && manifest->noStd);

		if (manifest.has_value())
		{
			project.manifestPath = manifest->manifestPath;
			project.name = manifest->name;
			project.version = manifest->version;
			project.env = manifest->env;
		}

		std::set<std::filesystem::path> seen;
		if (!project.noStd)
			collect_system_libraries(project.libraries, seen);

		if (manifest.has_value())
		{
			if (!append_resolved_libraries(manifest->libraries, manifest->rootDir, project.libraries, seen, errorMessage))
				return std::nullopt;
		}

		if (!append_resolved_libraries(options.libraries, std::filesystem::current_path(), project.libraries, seen, errorMessage))
			return std::nullopt;

		return project;
	}

	bool apply_project_env(
		const std::map<gmt::string, gmt::string>& env,
		gmt::string& errorMessage)
	{
		for (const auto& [key, value] : env)
		{
#if defined(_WIN32)
			if (_putenv_s(key.c_str(), value.c_str()) != 0)
#else
			if (setenv(key.c_str(), value.c_str(), 1) != 0)
#endif
			{
				errorMessage = "Failed to set environment variable '" + key + "'";
				return false;
			}
		}

		return true;
	}

	gmt::string serialize_project_metadata_json(const ResolvedProject& project)
	{
		nlohmann::json payload;
		payload["schema_version"] = 1;
		payload["root"] = project.rootDir.generic_string();

		if (project.manifestPath.has_value())
			payload["manifest"] = project.manifestPath->generic_string();
		else
			payload["manifest"] = nullptr;

		if (!project.name.empty())
			payload["name"] = project.name;

		if (!project.version.empty())
			payload["version"] = project.version;

		payload["no_std"] = project.noStd;

		nlohmann::json sources = nlohmann::json::array();
		for (const std::filesystem::path& file : project.sources)
			sources.push_back(file.generic_string());

		nlohmann::json libraries = nlohmann::json::array();
		for (const std::filesystem::path& lib : project.libraries)
			libraries.push_back(lib.generic_string());

		payload["sources"] = std::move(sources);
		payload["libraries"] = std::move(libraries);

		nlohmann::json env = nlohmann::json::object();
		for (const auto& [key, value] : project.env)
			env[std::string{ key }] = value;

		payload["env"] = std::move(env);

		return gmt::string{ payload.dump(2) };
	}

	bool init_project_scaffold(
		const std::filesystem::path& targetDir,
		std::string_view explicitName,
		gmt::string& errorMessage)
	{
		std::error_code ec;
		const std::filesystem::path dir = targetDir.empty() ? std::filesystem::current_path() : targetDir;

		if (!std::filesystem::exists(dir, ec))
		{
			if (!std::filesystem::create_directories(dir, ec))
			{
				errorMessage = "Failed to create directory '" + dir.string() + "'";
				return false;
			}
		}

		const std::filesystem::path resolvedDir = normalize_path(dir);
		const std::filesystem::path manifestPath = resolvedDir / ManifestFileName;

		if (std::filesystem::exists(manifestPath, ec))
		{
			errorMessage = "Manifest already exists at '" + manifestPath.string() + "'";
			return false;
		}

		gmt::string projectName(explicitName);
		if (projectName.empty())
			projectName = resolvedDir.filename().string();

		if (projectName.empty())
			projectName = "shard-project";

		std::ofstream manifestOut(manifestPath, std::ios::binary);
		if (!manifestOut)
		{
			errorMessage = "Failed to write '" + manifestPath.string() + "'";
			return false;
		}

		manifestOut
			<< "[project]\n"
			<< "name = \"" << projectName << "\"\n"
			<< "version = \"0.1.0\"\n"
			<< "\n"
			<< "[build]\n"
			<< "sources = [\"src/**/*.shard\"]\n"
			<< "exclude = []\n"
			<< "libraries = []\n"
			<< "no_std = false\n"
			<< "\n"
			<< "[env]\n";

		if (!manifestOut.good())
		{
			errorMessage = "Failed while writing '" + manifestPath.string() + "'";
			return false;
		}

		const std::filesystem::path srcDir = resolvedDir / "src";
		const gmt::vector<std::filesystem::path> existingShards = expand_project_globs(resolvedDir, { "**/*.shard" }, {});

		if (existingShards.empty() && !std::filesystem::exists(srcDir, ec))
		{
			std::filesystem::create_directories(srcDir, ec);
			std::ofstream mainOut(srcDir / "main.shard", std::ios::binary);
			if (mainOut)
			{
				mainOut
					<< "using stdio;\n"
					<< "\n"
					<< "namespace App;\n"
					<< "\n"
					<< "struct Program\n"
					<< "{\n"
					<< "\tpublic static func void Main()\n"
					<< "\t{\n"
					<< "\t\tprintln(\"Hello, ShardScript!\");\n"
					<< "\t}\n"
					<< "}\n";
			}
		}

		return true;
	}
}
