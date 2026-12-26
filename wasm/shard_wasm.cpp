#include <shard/ApplicationDomain.hpp>
#include <shard/CompilationContext.hpp>
#include <shard/Definitions.hpp>
#include <shard/libframework/FuncCallState.hpp>
#include <shard/parsing/Diagnostics.hpp>
#include <shard/runtime/GarbageCollector.hpp>
#include <shard/runtime/VirtualMachine.hpp>
#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/StandardTypes.hpp>
#include <shard/semantic/SymbolBuilder.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <emscripten.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace shard;

namespace
{
	enum class ValueKind : std::uint8_t
	{
		Void,
		Bool,
		Int,
		Float,
		Char,
		Byte,
		Nint,
		String,
		Printable
	};

	struct ParamSpec
	{
		ValueKind kind = ValueKind::String;
		bool nullable = false;
	};

	struct RegisteredMethod
	{
		std::uint32_t callbackId = 0;
		std::vector<ParamSpec> params;
		ParamSpec returnType{ ValueKind::Void, false };
	};

	constexpr std::size_t MAX_TRAMPOLINES = 256;

	std::vector<RegisteredMethod> g_registry;
	std::string g_lastError;
	std::string g_diagnosticsJson;
	std::string g_domainError;
	std::string g_statsJson;

	void append_utf8_codepoint(std::string& out, char32_t cp)
	{
		if (cp <= 0x7Fu)
		{
			out.push_back(static_cast<char>(cp));
		}
		else if (cp <= 0x7FFu)
		{
			out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
			out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
		}
		else if (cp <= 0xFFFFu)
		{
			out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
			out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
			out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
		}
		else if (cp <= 0x10FFFFu)
		{
			out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
			out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
			out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
			out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
		}
		else
		{
			append_utf8_codepoint(out, 0xFFFDu);
		}
	}

	std::string wstring_to_utf8(std::wstring_view input)
	{
		std::string out;
		out.reserve(input.size());

		for (std::size_t i = 0; i < input.size(); ++i)
		{
			if constexpr (sizeof(wchar_t) == 2)
			{
				const auto unit = static_cast<std::uint16_t>(input[i]);
				if (unit >= 0xD800u && unit <= 0xDBFFu && i + 1 < input.size())
				{
					const auto low = static_cast<std::uint16_t>(input[i + 1]);
					if (low >= 0xDC00u && low <= 0xDFFFu)
					{
						++i;
						const char32_t cp = 0x10000u + (((static_cast<char32_t>(unit) - 0xD800u) << 10) | (static_cast<char32_t>(low) - 0xDC00u));
						append_utf8_codepoint(out, cp);
						continue;
					}
				}
				append_utf8_codepoint(out, static_cast<char32_t>(unit));
			}
			else
			{
				append_utf8_codepoint(out, static_cast<char32_t>(input[i]));
			}
		}

		return out;
	}

	void append_wstring_codepoint(gmt::wstring& out, char32_t cp)
	{
		if constexpr (sizeof(wchar_t) >= 4)
		{
			out.push_back(static_cast<wchar_t>(cp));
			return;
		}

		if (cp <= 0xFFFFu)
		{
			out.push_back(static_cast<wchar_t>(cp));
			return;
		}

		cp -= 0x10000u;
		out.push_back(static_cast<wchar_t>(0xD800u + (cp >> 10)));
		out.push_back(static_cast<wchar_t>(0xDC00u + (cp & 0x3FFu)));
	}

	gmt::wstring utf8_to_wstring(const char* input)
	{
		gmt::wstring out;
		if (input == nullptr)
			return out;

		const auto* bytes = reinterpret_cast<const unsigned char*>(input);
		const std::size_t len = std::strlen(input);
		out.reserve(len);

		std::size_t i = 0;
		while (i < len)
		{
			const unsigned char lead = bytes[i];
			if (lead < 0x80u)
			{
				append_wstring_codepoint(out, static_cast<char32_t>(lead));
				++i;
			}
			else if ((lead & 0xE0u) == 0xC0u && i + 1 < len)
			{
				const char32_t cp = (static_cast<char32_t>(lead & 0x1Fu) << 6)
					| static_cast<char32_t>(bytes[i + 1] & 0x3Fu);
				append_wstring_codepoint(out, cp);
				i += 2;
			}
			else if ((lead & 0xF0u) == 0xE0u && i + 2 < len)
			{
				const char32_t cp = (static_cast<char32_t>(lead & 0x0Fu) << 12)
					| (static_cast<char32_t>(bytes[i + 1] & 0x3Fu) << 6)
					| static_cast<char32_t>(bytes[i + 2] & 0x3Fu);
				append_wstring_codepoint(out, cp);
				i += 3;
			}
			else if ((lead & 0xF8u) == 0xF0u && i + 3 < len)
			{
				const char32_t cp = (static_cast<char32_t>(lead & 0x07u) << 18)
					| (static_cast<char32_t>(bytes[i + 1] & 0x3Fu) << 12)
					| (static_cast<char32_t>(bytes[i + 2] & 0x3Fu) << 6)
					| static_cast<char32_t>(bytes[i + 3] & 0x3Fu);
				append_wstring_codepoint(out, cp);
				i += 4;
			}
			else
			{
				append_wstring_codepoint(out, 0xFFFDu);
				++i;
			}
		}

		return out;
	}

	void append_json_string(std::string& out, std::string_view value)
	{
		out.push_back('"');
		for (const unsigned char ch : value)
		{
			switch (ch)
			{
				case '"':  out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\b': out += "\\b"; break;
				case '\f': out += "\\f"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (ch < 0x20u)
					{
						char buf[7];
						std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
						out += buf;
					}
					else
					{
						out.push_back(static_cast<char>(ch));
					}
					break;
			}
		}
		out.push_back('"');
	}

	std::string format_double_json(double value)
	{
		if (std::isnan(value))
			return "\"NaN\"";
		if (std::isinf(value))
			return value > 0 ? "\"Infinity\"" : "\"-Infinity\"";

		char buf[64];
		std::snprintf(buf, sizeof(buf), "%.17g", value);
		return std::string(buf);
	}

	bool parse_type_spec(std::string_view raw, ParamSpec& outSpec)
	{
		while (!raw.empty() && raw.front() == ' ')
			raw.remove_prefix(1);
		while (!raw.empty() && raw.back() == ' ')
			raw.remove_suffix(1);

		outSpec.nullable = false;
		if (!raw.empty() && raw.back() == '?')
		{
			outSpec.nullable = true;
			raw.remove_suffix(1);
		}

		if (raw == "void")           { outSpec.kind = ValueKind::Void;      return !outSpec.nullable; }
		if (raw == "bool")           { outSpec.kind = ValueKind::Bool;      return true; }
		if (raw == "int")            { outSpec.kind = ValueKind::Int;       return true; }
		if (raw == "float")          { outSpec.kind = ValueKind::Float;     return true; }
		if (raw == "char")           { outSpec.kind = ValueKind::Char;      return true; }
		if (raw == "byte")           { outSpec.kind = ValueKind::Byte;      return true; }
		if (raw == "nint")           { outSpec.kind = ValueKind::Nint;      return true; }
		if (raw == "string")         { outSpec.kind = ValueKind::String;    return true; }
		if (raw == "IPrintable")     { outSpec.kind = ValueKind::Printable; return true; }
		return false;
	}

	StructSymbol* resolve_struct_type(SymbolTable& table, const ParamSpec& spec)
	{
		StructSymbol* base = nullptr;
		switch (spec.kind)
		{
			case ValueKind::Void:      base = table.get_void_primitive(); break;
			case ValueKind::Bool:      base = table.get_boolean_primitive(); break;
			case ValueKind::Int:       base = table.get_integer_primitive(); break;
			case ValueKind::Float:     base = table.get_float_primitive(); break;
			case ValueKind::Char:      base = table.get_char_primitive(); break;
			case ValueKind::Byte:      base = table.get_byte_primitive(); break;
			case ValueKind::Nint:      base = table.get_nint_primitive(); break;
			case ValueKind::String:    base = table.get_string_primitive(); break;
			case ValueKind::Printable: base = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IPrintable)); break;
		}

		if (base == nullptr)
			return nullptr;

		if (spec.nullable)
			return table.find_or_create_nullable_type(base);

		return base;
	}

	const char* kind_name(ValueKind kind)
	{
		switch (kind)
		{
			case ValueKind::Void:      return "void";
			case ValueKind::Bool:      return "bool";
			case ValueKind::Int:       return "int";
			case ValueKind::Float:     return "float";
			case ValueKind::Char:      return "char";
			case ValueKind::Byte:      return "byte";
			case ValueKind::Nint:      return "nint";
			case ValueKind::String:    return "string";
			case ValueKind::Printable: return "string";
		}
		return "void";
	}

	bool serialize_argument(FuncCallState& state, std::size_t index, const ParamSpec& spec, std::string& out)
	{
		if (spec.nullable)
		{
			if (!state.get_nullable_has_value(index))
			{
				out += "{\"kind\":\"";
				out += kind_name(spec.kind);
				out += "\",\"nullable\":true,\"isNull\":true,\"value\":null}";
				return true;
			}

			ObjectInstance nullableVal = state.get_nullable_argument(index);
			out += "{\"kind\":\"";
			out += kind_name(spec.kind);
			out += "\",\"nullable\":true,\"isNull\":false,\"value\":";

			switch (spec.kind)
			{
				case ValueKind::Bool:
				{
					bool v = false;
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					out += v ? "true" : "false";
					break;
				}
				case ValueKind::Int:
				{
					std::int64_t v = 0;
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					append_json_string(out, std::to_string(v));
					break;
				}
				case ValueKind::Float:
				{
					double v = 0.0;
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					out += format_double_json(v);
					break;
				}
				case ValueKind::Char:
				{
					wchar_t v = L'\0';
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					append_json_string(out, wstring_to_utf8(std::wstring_view(&v, 1)));
					break;
				}
				case ValueKind::Byte:
				{
					std::uint8_t v = 0;
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					out += std::to_string(static_cast<int>(v));
					break;
				}
				case ValueKind::Nint:
				{
					std::uintptr_t v = 0;
					std::memcpy(&v, nullableVal.get_memory(), sizeof(v));
					append_json_string(out, std::to_string(v));
					break;
				}
				case ValueKind::String:
				{
					append_json_string(out, wstring_to_utf8(nullableVal.as_string()));
					break;
				}
				case ValueKind::Printable:
				{
					SymbolTable& table = state.get_vm().get_model().get_table();
					auto* contract = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IPrintable_ToString));
					if (contract == nullptr)
					{
						state.throw_runtime(L"IPrintable.ToString is not available in this program image");
						return false;
					}

					InvokeResult res = state.try_invoke_method(contract, { nullableVal });
					if (!res.is_ok())
					{
						state.propagate(res.get_exception());
						return false;
					}

					append_json_string(out, wstring_to_utf8(res.get_value().as_string()));
					break;
				}
				case ValueKind::Void:
					out += "null";
					break;
			}

			out.push_back('}');
			return true;
		}

		if (spec.kind == ValueKind::Printable)
		{
			ObjectInstance val = state.get_argument(index);
			if (val == nullptr)
			{
				out += "{\"kind\":\"string\",\"nullable\":true,\"isNull\":true,\"value\":null}";
				return true;
			}

			SymbolTable& table = state.get_vm().get_model().get_table();
			auto* contract = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IPrintable_ToString));
			if (contract == nullptr)
			{
				state.throw_runtime(L"IPrintable.ToString is not available in this program image");
				return false;
			}

			InvokeResult res = state.try_invoke_method(contract, { val });
			if (!res.is_ok())
			{
				state.propagate(res.get_exception());
				return false;
			}

			out += "{\"kind\":\"string\",\"nullable\":false,\"isNull\":false,\"value\":";
			append_json_string(out, wstring_to_utf8(res.get_value().as_string()));
			out.push_back('}');
			return true;
		}

		out += "{\"kind\":\"";
		out += kind_name(spec.kind);
		out += "\",\"nullable\":false,\"isNull\":false,\"value\":";

		switch (spec.kind)
		{
			case ValueKind::Bool:
				out += state.get_boolean_argument(index) ? "true" : "false";
				break;
			case ValueKind::Int:
				append_json_string(out, std::to_string(state.get_integer_argument(index)));
				break;
			case ValueKind::Float:
				out += format_double_json(state.get_float_argument(index));
				break;
			case ValueKind::Char:
			{
				const wchar_t ch = state.get_char_argument(index);
				append_json_string(out, wstring_to_utf8(std::wstring_view(&ch, 1)));
				break;
			}
			case ValueKind::Byte:
				out += std::to_string(static_cast<int>(static_cast<std::uint8_t>(state.get_argument(index).as_integer())));
				break;
			case ValueKind::Nint:
				append_json_string(out, std::to_string(state.get_nint_argument(index)));
				break;
			case ValueKind::String:
				append_json_string(out, wstring_to_utf8(state.get_string_argument(index)));
				break;
			default:
				out += "null";
				break;
		}

		out.push_back('}');
		return true;
	}

	EM_JS(char*, shard_js_invoke_native, (std::uint32_t callbackId, const char* argsJsonPtr, int* outIsNull, int* outHasError), {
		const argsJson = UTF8ToString(argsJsonPtr);
		if (typeof Module.onNativeCall !== 'function') {
			setValue(outHasError, 1, 'i32');
			return stringToNewUTF8('Module.onNativeCall is not configured');
		}

		try {
			const args = JSON.parse(argsJson);
			const result = Module.onNativeCall(callbackId, args);
			setValue(outHasError, 0, 'i32');
			if (result === null || result === undefined) {
				setValue(outIsNull, 1, 'i32');
				return 0;
			}
			setValue(outIsNull, 0, 'i32');
			return stringToNewUTF8(String(result));
		} catch (err) {
			setValue(outHasError, 1, 'i32');
			const msg = (err && err.message) ? err.message : String(err);
			return stringToNewUTF8(msg);
		}
	});

	void dispatch_trampoline(std::size_t slot, FuncCallState& state)
	{
		if (slot >= g_registry.size())
		{
			state.throw_runtime(L"Invalid WASM native callback slot");
			return;
		}

		const RegisteredMethod& entry = g_registry[slot];
		std::string argsJson;
		argsJson.reserve(128);
		argsJson.push_back('[');

		for (std::size_t i = 0; i < entry.params.size(); ++i)
		{
			if (i > 0)
				argsJson.push_back(',');

			if (!serialize_argument(state, i, entry.params[i], argsJson))
				return;
		}

		argsJson.push_back(']');

		int isNull = 0;
		int hasError = 0;
		char* resultPtr = shard_js_invoke_native(entry.callbackId, argsJson.c_str(), &isNull, &hasError);

		std::string resultText;
		if (resultPtr != nullptr)
		{
			resultText.assign(resultPtr);
			std::free(resultPtr);
		}

		if (hasError != 0)
		{
			state.throw_runtime(utf8_to_wstring(resultText.c_str()));
			return;
		}

		if (entry.returnType.kind == ValueKind::Void)
			return;

		if (entry.returnType.nullable && isNull != 0)
		{
			state.set_return_empty_nullable();
			return;
		}

		const gmt::wstring wideResult = utf8_to_wstring(resultText.c_str());

		switch (entry.returnType.kind)
		{
			case ValueKind::Bool:
			{
				const bool value = (resultText == "true" || resultText == "1");
				if (entry.returnType.nullable)
					state.set_return_nullable_boolean(true, value);
				else
					state.set_return_boolean(value);
				break;
			}
			case ValueKind::Int:
			{
				const std::int64_t value = std::strtoll(resultText.c_str(), nullptr, 10);
				if (entry.returnType.nullable)
					state.set_return_nullable_integer(true, value);
				else
					state.set_return_integer(value);
				break;
			}
			case ValueKind::Float:
			{
				const double value = std::strtod(resultText.c_str(), nullptr);
				if (entry.returnType.nullable)
					state.set_return_nullable_float(true, value);
				else
					state.set_return_float(value);
				break;
			}
			case ValueKind::Char:
			{
				const wchar_t ch = wideResult.empty() ? L'\0' : wideResult[0];
				if (entry.returnType.nullable)
					state.set_return_nullable_char(true, ch);
				else
					state.set_return_char(ch);
				break;
			}
			case ValueKind::Byte:
			{
				const auto value = static_cast<std::uint8_t>(std::strtoul(resultText.c_str(), nullptr, 10));
				if (entry.returnType.nullable)
					state.set_return_nullable_byte(true, value);
				else
					state.set_return_byte(value);
				break;
			}
			case ValueKind::Nint:
			{
				const auto value = static_cast<std::uintptr_t>(std::strtoull(resultText.c_str(), nullptr, 10));
				if (entry.returnType.nullable)
					state.set_return_nullable_nint(true, value);
				else
					state.set_return_nint(value);
				break;
			}
			case ValueKind::String:
			{
				if (entry.returnType.nullable)
					state.set_return_nullable_string(true, wideResult);
				else
					state.set_return_string(wideResult);
				break;
			}
			default:
				break;
		}
	}

	template<std::size_t Slot>
	void trampoline_fn(FuncCallState& state)
	{
		dispatch_trampoline(Slot, state);
	}

	template<std::size_t... Is>
	constexpr std::array<FuncHandler, sizeof...(Is)> make_trampoline_table(std::index_sequence<Is...>)
	{
		return { &trampoline_fn<Is>... };
	}

	constexpr auto g_trampolines = make_trampoline_table(std::make_index_sequence<MAX_TRAMPOLINES>{});

	void update_diagnostics_json(CompilationContext& ctx)
	{
		const auto diagnostics = ctx.get_diagnostics().get_diagnostics();
		std::string json;
		json.reserve(diagnostics.size() * 128 + 2);
		json.push_back('[');

		for (std::size_t i = 0; i < diagnostics.size(); ++i)
		{
			if (i > 0)
				json.push_back(',');

			const Diagnostic& diag = diagnostics[i];
			const TextLocation& loc = diag.get_location();

			const char* severity = "error";
			switch (diag.get_severity())
			{
				case DiagnosticSeverity::Info:    severity = "info"; break;
				case DiagnosticSeverity::Warning: severity = "warning"; break;
				case DiagnosticSeverity::Error:   severity = "error"; break;
			}

			json += "{\"severity\":";
			append_json_string(json, severity);
			json += ",\"file\":";
			append_json_string(json, wstring_to_utf8(loc.get_filename()));
			json += ",\"line\":";
			json += std::to_string(loc.get_line());
			json += ",\"column\":";
			json += std::to_string(loc.get_offset());
			json += ",\"length\":";
			json += std::to_string(loc.get_length());
			json += ",\"message\":";
			append_json_string(json, wstring_to_utf8(diag.get_description()));
			json.push_back('}');
		}

		json.push_back(']');
		g_diagnosticsJson = std::move(json);
	}
}

extern "C"
{
	EMSCRIPTEN_KEEPALIVE
	const char* shard_wasm_version()
	{
		return SHARDSCRIPT_VERSION;
	}

	EMSCRIPTEN_KEEPALIVE
	void shard_wasm_reset_native_registry()
	{
		g_registry.clear();
		g_lastError.clear();
	}

	EMSCRIPTEN_KEEPALIVE
	CompilationContext* shard_wasm_create_context()
	{
		g_lastError.clear();
		try
		{
			return new CompilationContext();
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return nullptr;
		}
		catch (...)
		{
			g_lastError = "Unknown error creating CompilationContext";
			return nullptr;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	void shard_wasm_destroy_context(CompilationContext* ctx)
	{
		delete ctx;
	}

	EMSCRIPTEN_KEEPALIVE
	int shard_wasm_register_method(
		CompilationContext* ctx,
		const char* namespaceName,
		const char* methodName,
		const char* paramTypesCsv,
		const char* returnTypeName,
		std::uint32_t callbackId)
	{
		g_lastError.clear();
		if (ctx == nullptr || namespaceName == nullptr || methodName == nullptr || returnTypeName == nullptr)
		{
			g_lastError = "Null argument passed to shard_wasm_register_method";
			return 0;
		}

		if (g_registry.size() >= MAX_TRAMPOLINES)
		{
			g_lastError = "Exceeded maximum registered WASM native method slots";
			return 0;
		}

		try
		{
			ParamSpec returnSpec{};
			if (!parse_type_spec(returnTypeName, returnSpec))
			{
				g_lastError = std::string("Unsupported return type: ") + returnTypeName;
				return 0;
			}

			std::vector<ParamSpec> params;
			if (paramTypesCsv != nullptr && paramTypesCsv[0] != '\0')
			{
				std::string_view remaining(paramTypesCsv);
				while (!remaining.empty())
				{
					const std::size_t comma = remaining.find(',');
					const std::string_view token = (comma == std::string_view::npos)
						? remaining
						: remaining.substr(0, comma);

					ParamSpec paramSpec{};
					if (!parse_type_spec(token, paramSpec) || paramSpec.kind == ValueKind::Void)
					{
						g_lastError = std::string("Unsupported parameter type: ") + std::string(token);
						return 0;
					}
					params.push_back(paramSpec);

					if (comma == std::string_view::npos)
						break;

					remaining.remove_prefix(comma + 1);
				}
			}

			SymbolTable& table = ctx->get_semantic_model().get_table();
			StructSymbol* returnType = resolve_struct_type(table, returnSpec);
			if (returnType == nullptr)
			{
				g_lastError = std::string("Could not resolve return type in SymbolTable: ") + returnTypeName;
				return 0;
			}

			std::vector<StructSymbol*> paramSymbols;
			paramSymbols.reserve(params.size());
			for (const ParamSpec& spec : params)
			{
				StructSymbol* sym = resolve_struct_type(table, spec);
				if (sym == nullptr)
				{
					g_lastError = "Could not resolve parameter type in SymbolTable";
					return 0;
				}
				paramSymbols.push_back(sym);
			}

			const std::size_t slot = g_registry.size();
			g_registry.push_back(RegisteredMethod{ callbackId, std::move(params), returnSpec });

			SymbolBuilder<NamespaceSymbol> ns(table, utf8_to_wstring(namespaceName));
			SymbolBuilder<MethodSymbol> method = ns.add_method(utf8_to_wstring(methodName), returnType, LINK_STATIC);
			for (std::size_t i = 0; i < paramSymbols.size(); ++i)
			{
				const gmt::wstring paramName = utf8_to_wstring(("arg" + std::to_string(i)).c_str());
				method.add_parameter(paramName, paramSymbols[i], EscapeContract::BORROWED_REFERENCE);
			}
			method.set_callback(g_trampolines[slot]);
			return 1;
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return 0;
		}
		catch (...)
		{
			g_lastError = "Unknown error registering native method";
			return 0;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	int shard_wasm_parse_source(CompilationContext* ctx, const char* name, const char* source)
	{
		g_lastError.clear();
		if (ctx == nullptr || name == nullptr || source == nullptr)
		{
			g_lastError = "Null argument passed to shard_wasm_parse_source";
			return 0;
		}

		try
		{
			ctx->parse_source(utf8_to_wstring(name), utf8_to_wstring(source));
			update_diagnostics_json(*ctx);
			return ctx->get_diagnostics().has_errors() ? 0 : 1;
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return 0;
		}
		catch (...)
		{
			g_lastError = "Unknown error parsing source";
			return 0;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	int shard_wasm_analyze(CompilationContext* ctx)
	{
		g_lastError.clear();
		if (ctx == nullptr)
		{
			g_lastError = "Null CompilationContext";
			return 0;
		}

		try
		{
			const bool ok = ctx->analyze_tree();
			update_diagnostics_json(*ctx);
			return ok ? 1 : 0;
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return 0;
		}
		catch (...)
		{
			g_lastError = "Unknown error analyzing source";
			return 0;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	int shard_wasm_emit(CompilationContext* ctx)
	{
		g_lastError.clear();
		if (ctx == nullptr)
		{
			g_lastError = "Null CompilationContext";
			return 0;
		}

		try
		{
			const bool ok = ctx->emit_program();
			update_diagnostics_json(*ctx);
			return ok ? 1 : 0;
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return 0;
		}
		catch (...)
		{
			g_lastError = "Unknown error emitting bytecode";
			return 0;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	ApplicationDomain* shard_wasm_compile(CompilationContext* ctx)
	{
		g_lastError.clear();
		if (ctx == nullptr)
		{
			g_lastError = "Null CompilationContext";
			return nullptr;
		}

		try
		{
			gmt::unique_ptr<ApplicationDomain> domain = ctx->compile();
			return domain.release();
		}
		catch (const std::exception& ex)
		{
			g_lastError = ex.what();
			return nullptr;
		}
		catch (...)
		{
			g_lastError = "Unknown error compiling domain";
			return nullptr;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	void shard_wasm_destroy_domain(ApplicationDomain* domain)
	{
		if (domain != nullptr)
		{
			gmt::object_deleter<ApplicationDomain>{}(domain);
		}
	}

	EMSCRIPTEN_KEEPALIVE
	int shard_wasm_run(ApplicationDomain* domain)
	{
		g_lastError.clear();
		g_domainError.clear();
		if (domain == nullptr)
		{
			g_lastError = "Null ApplicationDomain";
			return 0;
		}

		try
		{
			VirtualMachine& machine = domain->get_virtual_machine();
			machine.run();

			GarbageCollector& collector = machine.get_collector();
			g_statsJson = "{\"allocations\":" + std::to_string(collector.get_total_allocations())
				+ ",\"allocatedBytes\":" + std::to_string(collector.get_total_allocated_bytes())
				+ ",\"collections\":" + std::to_string(collector.get_total_collections())
				+ ",\"instances\":" + std::to_string(collector.get_instance_count())
				+ ",\"mappedBytes\":" + std::to_string(collector.get_mapped_bytes()) + "}";

			if (machine.get_has_unhandled_exception())
			{
				const gmt::wstring msg = machine.get_unhandled_message();
				g_domainError = wstring_to_utf8(msg);
				return 0;
			}

			return 1;
		}
		catch (const std::exception& ex)
		{
			g_domainError = ex.what();
			return 0;
		}
		catch (...)
		{
			g_domainError = "Unknown runtime exception";
			return 0;
		}
	}

	EMSCRIPTEN_KEEPALIVE
	const char* shard_wasm_get_diagnostics_json(CompilationContext* ctx)
	{
		if (ctx != nullptr)
			update_diagnostics_json(*ctx);
		return g_diagnosticsJson.c_str();
	}

	EMSCRIPTEN_KEEPALIVE
	const char* shard_wasm_get_last_error()
	{
		return g_lastError.c_str();
	}

	EMSCRIPTEN_KEEPALIVE
	const char* shard_wasm_get_domain_error(ApplicationDomain*)
	{
		return g_domainError.c_str();
	}

	EMSCRIPTEN_KEEPALIVE
	const char* shard_wasm_get_stats_json(ApplicationDomain*)
	{
		return g_statsJson.c_str();
	}
}
