#include <shard/parsing/nodes/members/DestructorDeclarationSyntax.hpp>
#include <shard/parsing/SyntaxVisitor.hpp>

#include <gmt/Arena.hpp>

using namespace shard;

DestructorDeclarationSyntax::DestructorDeclarationSyntax(SyntaxNode* parent)
	: MemberDeclarationSyntax(SyntaxKind::DestructorDeclaration, parent) { }

const BlockSyntax* DestructorDeclarationSyntax::get_body() const
{
	return m_body;
}

SyntaxToken DestructorDeclarationSyntax::get_semicolon() const
{
	return m_semicolonToken;
}

void DestructorDeclarationSyntax::set_body(BlockSyntax* body)
{
	m_body = body;
}

void DestructorDeclarationSyntax::set_semicolon(const SyntaxToken& token)
{
	m_semicolonToken = token;
}

TextLocation DestructorDeclarationSyntax::get_location() const
{
	TextLocation location = get_declare_token().get_location();

	if (!m_semicolonToken.is_missing())
		return TextLocation(location, m_semicolonToken.get_location());

	if (m_body != nullptr)
		return TextLocation(location, m_body->get_location());

	return location;
}

void DestructorDeclarationSyntax::accept(SyntaxVisitor& visitor) const
{
	visitor.visit_destructor_declaration(this);
}
