#pragma once
#include <shard/runtime/ObjectInstance.hpp>
#include <shard/runtime/VirtualMachine.hpp>
#include <shard/semantic/SemanticModel.hpp>

#include <ostream>

namespace shard::interpreter
{
	// Registers the host-provided `stdio` namespace (print/println, eprint/eprintln,
	// input/input_or_null, read_char, flush, clear) directly into the semantic model.
	void register_standard_library(shard::SemanticModel& model);

	// Writes an exception with ANSI colors and formatted stack frames.
	// When `unhandled` is true, prepends "Unhandled exception: ".
	void write_exception_pretty(
		std::wostream& out,
		shard::VirtualMachine& machine,
		shard::ObjectInstance exception,
		bool unhandled = false,
		bool trailingNewline = true);
}
