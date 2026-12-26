#include <shard/parsing/nodes/members/DelegateDeclarationSyntax.hpp>
#include <shard/parsing/SyntaxVisitor.hpp>

#include <gmt/Arena.hpp>

using namespace shard;

DelegateDeclarationSyntax::DelegateDeclarationSyntax(SyntaxNode* parent)
	: TypeDeclarationSyntax(SyntaxKind::DelegateDeclaration, parent) { }

const ParametersListSyntax* DelegateDeclarationSyntax::get_parameters_list() const
{
	return m_parametersList;
}

const TypeSyntax* DelegateDeclarationSyntax::get_return_type() const
{
	return m_returnType;
}

void DelegateDeclarationSyntax::set_parameters_list(ParametersListSyntax* parametersList)
{
	m_parametersList = parametersList;
}

void DelegateDeclarationSyntax::set_return_type(TypeSyntax* returnType)
{
	m_returnType = returnType;
}

TextLocation DelegateDeclarationSyntax::get_location() const
{
	TextLocation location = get_declare_token().get_location();

	SyntaxToken semicolon = get_semicolon();
	if (!semicolon.is_missing())
		return TextLocation(location, semicolon.get_location());

	if (!get_identifier().is_missing())
		return TextLocation(location, get_identifier().get_location());

	return location;
}

void DelegateDeclarationSyntax::accept(SyntaxVisitor& visitor) const
{
	visitor.visit_delegate_declaration(this);
}