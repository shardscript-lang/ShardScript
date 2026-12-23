#include <clocale>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <shard/ApplicationDomain.hpp>
#include <shard/CompilationContext.hpp>
#include <shard/Definitions.hpp>

#include <shard/compilation/ProgramDisassembler.hpp>
#include <shard/compilation/VirtualProgramImage.hpp>

#include <shard/parsing/Diagnostics.hpp>

#include <shard/runtime/VirtualMachine.hpp>

#include <gmt/Containers.hpp>
#include <gmt/Strings.hpp>

#include "StandardLibrary.hpp"
#include "cli/CliOptions.hpp"
#include "interactive/InteractiveConsole.hpp"
#include "project/ProjectManifest.hpp"

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace shard;
using namespace shard::interpreter;

namespace
{
	void enable_utf8_output()
	{
#if defined(_WIN32)
		SetConsoleOutputCP(CP_UTF8);
#endif
	}

	void enable_console_colors()
	{
#if defined(_WIN32)
		const HANDLE handles[] = { GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE) };
		for (const HANDLE handle : handles)
		{
			if (handle == INVALID_HANDLE_VALUE || handle == nullptr)
				continue;

			DWORD mode = 0;
			if (!GetConsoleMode(handle, &mode))
				continue;

			SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
		}
#endif
	}

	// Prints pending diagnostics; returns false when errors were reported.
	// Warnings are flushed and forgotten, so later phases only print fresh ones.
	bool flush_diagnostics(DiagnosticsContext& diagnostics)
	{
		if (!diagnostics.has_errors() && !diagnostics.has_warns())
			return true;

		diagnostics.write_diagnostics_pretty(std::wcout);
		if (diagnostics.has_errors())
			return false;

		diagnostics.reset();
		return true;
	}

	int run_repl(const CliOptions& options)
	{
		if (!options.targets.empty())
			std::cout << "warning: source files are ignored in interactive mode" << std::endl;

		gmt::string errorMessage;
		const auto projectOpt = resolve_repl_project(options, errorMessage);
		if (!projectOpt.has_value())
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		const ResolvedProject& project = projectOpt.value();
		if (!apply_project_env(project.env, errorMessage))
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		CompilationContext context;
		DiagnosticsContext& diagnostics = context.get_diagnostics();

		context.add_libraries(project.libraries);
		if (!flush_diagnostics(diagnostics))
			return 1;

		register_standard_library(context.get_semantic_model());

		InteractiveConsole console(context);

		context.analyze_tree();
		if (!flush_diagnostics(diagnostics))
			return 1;

		context.emit_program();
		if (!flush_diagnostics(diagnostics))
			return 1;

		gmt::unique_ptr<ApplicationDomain> domain = context.compile();

		if (options.gcStress)
			domain->get_virtual_machine().get_collector().set_stress_mode(true);

		console.Run(*domain);
		return 0;
	}

	int run_metadata(const CliOptions& options)
	{
		gmt::string errorMessage;
		const auto projectOpt = resolve_project(options, true, true, errorMessage);
		if (!projectOpt.has_value())
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		std::cout << serialize_project_metadata_json(projectOpt.value()) << std::endl;
		return 0;
	}

	int run_init(const CliOptions& options)
	{
		if (options.targets.size() > 1)
		{
			std::cerr << "Error: 'init' accepts at most one target directory." << std::endl;
			return 1;
		}

		const std::filesystem::path targetDir = options.targets.empty()
			? std::filesystem::current_path()
			: std::filesystem::path(options.targets[0]);

		gmt::string errorMessage;
		if (!init_project_scaffold(targetDir, options.initName, errorMessage))
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		std::cout << "Initialized ShardScript project in '" << targetDir.string() << "'." << std::endl;
		return 0;
	}

	int run_program(const CliOptions& options)
	{
		gmt::string errorMessage;
		const auto projectOpt = resolve_project(options, false, false, errorMessage);
		if (!projectOpt.has_value())
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		const ResolvedProject& project = projectOpt.value();
		if (project.sources.empty())
		{
			std::cerr << "Error: No source files matched in project '" << project.rootDir.string() << "'." << std::endl;
			return 1;
		}

		if (options.command == CommandKind::Run && !apply_project_env(project.env, errorMessage))
		{
			std::cerr << "Error: " << errorMessage << std::endl;
			return 1;
		}

		CompilationContext context;
		DiagnosticsContext& diagnostics = context.get_diagnostics();

		context.add_libraries(project.libraries);
		if (!flush_diagnostics(diagnostics))
			return 1;

		for (const std::filesystem::path& file : project.sources)
			context.parse_file(file);

		if (!flush_diagnostics(diagnostics))
			return 1;

		register_standard_library(context.get_semantic_model());

		context.analyze_tree();
		if (!flush_diagnostics(diagnostics))
			return 1;

		if (options.command == CommandKind::Check)
			return 0;

		context.emit_program();
		if (!flush_diagnostics(diagnostics))
			return 1;

		if (!options.scriptArgs.empty() && options.command != CommandKind::Disasm)
			std::wcout << L"warning: script arguments are not supported yet and will be ignored" << std::endl;

		gmt::unique_ptr<ApplicationDomain> domain = context.compile();
		if (options.command == CommandKind::Disasm)
		{
			ProgramDisassembler disassembler(*domain);
			disassembler.disassemble(std::wcout);
			return 0;
		}

		VirtualMachine& machine = domain->get_virtual_machine();

		if (options.gcStress)
			machine.get_collector().set_stress_mode(true);

		machine.run();

		if (options.stats)
		{
			GarbageCollector& collector = machine.get_collector();
			std::wcerr << L"[stats] allocations=" << collector.get_total_allocations()
				<< L" allocated_bytes=" << collector.get_total_allocated_bytes()
				<< L" collections=" << collector.get_total_collections()
				<< L" instances=" << collector.get_instance_count()
				<< L" mapped_bytes=" << collector.get_mapped_bytes() << std::endl;

			collector.collect();

			std::wcerr << L"[stats] after collect instances=" << collector.get_instance_count()
				<< L" collections=" << collector.get_total_collections() << std::endl;
		}

		if (machine.get_has_unhandled_exception())
		{
			std::cerr << "Unhandled exception: " << gmt::wide_to_utf8(machine.get_unhandled_message()) << std::endl;
			return 1;
		}

		return 0;
	}
}

int main(int argc, char* argv[])
{
	setlocale(LC_ALL, "");
	enable_utf8_output();
	enable_console_colors();

	const CliParseResult parsed = parse_cli(argc, argv);
	if (!parsed.ok)
		return 1;

	const CliOptions& options = parsed.options;

	try
	{
		switch (options.command)
		{
			case CommandKind::None:
				std::cout << "Nothing to do. Run with --help to see usage." << std::endl;
				return 0;

			case CommandKind::Help:
				print_cli_help(options.helpTarget);
				return 0;

			case CommandKind::Version:
				print_cli_version();
				return 0;

			case CommandKind::Repl:
				return run_repl(options);

			case CommandKind::Metadata:
				return run_metadata(options);

			case CommandKind::Init:
				return run_init(options);

			case CommandKind::Run:
			case CommandKind::Check:
			case CommandKind::Disasm:
				return run_program(options);
		}

		return 0;
	}
	catch (const std::exception& err)
	{
		std::cerr << "critical error: " << err.what() << std::endl;
		return 3;
	}
	catch (...)
	{
		std::cerr << "critical error: unknown exception" << std::endl;
		return 3;
	}
}
