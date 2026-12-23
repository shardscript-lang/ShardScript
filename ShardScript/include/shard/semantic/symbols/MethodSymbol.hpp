#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/ReferenceContract.hpp>
#include <shard/semantic/MethodEffectSummary.hpp>
#include <shard/semantic/symbols/MemberSymbol.hpp>

#include <gmt/Arena.hpp>
#include <gmt/Containers.hpp>
#include <gmt/Ref.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace shard
{
	class StructSymbol;
	class TypeParameterSymbol;
	class ParameterSymbol;
	class FrameLayout;
	class PragmaticModel;

	enum class CallingConvention
	{
		None,			// Unknown or unresolved calling convention. VM treats that as panic and halts immidietly
		Managed,		// Managed bytecode calling convention. VM expects symbol to contain offset of starting opcode for th program
		NativeSync,		// Native synchronous callback accepting FuncCallState
		NativeAsync,	// Native asynchronous callback accepting AsyncFuncCallState
		CDecl,			// Direct C ABI function pointer with a typed scalar signature (no FuncCallState marshaling)
	};

	enum class DirectCallSignature : std::uint8_t
	{
		None = 0,
		FloatToFloat,
		FloatFloatToFloat,
		FloatFloatFloatToFloat,
		IntToInt,
		IntIntToInt,
		IntIntIntToInt,
		FloatToInt,
		FloatToBool,
		FloatFloatToBool,
		IntToBool,
	};

	class SHARD_API MethodSymbol : public MemberSymbol
	{
		void* m_functionPointer = nullptr;
		StructSymbol* m_returnType = nullptr;
		gmt::vector<TypeParameterSymbol*> m_typeParameters;
		gmt::vector<ParameterSymbol*> m_parameters;

		gmt::unique_ptr<MethodEffectSummary> m_effectSummary;

		std::uint64_t m_cachedLayoutModelId = 0;
		FrameLayout* m_cachedLayout = nullptr;

		CallingConvention m_callingConvention = CallingConvention::None;
		EscapeContract m_instanceEscapeContract = EscapeContract::GLOBAL;

		bool m_isVirtual = false;
		bool m_isAsync = false;
		bool m_effectsComputed = false;
		DirectCallSignature m_directSignature = DirectCallSignature::None;

		friend class PragmaticModel;

	public:
		MethodSymbol(std::wstring_view name, SyntaxSymbol* parent);
		MethodSymbol(gmt::StringReference name, SyntaxSymbol* parent);
		virtual ~MethodSymbol() = default;

		MethodSymbol(const MethodSymbol& other) = delete;
		MethodSymbol& operator=(const MethodSymbol& other) = delete;

		MethodSymbol(MethodSymbol&& other) = delete;
		MethodSymbol& operator=(MethodSymbol&& other) = delete;

		CallingConvention get_calling_convention() const;
		void set_calling_convention(CallingConvention calling_convention);

		DirectCallSignature get_direct_signature() const;
		void set_direct_signature(DirectCallSignature signature);

		void* get_function_pointer() const;
		void set_function_pointer(void* function_pointer);

		StructSymbol* get_return_type() const;
		void set_return_type(StructSymbol* return_type);

		const gmt::vector<TypeParameterSymbol*>& get_type_parameters() const;
		const gmt::vector<ParameterSymbol*>& get_parameters() const;

		bool get_is_virtual() const;
		void set_is_virtual(bool is_virtual);

		bool get_is_async() const;
		void set_is_async(bool is_async);

		EscapeContract get_instance_escape_contract() const;
		void set_instance_escape_contract(EscapeContract escapeContract);


		MethodEffectSummary& get_effect_summary();
		const MethodEffectSummary& get_effect_summary() const;

		bool get_effects_computed() const;
		void set_effects_computed(bool effects_computed);

		bool is_method() const override;
		void on_symbol_declared(SyntaxSymbol* symbol) override;

	protected:
		MethodSymbol(std::wstring_view name, const SyntaxKind kind, SyntaxSymbol* parent);
		MethodSymbol(gmt::StringReference name, const SyntaxKind kind, SyntaxSymbol* parent);
	};
}
