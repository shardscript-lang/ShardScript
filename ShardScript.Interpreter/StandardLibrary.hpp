#pragma once
#include <shard/semantic/SemanticModel.hpp>

namespace shard::interpreter
{
	// Registers the host-provided `stdio` namespace (print/println, eprint/eprintln,
	// input/input_or_null, read_char, flush, clear) directly into the semantic model.
	void register_standard_library(shard::SemanticModel& model);
}
