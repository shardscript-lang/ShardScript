#pragma once

#include <gmt/Containers.hpp>

#include <string>
#include <vector>

namespace shard::interpreter
{
	// ---- command kinds ----

	enum class CommandKind
	{
		None,
		Run,
		Check,
		Disasm,
		Repl,
		Metadata,
		Init,
		Help,
		Version
	};

	// ---- parsed options ----

	struct CliOptions
	{
		CommandKind command = CommandKind::None;
		CommandKind helpTarget = CommandKind::None;

		bool excludeStd = false;
		bool stats = false;
		bool gcStress = false;

		gmt::string manifestPath;
		gmt::string initName;
		gmt::vector<gmt::string> libraries;
		gmt::vector<gmt::string> targets;
		gmt::vector<gmt::string> scriptArgs;
	};

	struct CliParseResult
	{
		bool ok = true;
		CliOptions options;
	};

	// ---- entry points ----

	CliParseResult parse_cli(int argc, char* argv[]);
	void print_cli_help(CommandKind target);
	void print_cli_version();
}
