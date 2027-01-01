#include "StandardLibrary.hpp"

#include <shard/libframework/FuncCallState.hpp>
#include <shard/runtime/VirtualMachine.hpp>
#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/StandardTypes.hpp>
#include <shard/semantic/SymbolBuilder.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>

#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <string_view>

using namespace shard;

namespace
{
	constexpr wchar_t FG_RED[] = L"\x1b[31m";
	constexpr wchar_t FG_BOLD_RED[] = L"\x1b[1;31m";
	constexpr wchar_t FG_YELLOW[] = L"\x1b[33m";
	constexpr wchar_t FG_CYAN[] = L"\x1b[36m";
	constexpr wchar_t FG_DARK_GRAY[] = L"\x1b[90m";
	constexpr wchar_t FG_WHITE[] = L"\x1b[97m";
	constexpr wchar_t ST_RESET[] = L"\x1b[0m";

	MethodSymbol* find_instance_method(StructSymbol* owner, std::wstring_view name)
	{
		if (owner == nullptr)
			return nullptr;

		for (MethodSymbol* method : owner->methods)
		{
			if (method != nullptr && method->get_name() == name)
				return method;
		}

		return nullptr;
	}

	MethodSymbol* find_property_getter(StructSymbol* owner, std::wstring_view name)
	{
		if (owner == nullptr)
			return nullptr;

		for (PropertySymbol* prop : owner->properties)
		{
			if (prop != nullptr && prop->get_name() == name)
				return prop->get_getter();
		}

		return nullptr;
	}

	bool invoke_helper(
		VirtualMachine& machine,
		FuncCallState* callState,
		MethodSymbol* method,
		std::span<const ObjectInstance> args,
		ObjectInstance& outValue)
	{
		if (method == nullptr)
			return false;

		if (callState != nullptr)
		{
			InvokeResult res = callState->try_invoke_method(method, args);

			if (!res.is_ok())
				return false;

			outValue = res.get_value();
			return true;
		}

		ObjectInstance exception = ObjectInstance::null();
		outValue = machine.try_invoke(method, args, exception);
		return exception == nullptr;
	}

	void write_exception_formatted(
		std::wostream& out,
		VirtualMachine& machine,
		FuncCallState* callState,
		ObjectInstance exception,
		bool unhandled,
		bool trailingNewline)
	{
		if (exception == nullptr)
		{
			if (unhandled)
				out << FG_BOLD_RED << L"Unhandled exception" << FG_DARK_GRAY << L": " << ST_RESET;

			out << L"<NULL?>";

			if (trailingNewline)
				out << std::endl;

			return;
		}

		SemanticModel& model = machine.get_model();
		SymbolTable& table = model.get_table();
		const TypeShape* shape = exception.get_concrete_shape();
		StructSymbol* typeSymbol = shape != nullptr ? shape->get_base_type() : nullptr;
		StructSymbol* throwableType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IThrowable));

		const bool isThrowable = typeSymbol != nullptr
			&& throwableType != nullptr
			&& model.is_assignable_to(throwableType, typeSymbol);

		if (unhandled)
			out << FG_BOLD_RED << L"Unhandled exception" << FG_DARK_GRAY << L": " << ST_RESET;

		if (!isThrowable)
		{
			const gmt::wstring text = machine.get_unhandled_message();

			if (!text.empty())
				out << FG_WHITE << text << ST_RESET;
			else if (typeSymbol != nullptr)
				out << FG_RED << typeSymbol->get_full_name() << ST_RESET;

			if (trailingNewline)
				out << std::endl;

			return;
		}

		const gmt::wstring typeName = typeSymbol->get_full_name();
		MethodSymbol* getMessage = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IThrowable_getMessage));
		MethodSymbol* getStackTrace = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IThrowable_getStackTrace));

		gmt::wstring messageText;
		ObjectInstance msgObj = ObjectInstance::null();

		if (invoke_helper(machine, callState, getMessage, std::span<const ObjectInstance>(&exception, 1), msgObj) && msgObj != nullptr)
		{
			const std::wstring_view msgView = msgObj.as_string();
			messageText.assign(msgView.data(), msgView.size());
		}

		out << (unhandled ? FG_RED : FG_BOLD_RED) << typeName << ST_RESET;

		if (!messageText.empty())
		{
			out << FG_DARK_GRAY << L": " << ST_RESET
				<< FG_WHITE << messageText << ST_RESET;
		}

		ObjectInstance traceObj = ObjectInstance::null();
		const bool hasTrace = invoke_helper(machine, callState, getStackTrace, std::span<const ObjectInstance>(&exception, 1), traceObj)
			&& traceObj != nullptr;

		if (hasTrace)
		{
			StructSymbol* traceType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackTrace));
			MethodSymbol* countGetter = find_property_getter(traceType, L"count");
			MethodSymbol* getName = find_instance_method(traceType, L"get_frame_name");
			MethodSymbol* getFile = find_instance_method(traceType, L"get_frame_file");
			MethodSymbol* getLine = find_instance_method(traceType, L"get_frame_line");

			ObjectInstance countObj = ObjectInstance::null();
			std::int64_t frameCount = 0;

			if (invoke_helper(machine, callState, countGetter, std::span<const ObjectInstance>(&traceObj, 1), countObj) && countObj != nullptr)
				frameCount = countObj.as_integer();

			const TypeShape* intShape = machine.get_pragmatic().find_or_create_type_shape(model, table.get_integer_primitive());

			for (std::int64_t i = 0; i < frameCount; ++i)
			{
				ObjectInstance idxArg(intShape, reinterpret_cast<std::byte*>(&i));

				ObjectInstance nameObj = ObjectInstance::null();
				ObjectInstance fileObj = ObjectInstance::null();
				ObjectInstance lineObj = ObjectInstance::null();

				const ObjectInstance args[2] = { traceObj, idxArg };
				gmt::wstring frameName = L"<unknown>";
				gmt::wstring frameFile;
				std::int64_t frameLine = 0;

				if (invoke_helper(machine, callState, getName, std::span<const ObjectInstance>(args, 2), nameObj) && nameObj != nullptr)
				{
					const std::wstring_view sv = nameObj.as_string();
					frameName.assign(sv.data(), sv.size());
				}

				if (invoke_helper(machine, callState, getFile, std::span<const ObjectInstance>(args, 2), fileObj) && fileObj != nullptr)
				{
					const std::wstring_view sv = fileObj.as_string();
					frameFile.assign(sv.data(), sv.size());
				}

				if (invoke_helper(machine, callState, getLine, std::span<const ObjectInstance>(args, 2), lineObj) && lineObj != nullptr)
					frameLine = lineObj.as_integer();

				out << L'\n'
					<< FG_DARK_GRAY << L"    at " << ST_RESET
					<< FG_YELLOW << frameName << ST_RESET;

				if (!frameFile.empty() && frameLine > 0)
				{
					out << FG_DARK_GRAY << L" (" << ST_RESET
						<< FG_CYAN << frameFile << ST_RESET
						<< FG_DARK_GRAY << L':' << ST_RESET
						<< FG_WHITE << frameLine << ST_RESET
						<< FG_DARK_GRAY << L')' << ST_RESET;
				}
				else if (frameLine > 0)
				{
					out << FG_DARK_GRAY << L" (line " << ST_RESET
						<< FG_WHITE << frameLine << ST_RESET
						<< FG_DARK_GRAY << L')' << ST_RESET;
				}
			}
		}

		if (trailingNewline)
			out << std::endl;
	}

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

		SemanticModel& model = state.get_vm().get_model();
		SymbolTable& table = model.get_table();
		const TypeShape* shape = value.get_concrete_shape();
		StructSymbol* valueType = shape != nullptr ? shape->get_base_type() : nullptr;
		StructSymbol* throwableType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IThrowable));

		if (valueType != nullptr && throwableType != nullptr && model.is_assignable_to(throwableType, valueType))
		{
			write_exception_formatted(output_stream<Stderr>(), state.get_vm(), &state, value, false, Newline);
			return;
		}

		MethodSymbol* contract = static_cast<MethodSymbol*>(table.get_standard_type(StandardTypes::IPrintable_ToString));
		if (contract == nullptr)
		{
			state.get_vm().raise_runtime_exception(L"IPrintable.to_string is not available in this program image");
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
	void native_write_exception(FuncCallState& state)
	{
		ObjectInstance value = state.get_argument(0);

		if (value == nullptr)
		{
			write_null<Stderr, Newline>();
			return;
		}

		write_exception_formatted(output_stream<Stderr>(), state.get_vm(), &state, value, false, Newline);
	}

	template<bool Stderr, bool Newline>
	void native_write_nullable_exception(FuncCallState& state)
	{
		if (!state.get_nullable_has_value(0))
		{
			write_null<Stderr, Newline>();
			return;
		}

		write_exception_formatted(output_stream<Stderr>(), state.get_vm(), &state, state.get_nullable_argument(0), false, Newline);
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
		StructSymbol* throwableType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IThrowable));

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
		add_pair(throwableType, &native_write_exception<Stderr, false>, &native_write_exception<Stderr, true>);
		add_pair(printableType, &native_write_printable<Stderr, false>, &native_write_printable<Stderr, true>);

		add_nullable_pair(boolType, &native_write_nullable<Stderr, false, bool>, &native_write_nullable<Stderr, true, bool>);
		add_nullable_pair(intType, &native_write_nullable<Stderr, false, std::int64_t>, &native_write_nullable<Stderr, true, std::int64_t>);
		add_nullable_pair(floatType, &native_write_nullable<Stderr, false, double>, &native_write_nullable<Stderr, true, double>);
		add_nullable_pair(charType, &native_write_nullable<Stderr, false, wchar_t>, &native_write_nullable<Stderr, true, wchar_t>);
		add_nullable_pair(byteType, &native_write_nullable<Stderr, false, std::uint8_t>, &native_write_nullable<Stderr, true, std::uint8_t>);
		add_nullable_pair(nintType, &native_write_nullable<Stderr, false, std::uintptr_t>, &native_write_nullable<Stderr, true, std::uintptr_t>);
		add_nullable_pair(stringType, &native_write_nullable_string<Stderr, false>, &native_write_nullable_string<Stderr, true>);
		add_nullable_pair(throwableType, &native_write_nullable_exception<Stderr, false>, &native_write_nullable_exception<Stderr, true>);
		add_nullable_pair(printableType, &native_write_nullable_printable<Stderr, false>, &native_write_nullable_printable<Stderr, true>);
	}
}

namespace shard::interpreter
{
	void write_exception_pretty(
		std::wostream& out,
		VirtualMachine& machine,
		ObjectInstance exception,
		bool unhandled,
		bool trailingNewline)
	{
		write_exception_formatted(out, machine, nullptr, exception, unhandled, trailingNewline);
	}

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
		stdio.add_method(L"the_factory_must_grow", boolType, LINK_STATIC)
			.set_callback([](FuncCallState& state) { state.set_return_boolean(true); });
	}
}
