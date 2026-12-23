#include "CliOptions.hpp"

#include <shard/Definitions.hpp>

#include "../utilities/flag.h"
#include "../utilities/whereami.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string_view>

namespace shard::interpreter
{
	namespace
	{
		class FlagContextGuard
		{
			void* m_ctx = nullptr;

		public:
			explicit FlagContextGuard(const char* name) :
				m_ctx(flag_c_new(name))
			{
			}

			~FlagContextGuard()
			{
				if (m_ctx != nullptr)
					flag_c_free(m_ctx);
			}

			FlagContextGuard(const FlagContextGuard&) = delete;
			FlagContextGuard& operator=(const FlagContextGuard&) = delete;

			void* get() const
			{
				return m_ctx;
			}
		};

		struct FlagListGuard
		{
			Flag_List_Mut list{};

			~FlagListGuard()
			{
				std::free(list.items);
			}

			void append_to(gmt::vector<gmt::string>& out) const
			{
				out.reserve(out.size() + list.count);
				for (std::size_t i = 0; i < list.count; ++i)
					out.emplace_back(list.items[i]);
			}
		};

		struct CommonFlags
		{
			bool help = false;
			bool excludeStd = false;
			char* manifest = nullptr;
			FlagListGuard libraries;
		};

		void register_common_flags(void* ctx, CommonFlags& common)
		{
			flag_c_bool_var(ctx, &common.help, "help", false, "Show help for this command");
			flag_c_set_short_name_by_name(ctx, "help", "h");

			flag_c_bool_var(ctx, &common.excludeStd, "no-std", false, "Prevent loading standard libraries from the system directory");
			flag_c_bool_var(ctx, &common.excludeStd, "exclude-std", false, "Prevent loading standard libraries from the system directory");

			flag_c_str_var(ctx, &common.manifest, "manifest", "", "Path to a shard.toml project manifest");
			flag_c_set_short_name_by_name(ctx, "manifest", "m");

			flag_c_list_mut_var(ctx, &common.libraries.list, "library", "Load a native ShardScript library (can be repeated)");
			flag_c_set_short_name_by_name(ctx, "library", "l");
		}

		void apply_common_flags(const CommonFlags& common, CliOptions& options)
		{
			options.excludeStd = common.excludeStd;
			if (common.manifest != nullptr && common.manifest[0] != '\0')
				options.manifestPath = common.manifest;

			common.libraries.append_to(options.libraries);
		}

		bool parse_interleaved(void* ctx, int argc, char** argv, gmt::vector<gmt::string>& positionals)
		{
			int curArgc = argc;
			char** curArgv = argv;

			while (curArgc > 0)
			{
				if (!flag_c_parse(ctx, curArgc, curArgv))
					return false;

				curArgc = flag_c_rest_argc(ctx);
				curArgv = flag_c_rest_argv(ctx);
				if (curArgc <= 0)
					break;

				positionals.emplace_back(curArgv[0]);
				++curArgv;
				--curArgc;
			}

			return true;
		}

		CommandKind parse_subcommand_name(std::string_view token)
		{
			if (token == "run")
				return CommandKind::Run;
			
			if (token == "check" || token == "lint")
				return CommandKind::Check;
			
			if (token == "disasm")
				return CommandKind::Disasm;
			
			if (token == "repl")
				return CommandKind::Repl;
			
			if (token == "metadata")
				return CommandKind::Metadata;
			
			if (token == "init")
				return CommandKind::Init;
			
			if (token == "help")
				return CommandKind::Help;
			
			if (token == "version")
				return CommandKind::Version;

			return CommandKind::None;
		}

		void print_subcommand_options(CommandKind target)
		{
			FlagContextGuard ctx("shard");
			CommonFlags common;
			bool showVersion = false;
			bool showDecompiled = false;
			bool lintOnly = false;
			bool interactive = false;
			bool stats = false;
			bool gcStress = false;

			switch (target)
			{
				case CommandKind::Run:
				{
					register_common_flags(ctx.get(), common);
					flag_c_bool_var(ctx.get(), &showDecompiled, "decompiled", false, "Print bytecode instead of running");
					flag_c_set_short_name_by_name(ctx.get(), "decompiled", "d");
					flag_c_bool_var(ctx.get(), &stats, "stats", false, "Print memory subsystem counters after execution");
					flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");
					break;
				}

				case CommandKind::Check:
				case CommandKind::Disasm:
				case CommandKind::Metadata:
				{
					register_common_flags(ctx.get(), common);
					break;
				}

				case CommandKind::Repl:
				{
					register_common_flags(ctx.get(), common);
					flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");
					break;
				}

				case CommandKind::Init:
				{
					char* projectName = nullptr;
					flag_c_bool_var(ctx.get(), &common.help, "help", false, "Show help for this command");
					flag_c_set_short_name_by_name(ctx.get(), "help", "h");
					flag_c_str_var(ctx.get(), &projectName, "name", "", "Project name written to shard.toml (defaults to directory name)");
					flag_c_set_short_name_by_name(ctx.get(), "name", "n");
					break;
				}

				default:
				{
					register_common_flags(ctx.get(), common);
					flag_c_bool_var(ctx.get(), &showVersion, "version", false, "Print interpreter version");
					flag_c_set_short_name_by_name(ctx.get(), "version", "v");
					flag_c_bool_var(ctx.get(), &interactive, "interactive", false, "Start the interactive console (shorthand for 'repl')");
					flag_c_set_short_name_by_name(ctx.get(), "interactive", "i");
					flag_c_bool_var(ctx.get(), &interactive, "repl", false, "Start the interactive console");
					flag_c_set_short_name_by_name(ctx.get(), "repl", "r");
					flag_c_bool_var(ctx.get(), &showDecompiled, "decompiled", false, "Print bytecode instead of running (shorthand for 'disasm')");
					flag_c_set_short_name_by_name(ctx.get(), "decompiled", "d");
					flag_c_bool_var(ctx.get(), &lintOnly, "lint", false, "Check source files without running (shorthand for 'check')");
					flag_c_bool_var(ctx.get(), &stats, "stats", false, "Print memory subsystem counters after execution");
					flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");
					break;
				}
			}

			flag_c_print_options(ctx.get(), stdout);
		}
	}

	void print_cli_version()
	{
		std::cout << "ShardScript interpreter v" << SHARDSCRIPT_VERSION << std::endl;
	}

	void print_cli_help(CommandKind target)
	{
		const gmt::string filename = whereami::executable_name();

		std::cout << std::endl;
		print_cli_version();
		std::cout << std::endl;

		switch (target)
		{
			case CommandKind::Run:
			{
				std::cout << "Usage: " << filename << " run [OPTIONS] [FILES|DIR...] [--] [ARGS...]\n\n";
				std::cout << "Compile and run a ShardScript project or source files.\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Run);
				return;
			}

			case CommandKind::Check:
			{
				std::cout << "Usage: " << filename << " check [OPTIONS] [FILES|DIR...]\n\n";
				std::cout << "Parse and analyze a ShardScript project or source files without executing.\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Check);
				return;
			}

			case CommandKind::Disasm:
			{
				std::cout << "Usage: " << filename << " disasm [OPTIONS] [FILES|DIR...]\n\n";
				std::cout << "Compile a ShardScript project or source files and print their bytecode.\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Disasm);
				return;
			}

			case CommandKind::Repl:
			{
				std::cout << "Usage: " << filename << " repl [OPTIONS]\n\n";
				std::cout << "Start the interactive ShardScript console.\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Repl);
				return;
			}

			case CommandKind::Metadata:
			{
				std::cout << "Usage: " << filename << " metadata [OPTIONS] [PATH|FILES...]\n\n";
				std::cout << "Resolve project sources and libraries and emit JSON metadata to stdout.\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Metadata);
				return;
			}

			case CommandKind::Init:
			{
				std::cout << "Usage: " << filename << " init [OPTIONS] [DIR]\n\n";
				std::cout << "Create a starter shard.toml manifest (and src/main.shard if no sources exist).\n\n";
				std::cout << "OPTIONS:\n";
				print_subcommand_options(CommandKind::Init);
				return;
			}

			default:
			{
				std::cout << "Usage:\n";
				std::cout << "  " << filename << " <COMMAND> [OPTIONS] [TARGETS...] [-- ARGS...]\n";
				std::cout << "  " << filename << " [OPTIONS] <FILES...> [-- ARGS...]\n\n";
				std::cout << "COMMANDS:\n";
				std::cout << "  run         Compile and run a project or source files\n";
				std::cout << "  check       Parse and type-check without running (alias: lint)\n";
				std::cout << "  disasm      Compile and print disassembled bytecode\n";
				std::cout << "  repl        Start the interactive console\n";
				std::cout << "  metadata    Emit resolved project metadata as JSON\n";
				std::cout << "  init        Create a new shard.toml project manifest\n";
				std::cout << "  version     Print interpreter version\n";
				std::cout << "  help        Show help for a command\n\n";
				std::cout << "SHORTHAND OPTIONS:\n";
				print_subcommand_options(CommandKind::None);
				return;
			}
		}
	}

	CliParseResult parse_cli(int argc, char* argv[])
	{
		CliParseResult result;

		int interpreterArgc = argc;
		for (int i = 1; i < argc; ++i)
		{
			if (std::strcmp(argv[i], "--") == 0)
			{
				interpreterArgc = i;
				for (int j = i + 1; j < argc; ++j)
					result.options.scriptArgs.emplace_back(argv[j]);

				break;
			}
		}

		if (interpreterArgc <= 1)
		{
			result.options.command = CommandKind::None;
			return result;
		}

		const CommandKind subcommand = parse_subcommand_name(argv[1]);

		if (subcommand == CommandKind::Version)
		{
			result.options.command = CommandKind::Version;
			return result;
		}

		if (subcommand == CommandKind::Help)
		{
			result.options.command = CommandKind::Help;
			if (interpreterArgc > 2)
			{
				const CommandKind target = parse_subcommand_name(argv[2]);
				if (target == CommandKind::None)
				{
					std::cerr << "Unknown command: '" << argv[2] << "'. Run with --help to see available commands." << std::endl;
					result.ok = false;
					return result;
				}

				result.options.helpTarget = target;
			}

			return result;
		}

		if (subcommand == CommandKind::Init)
		{
			FlagContextGuard ctx(argv[1]);
			bool showHelp = false;
			char* projectName = nullptr;

			flag_c_bool_var(ctx.get(), &showHelp, "help", false, "Show help for this command");
			flag_c_set_short_name_by_name(ctx.get(), "help", "h");
			flag_c_str_var(ctx.get(), &projectName, "name", "", "Project name written to shard.toml");
			flag_c_set_short_name_by_name(ctx.get(), "name", "n");

			if (!parse_interleaved(ctx.get(), interpreterArgc - 2, argv + 2, result.options.targets))
			{
				flag_c_print_error(ctx.get(), stderr);
				result.ok = false;
				return result;
			}

			if (showHelp)
			{
				result.options.command = CommandKind::Help;
				result.options.helpTarget = CommandKind::Init;
				return result;
			}

			result.options.command = CommandKind::Init;
			if (projectName != nullptr && projectName[0] != '\0')
				result.options.initName = projectName;

			return result;
		}

		if (subcommand != CommandKind::None)
		{
			FlagContextGuard ctx(argv[1]);
			CommonFlags common;
			register_common_flags(ctx.get(), common);

			bool showDecompiled = false;
			bool stats = false;
			bool gcStress = false;

			if (subcommand == CommandKind::Run)
			{
				flag_c_bool_var(ctx.get(), &showDecompiled, "decompiled", false, "Print bytecode instead of running");
				flag_c_set_short_name_by_name(ctx.get(), "decompiled", "d");
				flag_c_bool_var(ctx.get(), &stats, "stats", false, "Print memory subsystem counters after execution");
				flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");
			}
			else if (subcommand == CommandKind::Repl)
			{
				flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");
			}

			if (!parse_interleaved(ctx.get(), interpreterArgc - 2, argv + 2, result.options.targets))
			{
				flag_c_print_error(ctx.get(), stderr);
				result.ok = false;
				return result;
			}

			if (common.help)
			{
				result.options.command = CommandKind::Help;
				result.options.helpTarget = subcommand;
				return result;
			}

			apply_common_flags(common, result.options);
			result.options.stats = stats;
			result.options.gcStress = gcStress;
			result.options.command = (subcommand == CommandKind::Run && showDecompiled)
				? CommandKind::Disasm
				: subcommand;

			return result;
		}

		// Shorthand / legacy invocation: 'shard [OPTIONS] <files...>' or 'shard -i'
		FlagContextGuard ctx(argv[0]);
		CommonFlags common;
		register_common_flags(ctx.get(), common);

		bool showVersion = false;
		bool showDecompiled = false;
		bool lintOnly = false;
		bool interactive = false;
		bool stats = false;
		bool gcStress = false;

		flag_c_bool_var(ctx.get(), &showVersion, "version", false, "Print interpreter version");
		flag_c_set_short_name_by_name(ctx.get(), "version", "v");

		flag_c_bool_var(ctx.get(), &showDecompiled, "decompiled", false, "Print bytecode instead of running");
		flag_c_set_short_name_by_name(ctx.get(), "decompiled", "d");

		flag_c_bool_var(ctx.get(), &lintOnly, "lint", false, "Check source files without running");

		flag_c_bool_var(ctx.get(), &interactive, "interactive", false, "Start the interactive console");
		flag_c_set_short_name_by_name(ctx.get(), "interactive", "i");

		flag_c_bool_var(ctx.get(), &interactive, "repl", false, "Start the interactive console");
		flag_c_set_short_name_by_name(ctx.get(), "repl", "r");

		flag_c_bool_var(ctx.get(), &stats, "stats", false, "Print memory subsystem counters after execution");
		flag_c_bool_var(ctx.get(), &gcStress, "gc-stress", false, "Reconcile GC before every allocation");

		if (!parse_interleaved(ctx.get(), interpreterArgc - 1, argv + 1, result.options.targets))
		{
			flag_c_print_error(ctx.get(), stderr);
			result.ok = false;
			return result;
		}

		if (common.help)
		{
			result.options.command = CommandKind::Help;
			result.options.helpTarget = CommandKind::None;
			return result;
		}

		if (showVersion)
		{
			result.options.command = CommandKind::Version;
			return result;
		}

		apply_common_flags(common, result.options);
		result.options.stats = stats;
		result.options.gcStress = gcStress;

		if (interactive)
			result.options.command = CommandKind::Repl;
		else if (lintOnly)
			result.options.command = CommandKind::Check;
		else if (showDecompiled)
			result.options.command = CommandKind::Disasm;
		else if (!result.options.targets.empty() || !result.options.manifestPath.empty())
			result.options.command = CommandKind::Run;
		else
			result.options.command = CommandKind::None;

		return result;
	}
}
