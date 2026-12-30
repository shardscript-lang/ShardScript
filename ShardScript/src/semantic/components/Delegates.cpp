#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <array>
#include <cstddef>

using namespace shard;

namespace
{
	constexpr std::size_t MAX_DELEGATE_ARITY = 12;

	constexpr std::array<const wchar_t*, MAX_DELEGATE_ARITY> TYPE_PARAM_NAMES =
	{
		L"T1", L"T2", L"T3", L"T4", L"T5", L"T6",
		L"T7", L"T8", L"T9", L"T10", L"T11", L"T12",
	};

	constexpr std::array<const wchar_t*, MAX_DELEGATE_ARITY> ARG_NAMES =
	{
		L"arg1", L"arg2", L"arg3", L"arg4", L"arg5", L"arg6",
		L"arg7", L"arg8", L"arg9", L"arg10", L"arg11", L"arg12",
	};

	constexpr std::array<StandardTypes, MAX_DELEGATE_ARITY> ACTION_SLOTS =
	{
		StandardTypes::Action_1,
		StandardTypes::Action_2,
		StandardTypes::Action_3,
		StandardTypes::Action_4,
		StandardTypes::Action_5,
		StandardTypes::Action_6,
		StandardTypes::Action_7,
		StandardTypes::Action_8,
		StandardTypes::Action_9,
		StandardTypes::Action_10,
		StandardTypes::Action_11,
		StandardTypes::Action_12,
	};

	constexpr std::array<StandardTypes, MAX_DELEGATE_ARITY + 1> FUNC_SLOTS =
	{
		StandardTypes::Func_0,
		StandardTypes::Func_1,
		StandardTypes::Func_2,
		StandardTypes::Func_3,
		StandardTypes::Func_4,
		StandardTypes::Func_5,
		StandardTypes::Func_6,
		StandardTypes::Func_7,
		StandardTypes::Func_8,
		StandardTypes::Func_9,
		StandardTypes::Func_10,
		StandardTypes::Func_11,
		StandardTypes::Func_12,
	};

	constexpr std::array<StandardTypes, MAX_DELEGATE_ARITY> PREDICATE_SLOTS =
	{
		StandardTypes::Predicate_1,
		StandardTypes::Predicate_2,
		StandardTypes::Predicate_3,
		StandardTypes::Predicate_4,
		StandardTypes::Predicate_5,
		StandardTypes::Predicate_6,
		StandardTypes::Predicate_7,
		StandardTypes::Predicate_8,
		StandardTypes::Predicate_9,
		StandardTypes::Predicate_10,
		StandardTypes::Predicate_11,
		StandardTypes::Predicate_12,
	};
}

void SymbolTable::resolve_delegates()
{
	// ---- Action (0..12 parameters -> void) ---------------------------------
	// Non-generic Action is declared first so bare `Action` resolves to arity 0,
	// while `Action<T1, ...>` resolves to the matching arity via find_type_with_arity.
	{
		SymbolBuilder<DelegateTypeSymbol> builder(*this, L"Action", m_void, m_rootNamespace);
		builder.get()->set_accesibility(ACS_PUBLIC);
		set_standard_type(StandardTypes::AsyncAction, builder.get());
	}

	for (std::size_t arity = 1; arity <= MAX_DELEGATE_ARITY; ++arity)
	{
		SymbolBuilder<DelegateTypeSymbol> builder(*this, L"Action", m_void, m_rootNamespace);
		builder.get()->set_accesibility(ACS_PUBLIC);

		for (std::size_t i = 0; i < arity; ++i)
		{
			const wchar_t* typeName = arity == 1 ? L"T" : TYPE_PARAM_NAMES[i];
			const wchar_t* paramName = arity == 1 ? L"arg" : ARG_NAMES[i];

			TypeParameterSymbol* typeParam = builder.add_type_parameter(typeName).get();
			builder.add_parameter(paramName, typeParam);
		}

		set_standard_type(ACTION_SLOTS[arity - 1], builder.get());
	}

	// ---- Func (0..12 parameters -> TResult) --------------------------------
	for (std::size_t paramCount = 0; paramCount <= MAX_DELEGATE_ARITY; ++paramCount)
	{
		SymbolBuilder<DelegateTypeSymbol> builder(*this, L"Func", m_void, m_rootNamespace);
		builder.get()->set_accesibility(ACS_PUBLIC);

		for (std::size_t i = 0; i < paramCount; ++i)
		{
			const wchar_t* typeName = paramCount == 1 ? L"T" : TYPE_PARAM_NAMES[i];
			const wchar_t* paramName = paramCount == 1 ? L"arg" : ARG_NAMES[i];

			TypeParameterSymbol* typeParam = builder.add_type_parameter(typeName).get();
			builder.add_parameter(paramName, typeParam);
		}

		TypeParameterSymbol* resultParam = builder.add_type_parameter(L"TResult").get();
		builder.get()->set_return_type(resultParam);

		set_standard_type(FUNC_SLOTS[paramCount], builder.get());
	}

	// ---- Predicate (1..12 parameters -> bool) ------------------------------
	for (std::size_t arity = 1; arity <= MAX_DELEGATE_ARITY; ++arity)
	{
		SymbolBuilder<DelegateTypeSymbol> builder(*this, L"Predicate", m_boolean, m_rootNamespace);
		builder.get()->set_accesibility(ACS_PUBLIC);

		for (std::size_t i = 0; i < arity; ++i)
		{
			const wchar_t* typeName = arity == 1 ? L"T" : TYPE_PARAM_NAMES[i];
			const wchar_t* paramName = arity == 1 ? L"obj" : ARG_NAMES[i];

			TypeParameterSymbol* typeParam = builder.add_type_parameter(typeName).get();
			builder.add_parameter(paramName, typeParam);
		}

		set_standard_type(PREDICATE_SLOTS[arity - 1], builder.get());
	}
}
