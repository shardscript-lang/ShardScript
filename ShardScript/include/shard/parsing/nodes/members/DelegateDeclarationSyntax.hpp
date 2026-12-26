#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/SyntaxToken.hpp>

#include <shard/parsing/nodes/TypeDeclarationSyntax.hpp>
#include <shard/parsing/nodes/TypeSyntax.hpp>
#include <shard/parsing/nodes/lists/ParametersListSyntax.hpp>

#include <gmt/Ref.hpp>

namespace shard
{
	class SHARD_API DelegateDeclarationSyntax final : public TypeDeclarationSyntax
	{
		ParametersListSyntax* m_parametersList = nullptr;
		TypeSyntax* m_returnType = nullptr;

	public:
		DelegateDeclarationSyntax(SyntaxNode* parent);
		virtual ~DelegateDeclarationSyntax() = default;

		const ParametersListSyntax* get_parameters_list() const;
		const TypeSyntax* get_return_type() const;

		void set_parameters_list(ParametersListSyntax* parametersList);
		void set_return_type(TypeSyntax* returnType);

		TextLocation get_location() const override;
		void accept(SyntaxVisitor& visitor) const override;
	};
}