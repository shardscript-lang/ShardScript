#pragma once
#include <shard/Definitions.hpp>

#include <shard/semantic/SemanticVisitor.hpp>
#include <shard/semantic/SymbolFactory.hpp>

#include <gmt/Containers.hpp>

#include <string_view>

namespace shard
{
	class SHARD_API TypeBinder final : public SemanticVisitor
	{
		SymbolFactory m_factory;
		gmt::unordered_set<std::wstring_view> m_ambiguousNames;

		void import_namespace(const UsingDirectiveSyntax* node, NamespaceSymbol* namespaceSymbol);
		bool is_ambiguous_name(std::wstring_view name);

		NamespaceSymbol* resolve_namespace_type(const TypeSyntax* type);
		StructSymbol* resolve_type(const TypeSyntax* node);

		void bind_expression(const ExpressionSyntax* expression);
		void bind_arguments(const ArgumentsListSyntax* arguments);

		void bind_where_clauses(const WhereClausesListSyntax* clauses, const gmt::vector<TypeParameterSymbol*>& typeParameters);
		void bind_base_types(StructSymbol* symbol, const BaseTypesListSyntax* baseTypes);
		void validate_interface_conformance(StructSymbol* symbol, const StructDeclarationSyntax* node);

	public:
		TypeBinder(SemanticModel& model, DiagnosticsContext& diagnostics);

		void visit_translation_unit(const TranslationUnitSyntax* node) override;
		void visit_using_directive(const UsingDirectiveSyntax* node) override;

		void visit_struct_declaration(const StructDeclarationSyntax* node) override;
		void visit_interface_declaration(const InterfaceDeclarationSyntax* node) override;
		void visit_delegate_declaration(const DelegateDeclarationSyntax* node) override;
		void visit_enum_declaration(const EnumDeclarationSyntax* node) override;

		void visit_constructor_declaration(const ConstructorDeclarationSyntax* node) override;
		void visit_destructor_declaration(const DestructorDeclarationSyntax* node) override;
		void visit_function_declaration(const FunctionDeclarationSyntax* node) override;
		void visit_operator_declaration(const OperatorDeclarationSyntax* node) override;
		void visit_field_declaration(const FieldDeclarationSyntax* node) override;
		void visit_property_declaration(const PropertyDeclarationSyntax* node) override;
		void visit_indexator_declaration(const IndexatorDeclarationSyntax* node) override;
		void visit_accessor_declaration(const AccessorDeclarationSyntax* node) override;

		void visit_variable_statement(const VariableStatementSyntax* node) override;
		void visit_try_statement(const TryStatementSyntax* node) override;
		void visit_lambda_expression(const LambdaExpressionSyntax* node) override;
		void visit_object_creation_expression(const ObjectExpressionSyntax* node) override;

		void visit_expression_statement(const ExpressionStatementSyntax* node) override;
		void visit_return_statement(const ReturnStatementSyntax* node) override;
		void visit_arrow_clause(const ArrowClauseSyntax* node) override;
		void visit_throw_statement(const ThrowStatementSyntax* node) override;
		void visit_defer_statement(const DeferStatementSyntax* node) override;
		void visit_if_statement(const IfStatementSyntax* node) override;
		void visit_unless_statement(const UnlessStatementSyntax* node) override;
		void visit_else_statement(const ElseStatementSyntax* node) override;
		void visit_while_statement(const WhileStatementSyntax* node) override;
		void visit_until_statement(const UntilStatementSyntax* node) override;
		void visit_for_in_statement(const ForInStatementSyntax* node) override;
		void visit_statements_block(const StatementsBlockSyntax* node) override;

		void visit_parameter(const ParameterSyntax* node) override;

		void visit_predefined_type(const PredefinedTypeSyntax* node) override;
		void visit_identifier_name_type(const IdentifierNameTypeSyntax* node) override;
		void visit_qualified_name_type(const QualifiedNameTypeSyntax* node) override;
		void visit_array_type(const ArrayTypeSyntax* node) override;
		void visit_nullable_type(const NullableTypeSyntax* node) override;
		void visit_default_expression(const DefaultExpressionSyntax* node) override;
		void visit_null_expression(const NullExpressionSyntax* node) override;
		void visit_generic_type(const GenericTypeSyntax* node) override;
	};
}
