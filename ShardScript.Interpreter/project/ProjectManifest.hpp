#pragma once
#include "../cli/CliOptions.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace shard::interpreter
{
	inline constexpr const char* ManifestFileName = "shard.toml";

	// ---- manifest model ----

	struct ProjectManifest
	{
		std::filesystem::path manifestPath;
		std::filesystem::path rootDir;

		gmt::string name;
		gmt::string version;

		gmt::vector<gmt::string> sources;
		gmt::vector<gmt::string> exclude;
		gmt::vector<gmt::string> libraries;
		std::map<gmt::string, gmt::string> env;
		bool noStd = false;
	};

	struct ResolvedProject
	{
		std::filesystem::path rootDir;
		std::optional<std::filesystem::path> manifestPath;

		gmt::string name;
		gmt::string version;
		bool noStd = false;

		gmt::vector<std::filesystem::path> sources;
		gmt::vector<std::filesystem::path> libraries;
		std::map<gmt::string, gmt::string> env;
	};

	// ---- discovery and loading ----

	std::optional<std::filesystem::path> find_manifest_upwards(const std::filesystem::path& startDir);

	std::optional<ProjectManifest> load_manifest(
		const std::filesystem::path& manifestFile,
		gmt::string& errorMessage);

	/// <summary>
	/// Resolves source files and native libraries from CLI options and optional shard.toml manifests.
	/// </summary>
	std::optional<ResolvedProject> resolve_project(
		const CliOptions& options,
		bool allowLooseDirectory,
		bool autoDiscoverFromFile,
		gmt::string& errorMessage);

	/// <summary>
	/// Resolves native libraries and environment variables for the interactive REPL, honoring --manifest or a nearby shard.toml if present.
	/// </summary>
	std::optional<ResolvedProject> resolve_repl_project(
		const CliOptions& options,
		gmt::string& errorMessage);

	/// <summary>
	/// Applies the [env] variables from a resolved project into the current process environment.
	/// </summary>
	bool apply_project_env(
		const std::map<gmt::string, gmt::string>& env,
		gmt::string& errorMessage);

	// ---- tooling helpers ----

	gmt::string serialize_project_metadata_json(const ResolvedProject& project);

	bool init_project_scaffold(
		const std::filesystem::path& targetDir,
		std::string_view explicitName,
		gmt::string& errorMessage);
}
