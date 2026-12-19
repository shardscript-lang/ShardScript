#include "StandardLibrary.hpp"

#include <shard/libframework/FuncCallState.hpp>
#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/StandardTypes.hpp>
#include <shard/semantic/SymbolBuilder.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

using namespace shard;

namespace
{
	template<bool Stderr>
	std::wostream& output_stream()
	{
		return Stderr ? std::wcerr : std::wcout;
	}

	template<bool Stderr>
	void write_newline()
	{
		output_stream<Stderr>() << std::endl;
	}

	template<bool Stderr, bool Newline>
	void write_null()
	{
		output_stream<Stderr>() << L"<NULL?>";
		if constexpr (Newline)
			write_newline<Stderr>();
	}

	void write_value(std::wostream& out, bool value)
	{
		out << (value ? L"true" : L"false");
	}

	void write_value(std::wostream& out, std::int64_t value)
	{
		out << value;
	}

	void write_value(std::wostream& out, std::uint8_t value)
	{
		out << static_cast<int>(value);
	}

	void write_value(std::wostream& out, std::uintptr_t value)
	{
		out << value;
	}

	void write_value(std::wostream& out, wchar_t value)
	{
		out << value;
	}

	void write_value(std::wostream& out, double value)
	{
		out << value;
	}

	void write_value(std::wostream& out, std::wstring_view value)
	{
		out << value;
	}

	template<typename TValue>
	TValue read_argument(FuncCallState& state);

	template<>
	bool read_argument<bool>(FuncCallState& state)
	{
		return state.get_boolean_argument(0);
	}

	template<>
	std::int64_t read_argument<std::int64_t>(FuncCallState& state)
	{
		return state.get_integer_argument(0);
	}

	template<>
	std::uint8_t read_argument<std::uint8_t>(FuncCallState& state)
	{
		return static_cast<std::uint8_t>(state.get_argument(0).as_integer());
	}

	template<>
	std::uintptr_t read_argument<std::uintptr_t>(FuncCallState& state)
	{
		return state.get_nint_argument(0);
	}

	template<>
	wchar_t read_argument<wchar_t>(FuncCallState& state)
	{
		return state.get_char_argument(0);
	}

	template<>
	double read_argument<double>(FuncCallState& state)
	{
		return state.get_float_argument(0);
	}

	template<>
	std::wstring_view read_argument<std::wstring_view>(FuncCallState& state)
	{
		return state.get_string_argument(0);
	}

	template<bool Stderr>
	void native_newline(FuncCallState&)
	{
		write_newline<Stderr>();
	}

	template<bool Stderr, bool Newline, typename TValue>
	void native_write(FuncCallState& state)
	{
		std::wostream& out = output_stream<Stderr>();
		write_value(out, read_argument<TValue>(state));
		if constexpr (Newline)
			out << std::endl;
	}

	template<bool Stderr, bool Newline, typename TValue>
	void native_write_nullable(FuncCallState& state)
	{
		if (!state.get_nullable_has_value(0))
		{
			write_null<Stderr, Newline>();
			return;
		}

		std::wostream& out = output_stream<Stderr>();
		ObjectInstance nullableValue = state.get_nullable_argument(0);
		TValue value{};
		std::memcpy(&value, nullableValue.get_memory(), sizeof(TValue));
		write_value(out, value);
		if constexpr (Newline)
			out << std::endl;
	}

	template<bool Stderr, bool Newline>
	void native_write_nullable_string(FuncCallState& state)
	{
		if (!state.get_nullable_has_value(0))
		{
			write_null<Stderr, Newline>();
			return;
		}

		std::wostream& out = output_stream<Stderr>();
		write_value(out, state.get_nullable_argument(0).as_string());
		if constexpr (Newline)
			out << std::endl;
	}

	template<bool Stderr, bool Newline>
	void write_printable(FuncCallState& state, ObjectInstance value)
	{
		if (value == nullptr)
		{
			write_null<Stderr, Newline>();
			return;
		}

		SymbolTable& table = state.get_vm().get_model().get_table();
		MethodSymbol* contract = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IPrintable_ToString));
		if (contract == nullptr)
		{
			state.get_vm().raise_runtime_exception(L"IPrintable.ToString is not available in this program image");
			return;
		}

		// the contract is a virtual member: the VM resolves the receiver's
		// implementation, so printing never looks a method up by name
		InvokeResult result = state.try_invoke_method(contract, { value });
		if (!result.is_ok())
		{
			state.propagate(result.get_exception());
			return;
		}

		std::wostream& out = output_stream<Stderr>();
		write_value(out, result.get_value().as_string());
		if constexpr (Newline)
			out << std::endl;
	}

	template<bool Stderr, bool Newline>
	void native_write_printable(FuncCallState& state)
	{
		write_printable<Stderr, Newline>(state, state.get_argument(0));
	}

	template<bool Stderr, bool Newline>
	void native_write_nullable_printable(FuncCallState& state)
	{
		if (!state.get_nullable_has_value(0))
		{
			write_null<Stderr, Newline>();
			return;
		}

		write_printable<Stderr, Newline>(state, state.get_nullable_argument(0));
	}

	bool read_line(std::wstring& outLine)
	{
		if (!std::getline(std::wcin, outLine))
			return false;

		if (!outLine.empty() && outLine.back() == L'\r')
			outLine.pop_back();

		return true;
	}

	void native_input(FuncCallState& state)
	{
		std::wcout.flush();
		std::wstring line;
		read_line(line);
		state.set_return_string(line);
	}

	void native_input_prompt(FuncCallState& state)
	{
		std::wcout << state.get_string_argument(0);
		std::wcout.flush();
		std::wstring line;
		read_line(line);
		state.set_return_string(line);
	}

	void native_input_or_null(FuncCallState& state)
	{
		std::wcout.flush();
		std::wstring line;
		if (!read_line(line))
		{
			state.set_return_empty_nullable();
			return;
		}

		state.set_return_nullable_string(true, line);
	}

	void native_input_or_null_prompt(FuncCallState& state)
	{
		std::wcout << state.get_string_argument(0);
		std::wcout.flush();
		std::wstring line;
		if (!read_line(line))
		{
			state.set_return_empty_nullable();
			return;
		}

		state.set_return_nullable_string(true, line);
	}

	void native_read_char(FuncCallState& state)
	{
		std::wcout.flush();
		wchar_t ch = L'\0';
		if (!std::wcin.get(ch))
		{
			state.set_return_empty_nullable();
			return;
		}

		state.set_return_nullable_char(true, ch);
	}

	void native_flush(FuncCallState&)
	{
		std::wcout.flush();
		std::wcerr.flush();
	}

	void native_clear(FuncCallState&)
	{
		std::wcout << L"\x1b[2J\x1b[H";
		std::wcout.flush();
	}

	void native_the_factory_mut_grow(FuncCallState& state)
	{
		state.set_return_boolean(true);
	}

	template<bool Stderr>
	void register_output_family(
		SymbolBuilder<NamespaceSymbol>& stdio,
		SymbolTable& table,
		std::wstring_view printName,
		std::wstring_view printlnName)
	{
		StructSymbol* voidType = table.get_void_primitive();
		StructSymbol* boolType = table.get_boolean_primitive();
		StructSymbol* intType = table.get_integer_primitive();
		StructSymbol* floatType = table.get_float_primitive();
		StructSymbol* charType = table.get_char_primitive();
		StructSymbol* byteType = table.get_byte_primitive();
		StructSymbol* nintType = table.get_nint_primitive();
		StructSymbol* stringType = table.get_string_primitive();
		StructSymbol* printableType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IPrintable));

		auto add_pair = [&](StructSymbol* paramType, FuncHandler printCb, FuncHandler printlnCb)
		{
			stdio.add_method(printName, voidType, LINK_STATIC)
				.add_parameter(L"value", paramType, EscapeContract::BORROWED_REFERENCE)
				.set_callback(printCb);

			stdio.add_method(printlnName, voidType, LINK_STATIC)
				.add_parameter(L"value", paramType, EscapeContract::BORROWED_REFERENCE)
				.set_callback(printlnCb);
		};

		auto add_nullable_pair = [&](StructSymbol* underlyingType, FuncHandler printCb, FuncHandler printlnCb)
		{
			add_pair(table.find_or_create_nullable_type(underlyingType), printCb, printlnCb);
		};

		stdio.add_method(printlnName, voidType, LINK_STATIC)
			.set_callback(&native_newline<Stderr>);

		add_pair(boolType, &native_write<Stderr, false, bool>, &native_write<Stderr, true, bool>);
		add_pair(intType, &native_write<Stderr, false, std::int64_t>, &native_write<Stderr, true, std::int64_t>);
		add_pair(floatType, &native_write<Stderr, false, double>, &native_write<Stderr, true, double>);
		add_pair(charType, &native_write<Stderr, false, wchar_t>, &native_write<Stderr, true, wchar_t>);
		add_pair(byteType, &native_write<Stderr, false, std::uint8_t>, &native_write<Stderr, true, std::uint8_t>);
		add_pair(nintType, &native_write<Stderr, false, std::uintptr_t>, &native_write<Stderr, true, std::uintptr_t>);
		add_pair(stringType, &native_write<Stderr, false, std::wstring_view>, &native_write<Stderr, true, std::wstring_view>);
		add_pair(printableType, &native_write_printable<Stderr, false>, &native_write_printable<Stderr, true>);

		add_nullable_pair(boolType, &native_write_nullable<Stderr, false, bool>, &native_write_nullable<Stderr, true, bool>);
		add_nullable_pair(intType, &native_write_nullable<Stderr, false, std::int64_t>, &native_write_nullable<Stderr, true, std::int64_t>);
		add_nullable_pair(floatType, &native_write_nullable<Stderr, false, double>, &native_write_nullable<Stderr, true, double>);
		add_nullable_pair(charType, &native_write_nullable<Stderr, false, wchar_t>, &native_write_nullable<Stderr, true, wchar_t>);
		add_nullable_pair(byteType, &native_write_nullable<Stderr, false, std::uint8_t>, &native_write_nullable<Stderr, true, std::uint8_t>);
		add_nullable_pair(nintType, &native_write_nullable<Stderr, false, std::uintptr_t>, &native_write_nullable<Stderr, true, std::uintptr_t>);
		add_nullable_pair(stringType, &native_write_nullable_string<Stderr, false>, &native_write_nullable_string<Stderr, true>);
		add_nullable_pair(printableType, &native_write_nullable_printable<Stderr, false>, &native_write_nullable_printable<Stderr, true>);
	}
}

namespace shard::interpreter
{
	void register_standard_library(SemanticModel& model)
	{
		SymbolTable& table = model.get_table();
		SymbolBuilder<NamespaceSymbol> stdio(table, L"stdio");

		StructSymbol* voidType = table.get_void_primitive();
		StructSymbol* boolType = table.get_boolean_primitive();
		StructSymbol* stringType = table.get_string_primitive();
		StructSymbol* nullableStringType = table.find_or_create_nullable_type(stringType);
		StructSymbol* nullableCharType = table.find_or_create_nullable_type(table.get_char_primitive());

		register_output_family<false>(stdio, table, L"print", L"println");
		register_output_family<true>(stdio, table, L"eprint", L"eprintln");

		stdio.add_method(L"input", stringType, LINK_STATIC)
			.set_callback(&native_input);

		stdio.add_method(L"input", stringType, LINK_STATIC)
			.add_parameter(L"prompt", stringType, EscapeContract::BORROWED_REFERENCE)
			.set_callback(&native_input_prompt);

		stdio.add_method(L"input_or_null", nullableStringType, LINK_STATIC)
			.set_callback(&native_input_or_null);

		stdio.add_method(L"input_or_null", nullableStringType, LINK_STATIC)
			.add_parameter(L"prompt", stringType, EscapeContract::BORROWED_REFERENCE)
			.set_callback(&native_input_or_null_prompt);

		stdio.add_method(L"read_char", nullableCharType, LINK_STATIC)
			.set_callback(&native_read_char);

		stdio.add_method(L"flush", voidType, LINK_STATIC)
			.set_callback(&native_flush);

		stdio.add_method(L"clear", voidType, LINK_STATIC)
			.set_callback(&native_clear);

		// What did you expect? Im a Factorio player.
		stdio.add_method(L"the_factory_mut_grow", boolType, LINK_STATIC)
			.set_callback(&native_the_factory_mut_grow);
	}
}
