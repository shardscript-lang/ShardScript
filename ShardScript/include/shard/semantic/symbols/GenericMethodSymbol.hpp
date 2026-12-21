#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>

#include <gmt/Arena.hpp>
#include <gmt/Ref.hpp>
#include <gmt/SmallVector.hpp>

#include <span>

namespace shard
{
	class StructSymbol;

	class SHARD_API GenericMethodSymbol final : public MethodSymbol
	{
		MethodSymbol* m_underlayingMethod = nullptr;
		gmt::small_vector<StructSymbol*, 4> m_typeArguments;

	public:
		GenericMethodSymbol(MethodSymbol* underlaying_method, SyntaxSymbol* parent);
		virtual ~GenericMethodSymbol() = default;

		GenericMethodSymbol(const GenericMethodSymbol& other) = delete;
		GenericMethodSymbol& operator=(const GenericMethodSymbol& other) = delete;

		GenericMethodSymbol(GenericMethodSymbol&& other) = delete;
		GenericMethodSymbol& operator=(GenericMethodSymbol&& other) = delete;

		MethodSymbol* get_underlaying_method() const;

		bool get_is_generic_instantiation() const override;
		const gmt::vector<ParameterSymbol*>& get_parameters() const override;

		std::span<StructSymbol* const> get_type_arguments() const;
		void set_type_arguments(std::span<StructSymbol* const> type_arguments);
	};
}
