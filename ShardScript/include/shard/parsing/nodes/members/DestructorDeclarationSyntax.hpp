#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/SyntaxToken.hpp>

#include <shard/parsing/nodes/MemberDeclarationSyntax.hpp>
#include <shard/parsing/nodes/BlockSyntax.hpp>

namespace shard
{
	class SHARD_API DestructorDeclarationSyntax final : public MemberDeclarationSyntax
	{
		BlockSyntax* m_body = nullptr;
		SyntaxToken m_semicolonToken;

	public:
		DestructorDeclarationSyntax(SyntaxNode* parent);
		virtual ~DestructorDeclarationSyntax() = default;

		const BlockSyntax* get_body() const;
		SyntaxToken get_semicolon() const;

		void set_body(BlockSyntax* body);
		void set_semicolon(const SyntaxToken& token);

		TextLocation get_location() const override;
		void accept(SyntaxVisitor& visitor) const override;
	};
}
