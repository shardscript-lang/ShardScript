#pragma once
#include <shard/Definitions.hpp>

namespace shard
{
	class SyntaxTree;
	class SyntaxNode;
	class TranslationUnitSyntax;
	class MemberDeclarationSyntax;
	class TypeDeclarationSyntax;
	class BlockSyntax;
	class StatementSyntax;
	class ConditionalClauseBaseSyntax;
	class ConditionalClauseSyntax;
	class ExpressionSyntax;
	class TypeSyntax;

	class AttributesListSyntax;
	class AttributeSyntax;
	class ParametersListSyntax;
	class ParameterSyntax;
	class ArgumentsListSyntax;
	class ArgumentSyntax;
	class TypeArgumentsListSyntax;
	class TypeParametersListSyntax;
	class TypeParameterSyntax;
	class BaseTypesListSyntax;
	class WhereClausesListSyntax;
	class WhereClauseSyntax;

	class StatementsBlockSyntax;
	class ArrowClauseSyntax;

	class StructDeclarationSyntax;
	class InterfaceDeclarationSyntax;
	class EnumDeclarationSyntax;
	class EnumFieldDeclarationSyntax;
	class FieldDeclarationSyntax;
	class PropertyDeclarationSyntax;
	class IndexatorDeclarationSyntax;
	class AccessorDeclarationSyntax;
	class ConstructorDeclarationSyntax;
	class DestructorDeclarationSyntax;
	class OperatorDeclarationSyntax;
	class DelegateDeclarationSyntax;
	class FunctionDeclarationSyntax;

	class ExpressionStatementSyntax;
	class VariableStatementSyntax;
	class DeferStatementSyntax;
	class DeferBlockSyntax;
	class DeferVariableSyntax;
	class ReturnStatementSyntax;
	class BreakStatementSyntax;
	class ContinueStatementSyntax;

	class WhileStatementSyntax;
	class UntilStatementSyntax;
	class ForInStatementSyntax;

	class IfStatementSyntax;
	class UnlessStatementSyntax;
	class ElseStatementSyntax;

	class ThrowStatementSyntax;
	class TryStatementSyntax;
	class CatchClauseSyntax;

	class LiteralExpressionSyntax;
	class DefaultExpressionSyntax;
	class NullExpressionSyntax;
	class BinaryExpressionSyntax;
	class MemberAccessExpressionSyntax;
	class InvokationExpressionSyntax;
	class IndexatorExpressionSyntax;
	class UnaryExpressionSyntax;
	class IsExpressionSyntax;
	class CastExpressionSyntax;
	class IfExpressionSyntax;
	class AwaitExpressionSyntax;
	class RangeExpressionSyntax;
	class CollectionExpressionSyntax;
	class ObjectExpressionSyntax;
	class LambdaExpressionSyntax;

	class PredefinedTypeSyntax;
	class IdentifierNameTypeSyntax;
	class QualifiedNameTypeSyntax;
	class GenericTypeSyntax;
	class ArrayTypeSyntax;
	class NullableTypeSyntax;

	class UsingDirectiveSyntax;
	class NamespaceDirectiveSyntax;

	class SHARD_API SyntaxVisitor
	{
	public:
		SyntaxVisitor() = default;
		virtual ~SyntaxVisitor() = default;

		virtual void visit_syntax_tree(const SyntaxTree& tree);
		virtual void visit_translation_unit(const TranslationUnitSyntax* node);

		virtual void visit_using_directive(const UsingDirectiveSyntax* node);
		virtual void visit_namespace_directive(const NamespaceDirectiveSyntax* node);

		virtual void visit_attributes_list(const AttributesListSyntax* node);
		virtual void visit_attribute(const AttributeSyntax* node);

		virtual void visit_struct_declaration(const StructDeclarationSyntax* node);
		virtual void visit_interface_declaration(const InterfaceDeclarationSyntax* node);
		virtual void visit_enum_declaration(const EnumDeclarationSyntax* node);
		virtual void visit_enum_field_declaration(const EnumFieldDeclarationSyntax* node);
		virtual void visit_field_declaration(const FieldDeclarationSyntax* node);
		virtual void visit_property_declaration(const PropertyDeclarationSyntax* node);
		virtual void visit_indexator_declaration(const IndexatorDeclarationSyntax* node);
		virtual void visit_accessor_declaration(const AccessorDeclarationSyntax* node);
		virtual void visit_constructor_declaration(const ConstructorDeclarationSyntax* node);
		virtual void visit_destructor_declaration(const DestructorDeclarationSyntax* node);
		virtual void visit_operator_declaration(const OperatorDeclarationSyntax* node);
		virtual void visit_delegate_declaration(const DelegateDeclarationSyntax* node);
		virtual void visit_function_declaration(const FunctionDeclarationSyntax* node);

		virtual void visit_statements_block(const StatementsBlockSyntax* node);
		virtual void visit_arrow_clause(const ArrowClauseSyntax* node);

		virtual void visit_expression_statement(const ExpressionStatementSyntax* node);
		virtual void visit_variable_statement(const VariableStatementSyntax* node);
		virtual void visit_defer_statement(const DeferStatementSyntax* node);
		virtual void visit_defer_block(const DeferBlockSyntax* node);
		virtual void visit_defer_variable(const DeferVariableSyntax* node);
		virtual void visit_return_statement(const ReturnStatementSyntax* node);
		virtual void visit_break_statement(const BreakStatementSyntax* node);
		virtual void visit_continue_statement(const ContinueStatementSyntax* node);

		virtual void visit_while_statement(const WhileStatementSyntax* node);
		virtual void visit_until_statement(const UntilStatementSyntax* node);
		virtual void visit_for_in_statement(const ForInStatementSyntax* node);

		virtual void visit_if_statement(const IfStatementSyntax* node);
		virtual void visit_unless_statement(const UnlessStatementSyntax* node);
		virtual void visit_else_statement(const ElseStatementSyntax* node);

		virtual void visit_throw_statement(const ThrowStatementSyntax* node);
		virtual void visit_try_statement(const TryStatementSyntax* node);
		virtual void visit_catch_clause(const CatchClauseSyntax* node);

		virtual void visit_literal_expression(const LiteralExpressionSyntax* node);
		virtual void visit_default_expression(const DefaultExpressionSyntax* node);
		virtual void visit_null_expression(const NullExpressionSyntax* node);
		virtual void visit_binary_expression(const BinaryExpressionSyntax* node);
		virtual void visit_unary_expression(const UnaryExpressionSyntax* node);
		virtual void visit_member_access_expression(const MemberAccessExpressionSyntax* node);
		virtual void visit_invokation_expression(const InvokationExpressionSyntax* node);
		virtual void visit_indexator_expression(const IndexatorExpressionSyntax* node);
		virtual void visit_is_expression(const IsExpressionSyntax* node);
		virtual void visit_cast_expression(const CastExpressionSyntax* node);
		virtual void visit_if_expression(const IfExpressionSyntax* node);
		virtual void visit_await_expression(const AwaitExpressionSyntax* node);
		virtual void visit_range_expression(const RangeExpressionSyntax* node);
		virtual void visit_collection_expression(const CollectionExpressionSyntax* node);
		virtual void visit_object_creation_expression(const ObjectExpressionSyntax* node);
		virtual void visit_lambda_expression(const LambdaExpressionSyntax* node);

		virtual void visit_parameter(const ParameterSyntax* node);
		virtual void visit_parameters_list(const ParametersListSyntax* node);
		virtual void visit_argument(const ArgumentSyntax* node);
		virtual void visit_arguments_list(const ArgumentsListSyntax* node);
		virtual void visit_type_arguments_list(const TypeArgumentsListSyntax* node);
		virtual void visit_type_parameter(const TypeParameterSyntax* node);
		virtual void visit_type_parameters_list(const TypeParametersListSyntax* node);
		virtual void visit_base_types_list(const BaseTypesListSyntax* node);
		virtual void visit_where_clause(const WhereClauseSyntax* node);
		virtual void visit_where_clauses_list(const WhereClausesListSyntax* node);

		virtual void visit_predefined_type(const PredefinedTypeSyntax* node);
		virtual void visit_identifier_name_type(const IdentifierNameTypeSyntax* node);
		virtual void visit_qualified_name_type(const QualifiedNameTypeSyntax* node);
		virtual void visit_generic_type(const GenericTypeSyntax* node);
		virtual void visit_array_type(const ArrayTypeSyntax* node);
		virtual void visit_nullable_type(const NullableTypeSyntax* node);
	};
}
