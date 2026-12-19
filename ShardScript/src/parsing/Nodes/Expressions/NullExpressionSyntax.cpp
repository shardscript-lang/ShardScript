#include <shard/parsing/nodes/expressions/NullExpressionSyntax.hpp>
#include <shard/parsing/SyntaxVisitor.hpp>

using namespace shard;

NullExpressionSyntax::NullExpressionSyntax(SyntaxNode* parent)
	: ExpressionSyntax(SyntaxKind::NullExpression, parent) { }

SyntaxToken NullExpressionSyntax::get_null_keyword() const
{
	return m_nullKeyword;
}

const TypeSyntax* NullExpressionSyntax::get_type() const
{
	return m_type;
}

void NullExpressionSyntax::set_null_keyword(const SyntaxToken& token)
{
	m_nullKeyword = token;
}

void NullExpressionSyntax::set_type(TypeSyntax* type)
{
	m_type = type;
}

TextLocation NullExpressionSyntax::get_location() const
{
	if (m_type != nullptr)
		return TextLocation(m_nullKeyword.get_location(), m_type->get_location());

	return m_nullKeyword.get_location();
}

void NullExpressionSyntax::accept(SyntaxVisitor& visitor) const
{
	visitor.visit_null_expression(this);
}
