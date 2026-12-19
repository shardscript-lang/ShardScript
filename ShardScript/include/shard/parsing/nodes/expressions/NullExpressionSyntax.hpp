#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/SyntaxToken.hpp>

#include <shard/parsing/nodes/ExpressionSyntax.hpp>
#include <shard/parsing/nodes/TypeSyntax.hpp>

namespace shard
{
	class SHARD_API NullExpressionSyntax final : public ExpressionSyntax
	{
		SyntaxToken m_nullKeyword;
		TypeSyntax* m_type = nullptr;

	public:
		NullExpressionSyntax(SyntaxNode* parent);
		virtual ~NullExpressionSyntax() = default;

		SyntaxToken get_null_keyword() const;
		const TypeSyntax* get_type() const;

		void set_null_keyword(const SyntaxToken& token);
		void set_type(TypeSyntax* type);

		TextLocation get_location() const override;
		void accept(SyntaxVisitor& visitor) const override;
	};
}
