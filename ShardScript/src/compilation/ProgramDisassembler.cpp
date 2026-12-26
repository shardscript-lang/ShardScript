#include <shard/compilation/ProgramDisassembler.hpp>
#include <shard/compilation/ByteCodeDecoder.hpp>
#include <shard/compilation/OperationCode.hpp>
#include <shard/compilation/VirtualProgramImage.hpp>

#include <shard/ApplicationDomain.hpp>

#include <shard/parsing/nodes/members/FunctionDeclarationSyntax.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SyntaxSymbol.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>
#include <gmt/InlineVector.hpp>

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

using namespace shard;

namespace
{
	void write_hex_offset(std::wostream& out, std::size_t offset)
	{
		const auto oldFlags = out.flags();
		const auto oldFill = out.fill(L'0');
		out << std::hex << std::uppercase << std::setw(4) << offset;
		out.fill(oldFill);
		out.flags(oldFlags);
	}

	void write_symbol_name(std::wostream& out, SyntaxSymbol* symbol)
	{
		if (symbol == nullptr)
		{
			out << L"null";
			return;
		}

		out << symbol->get_name();
	}

	void disassemble_instruction(std::wostream& out, OpCode op, ByteCodeDecoder& decoder)
	{
		const std::size_t currentOffset = decoder.index();

		std::wostringstream line;
		line << L"SS_";
		write_hex_offset(line, currentOffset);
		line << L":";

		gmt::wstring opcode;
		std::wostringstream args;

		switch (op)
		{
			case OpCode::NOP:                       opcode = L"nop"; break;
			case OpCode::HALT:                      opcode = L"halt"; break;
			case OpCode::POP:                       opcode = L"pop"; break;
			case OpCode::LOADCONST_NULL:            opcode = L"load_const_null"; break;
			case OpCode::DUP:                       opcode = L"dup"; break;
			case OpCode::RETURN:                    opcode = L"return"; break;
			case OpCode::THROW:                     opcode = L"throw"; break;

			case OpCode::MATH_ADDITION:             opcode = L"math_add"; break;
			case OpCode::MATH_SUBTRACT:             opcode = L"math_sub"; break;
			case OpCode::MATH_MULTIPLY:             opcode = L"math_mul"; break;
			case OpCode::MATH_DIVISION:             opcode = L"math_div"; break;
			case OpCode::MATH_MODULO:               opcode = L"math_mod"; break;
			case OpCode::MATH_POWER:                opcode = L"math_pow"; break;
			case OpCode::MATH_NEGATIVE:             opcode = L"math_neg"; break;
			case OpCode::MATH_SHL:                  opcode = L"math_shl"; break;
			case OpCode::MATH_SHR:                  opcode = L"math_shr"; break;
			case OpCode::MATH_OR:                   opcode = L"math_or"; break;
			case OpCode::MATH_AND:                  opcode = L"math_and"; break;

			case OpCode::COMPARE_EQUAL:             opcode = L"compare_equal"; break;
			case OpCode::COMPARE_NOTEQUAL:          opcode = L"compare_not_equal"; break;
			case OpCode::COMPARE_LESS:              opcode = L"compare_less"; break;
			case OpCode::COMPARE_LESS_OR_EQUAL:     opcode = L"compare_less_or_equal"; break;
			case OpCode::COMPARE_GREATER:           opcode = L"compare_greater"; break;
			case OpCode::COMPARE_GREATER_OR_EQUAL:  opcode = L"compare_greater_or_equal"; break;

			case OpCode::LOGICAL_NOT:               opcode = L"logical_not"; break;
			case OpCode::LOGICAL_AND:               opcode = L"logical_and"; break;
			case OpCode::LOGICAL_OR:                opcode = L"logical_or"; break;

			case OpCode::LOADARRAYELEMENT:          opcode = L"load_array_element"; break;
			case OpCode::STOREARRAYELEMENT:         opcode = L"store_array_element"; break;
			case OpCode::ARRAYLENGTH:               opcode = L"array_length"; break;

			case OpCode::LEAVE_TRY:                 opcode = L"leave_try"; break;
			case OpCode::RETHROW:                   opcode = L"rethrow"; break;
			case OpCode::END_CATCH:                 opcode = L"end_catch"; break;
			case OpCode::LOAD_CURRENT_EXCEPTION:    opcode = L"load_current_exception"; break;
			case OpCode::STORE_CURRENT_EXCEPTION:   opcode = L"store_current_exception"; break;
			case OpCode::DEFER_BREAK:               opcode = L"defer_break"; break;

			case OpCode::LOADCONST_BOOLEAN:
			{
				opcode = L"load_const_bool";
				args << (decoder.absorb_boolean() ? L"true" : L"false");
				break;
			}

			case OpCode::LOADCONST_INTEGER8:
			{
				opcode = L"load_const_int8";
				const auto value = static_cast<std::int8_t>(decoder.absorb_uint8());
				args << static_cast<std::int32_t>(value);
				break;
			}

			case OpCode::LOADCONST_INTEGER64:
			{
				opcode = L"load_const_int64";
				args << decoder.absorb_int64();
				break;
			}

			case OpCode::LOADCONST_NATIVE_INTEGER:
			{
				opcode = L"load_const_nint";
				args << decoder.absorb_int_ptr();
				break;
			}

			case OpCode::LOADCONST_RATIONAL64:
			{
				opcode = L"load_const_float64";
				args << decoder.absorb_float64();
				break;
			}

			case OpCode::LOADCONST_CHAR:
			{
				opcode = L"load_const_char";
				const wchar_t ch = decoder.absorb_char16();
				args << L"'" << ch << L"'";
				break;
			}

			case OpCode::LOADCONST_STRING:
			{
				opcode = L"load_const_string";
				const std::uint32_t literal = decoder.absorb_uint32();
				args << L"literal[" << literal << L"]";
				break;
			}

			case OpCode::LOAD_LOCAL:
			{
				opcode = L"load_local";
				args << decoder.absorb_variable_slot();
				break;
			}

			case OpCode::STORE_LOCAL:
			{
				opcode = L"store_local";
				args << decoder.absorb_variable_slot();
				break;
			}

			case OpCode::LOAD_ARG:
			{
				opcode = L"load_arg";
				args << decoder.absorb_variable_slot();
				break;
			}

			case OpCode::STORE_ARG:
			{
				opcode = L"store_arg";
				args << decoder.absorb_variable_slot();
				break;
			}

			case OpCode::LOAD_SLOT_ADDR:
			{
				opcode = L"load_slot_addr";
				args << decoder.absorb_variable_slot();
				break;
			}

			case OpCode::JUMP:
			{
				opcode = L"jump";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::JUMP_FALSE:
			{
				opcode = L"jump_false";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::JUMP_TRUE:
			{
				opcode = L"jump_true";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::JUMP_NULL:
			{
				opcode = L"jump_null";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::LOAD_LOCAL_PAIR:
			{
				opcode = L"load_local_pair";
				const std::uint16_t a = decoder.absorb_uint16();
				const std::uint16_t b = decoder.absorb_uint16();
				args << a << L", " << b;
				break;
			}

			case OpCode::LOAD_LOCAL_FIELD:
			{
				opcode = L"load_local_field";
				const std::uint16_t local = decoder.absorb_uint16();
				const std::uint32_t field = decoder.absorb_uint32();
				args << local << L", slot_" << field;
				break;
			}

			case OpCode::ADD_STORE_LOCAL:
			{
				opcode = L"add_store_local";
				args << decoder.absorb_uint16();
				break;
			}

			case OpCode::JUMP_FALSE_EQUAL:
			case OpCode::JUMP_FALSE_NOTEQUAL:
			case OpCode::JUMP_FALSE_GREATER:
			case OpCode::JUMP_FALSE_GREATER_OR_EQUAL:
			case OpCode::JUMP_FALSE_LESS:
			case OpCode::JUMP_FALSE_LESS_OR_EQUAL:
			{
				switch (op)
				{
					case OpCode::JUMP_FALSE_EQUAL:             opcode = L"jump_false_eq"; break;
					case OpCode::JUMP_FALSE_NOTEQUAL:          opcode = L"jump_false_ne"; break;
					case OpCode::JUMP_FALSE_GREATER:           opcode = L"jump_false_gt"; break;
					case OpCode::JUMP_FALSE_GREATER_OR_EQUAL:  opcode = L"jump_false_ge"; break;
					case OpCode::JUMP_FALSE_LESS:              opcode = L"jump_false_lt"; break;
					case OpCode::JUMP_FALSE_LESS_OR_EQUAL:     opcode = L"jump_false_le"; break;
					default: break;
				}
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::JUMP_TABLE:
			{
				opcode = L"jump_table";
				const std::uint32_t count = decoder.absorb_uint32();
				args << count << L" [";
				for (std::uint32_t i = 0; i < count; ++i)
				{
					if (i > 0)
						args << L", ";

					args << L"SS_";
					write_hex_offset(args, decoder.absorb_jump());
				}

				args << L"]";
				break;
			}

			case OpCode::ENTER_TRY:
			{
				opcode = L"enter_try";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::DEFER:
			{
				opcode = L"defer";
				args << L"SS_";
				write_hex_offset(args, decoder.absorb_jump());
				break;
			}

			case OpCode::DEFER_DRAIN:
			{
				opcode = L"defer_drain";
				args << decoder.absorb_jump();
				break;
			}

			case OpCode::ALLOC_HEAP:
			{
				opcode = L"alloc_heap";
				write_symbol_name(args, decoder.absorb_symbol());
				break;
			}

			case OpCode::NEWDELEGATE:
			{
				opcode = L"new_delegate";
				write_symbol_name(args, decoder.absorb_delegate_type_symbol());
				args << L" ";
				write_symbol_name(args, decoder.absorb_method_symbol());
				break;
			}

			case OpCode::LOADFIELD:
			{
				opcode = L"load_field";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::STOREFIELD:
			{
				opcode = L"store_field";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::SET_FIELD_SCALAR:
			{
				opcode = L"set_field_scalar";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::INIT_FIELD_PTR:
			{
				opcode = L"init_field_ptr";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::SET_FIELD_NULL:
			{
				opcode = L"set_field_null";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::SET_FIELD_PTR:
			{
				opcode = L"set_field_ptr";
				args << L"slot_" << decoder.absorb_field_slot();
				break;
			}

			case OpCode::FINALIZE:
			{
				opcode = L"finalize";
				break;
			}

			case OpCode::LOADSTATICFIELD:
			{
				opcode = L"load_static_field";
				write_symbol_name(args, decoder.absorb_field_symbol());
				break;
			}

			case OpCode::LOADENUMFIELD:
			{
				opcode = L"load_enum_field";
				write_symbol_name(args, decoder.absorb_field_symbol());
				break;
			}

			case OpCode::STORESTATICFIELD:
			{
				opcode = L"store_static_field";
				write_symbol_name(args, decoder.absorb_field_symbol());
				break;
			}

			case OpCode::NEWARRAY:
			{
				opcode = L"new_array";
				write_symbol_name(args, decoder.absorb_array_symbol());
				break;
			}

			case OpCode::NEWARRAY_DYNAMIC:
			{
				opcode = L"new_array_dynamic";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::CREATERANGE:
			{
				opcode = L"create_range";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::LOAD_TYPEARGUMENT:
			{
				opcode = L"load_type_argument";
				const std::uint16_t index = decoder.absorb_uint16();
				args << index << L" (";
				write_symbol_name(args, decoder.absorb_type_symbol());
				args << L")";
				break;
			}

			case OpCode::CALLMETHODSYMBOL:
			{
				opcode = L"call_method";
				write_symbol_name(args, decoder.absorb_method_symbol());

				const std::uint32_t interfaceSlot = decoder.absorb_uint32();
				if (interfaceSlot != DirectCallSlot)
					args << L" [slot " << interfaceSlot << L"]";

				args << L" [ret " << decoder.absorb_uint16() << L"]";
				break;
			}

			case OpCode::CALL_METHOD_INTO:
			{
				opcode = L"call_method_into";
				write_symbol_name(args, decoder.absorb_method_symbol());
				args << L" " << decoder.absorb_uint16();
				break;
			}

			case OpCode::RETURN_PLACED:
			{
				opcode = L"return_placed";
				break;
			}

			case OpCode::AWAIT:
			{
				opcode = L"await";
				break;
			}

			case OpCode::IS_NOT_NULL:
			{
				opcode = L"is_not_null";
				break;
			}

			case OpCode::ASSERT_NONNULL:
			{
				opcode = L"assert_nonnull";
				break;
			}

			case OpCode::CALLDELEGATE:
			{
				opcode = L"call_delegate";
				write_symbol_name(args, decoder.absorb_delegate_type_symbol());
				break;
			}

			case OpCode::ISINSTANCE:
			{
				opcode = L"is_instance";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::CAST_AS:
			{
				opcode = L"cast_as";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::CAST:
			{
				opcode = L"cast";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::CASTPRIMITIVE:
			{
				opcode = L"cast_primitive";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			case OpCode::LOAD_DEFAULT:
			{
				opcode = L"load_default";
				write_symbol_name(args, decoder.absorb_type_symbol());
				break;
			}

			default:
			{
				opcode = L"unknown";
				args << L"0x" << std::hex << static_cast<std::uint16_t>(op);
				break;
			}
		}

		out << std::setw(9) << std::left << line.str();
		out << std::setw(24) << std::right << opcode << L" ";

		if (!args.str().empty())
			out << args.str();

		out << L"\n";
	}
}

void ProgramDisassembler::disassemble_method(std::wostream& out, MethodSymbol* method)
{
	const BytecodeSection& text = m_domain.get_program().get_text_section();
	const std::size_t start = reinterpret_cast<std::size_t>(method->get_function_pointer());

	out << L"; ============================================================\n";
	out << L";  DISASSEMBLY: " << method->get_name();
	out << L"\n";
	out << L"; ============================================================\n";
	out << L"; Offset                   Opcode Arguments\n";
	out << L"; ------ ------------------------ -----------------------------------------\n";

	ByteCodeDecoder decoder(text, start);
	while (!decoder.is_eof())
	{
		const OpCode op = decoder.absorb_opcode();
		disassemble_instruction(out, op, decoder);

		if (op == OpCode::RETURN)
			break;
	}

	out << L"; --- DISASSEMBLY END ---\n\n";
}

template<typename T>
inline T* ProgramDisassembler::lookup_symbol(const SyntaxNode* node)
{
	return static_cast<T*>(m_domain.get_semantic_model().get_table().lookup_symbol(node));
}

void ProgramDisassembler::disassemble(std::wostream& out)
{
	if (m_foundMethods.empty())
	{
		m_foundMethods.clear();
		for (const TranslationUnitSyntax* unit : m_domain.get_semantic_model().get_tree().get_units())
			visit_translation_unit(unit);
	}

	MethodSymbol* entryPoint = m_domain.get_program().get_entry_point();
	if (entryPoint != nullptr)
	{
		disassemble_method(out, entryPoint);
	}

	for (MethodSymbol* method : m_foundMethods)
	{
		if (method == nullptr)
			continue;

		std::size_t start = reinterpret_cast<std::size_t>(method->get_function_pointer());
		if (start >= m_domain.get_program().get_text_section().size())
			continue;

		disassemble_method(out, method);
	}
}

ProgramDisassembler::ProgramDisassembler(const ApplicationDomain& domain)
	: m_domain(domain), m_foundMethods()
{
}

void ProgramDisassembler::visit_function_declaration(const FunctionDeclarationSyntax* node)
{
	MethodSymbol* method = lookup_symbol<MethodSymbol>(node);
	if (method != nullptr && method != m_domain.get_program().get_entry_point())
	{
		auto start = reinterpret_cast<std::size_t>(method->get_function_pointer());
		auto it = std::lower_bound(
			m_foundMethods.begin(), m_foundMethods.end(), start,
			[&](MethodSymbol* methodF, std::size_t) -> bool
			{
				std::size_t startF = reinterpret_cast<std::size_t>(methodF->get_function_pointer());
				return startF < start;
			}
		);

		m_foundMethods.insert(it, method);
	}

	SyntaxVisitor::visit_function_declaration(node);
}

void ProgramDisassembler::visit_accessor_declaration(const AccessorDeclarationSyntax* node)
{
	SyntaxVisitor::visit_accessor_declaration(node);
}

void ProgramDisassembler::visit_constructor_declaration(const ConstructorDeclarationSyntax* node)
{
	SyntaxVisitor::visit_constructor_declaration(node);
}

void ProgramDisassembler::visit_destructor_declaration(const DestructorDeclarationSyntax* node)
{
	SyntaxVisitor::visit_destructor_declaration(node);
}

void ProgramDisassembler::visit_operator_declaration(const OperatorDeclarationSyntax* node)
{
	SyntaxVisitor::visit_operator_declaration(node);
}

void ProgramDisassembler::visit_lambda_expression(const LambdaExpressionSyntax* node)
{
	SyntaxVisitor::visit_lambda_expression(node);
}
