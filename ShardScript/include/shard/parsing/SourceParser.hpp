#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/SyntaxToken.hpp>
#include <shard/parsing/TokenType.hpp>

#include <gmt/Containers.hpp>

#include <cstdint>
#include <initializer_list>
#include <memory_resource>

namespace shard
{
	class DiagnosticsContext;
	class SourceProvider;
	class SyntaxNode;
	class SyntaxTree;

	class TranslationUnitSyntax;
	class MemberDeclarationSyntax;
	class TypeDeclarationSyntax;
	class BlockSyntax;
	class StatementSyntax;
	class ConditionalClauseBaseSyntax;
	class ExpressionSyntax;
	class TypeSyntax;

	class AttributeSyntax;
	class AttributesListSyntax;
	class ParameterSyntax;
	class ParametersListSyntax;
	class ArgumentSyntax;
	class ArgumentsListSyntax;
	class TypeArgumentsListSyntax;
	class TypeParameterSyntax;
	class TypeParametersListSyntax;
	class BaseTypesListSyntax;
	class WhereClauseSyntax;
	class WhereClausesListSyntax;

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
	class ThrowStatementSyntax;
	class TryStatementSyntax;
	class CatchClauseSyntax;

	class WhileStatementSyntax;
	class UntilStatementSyntax;
	class ForInStatementSyntax;

	class LiteralExpressionSyntax;
	class DefaultExpressionSyntax;
	class NullExpressionSyntax;
	class UnaryExpressionSyntax;
	class AwaitExpressionSyntax;
	class IfExpressionSyntax;
	class CollectionExpressionSyntax;
	class ObjectExpressionSyntax;
	class LambdaExpressionSyntax;
	class InvokationExpressionSyntax;

	class GenericTypeSyntax;

	class UsingDirectiveSyntax;
	class NamespaceDirectiveSyntax;

	class SHARD_API SourceParser
	{
		// what a panicking construct may resume at; a frame's kind selects one class
		enum AnchorClass : std::uint32_t
		{
			AnchorCompilationUnit = 1u << 0,
			AnchorMemberList = 1u << 1,
			AnchorStatementList = 1u << 2,
			AnchorEnumBody = 1u << 3,
			AnchorDelimitedList = 1u << 4
		};

		struct RecoveryContext
		{
			class Guard
			{
				SourceParser& m_parser;

			public:
				Guard(SourceParser& parser, SyntaxKind kind);
				~Guard();

				Guard(const Guard&) = delete;
				Guard& operator=(const Guard&) = delete;

				void set_state(SyntaxKind state);
			};

			gmt::vector<SyntaxKind> parseStack;
		};

		class DepthGuard final
		{
			int& m_depth;

		public:
			explicit DepthGuard(int& depth);
			~DepthGuard();
			DepthGuard(const DepthGuard&) = delete;
			DepthGuard& operator=(const DepthGuard&) = delete;
		};

		// breaks parse loops that stop consuming tokens, without capping their length
		class ProgressGuard final
		{
			SourceProvider& m_reader;
			std::int32_t m_line = -1;
			std::int32_t m_offset = -1;
			int m_stalled = 0;

		public:
			explicit ProgressGuard(SourceProvider& reader);
			bool progressed();
		};

		static constexpr int max_scan_distance = 4096;
		static constexpr int max_type_argument_scan = 256;
		// the binders walk an expression spine recursively, so its length is
		// capped before it can overflow their stack
		static constexpr int max_expression_chain = 256;
		static constexpr int max_recovery_skip = 4096;
		static constexpr int max_block_depth = 256;
		static constexpr int max_expression_depth = 256;
		static constexpr int max_stalled_iterations = 8;

		SyntaxTree& m_syntaxTree;
		DiagnosticsContext& m_diagnostics;
		RecoveryContext m_recovery;
		int m_blockDepth = 0;
		int m_expressionDepth = 0;

	public:
		SourceParser(SyntaxTree& syntaxTree, DiagnosticsContext& diagnostics);
		~SourceParser();

		void FromSourceProvider(SourceProvider& reader);

		/// <summary>
		/// Parses one statement into an existing body. The interactive host feeds the parser
		/// a line at a time, so it needs the body-level entry rather than a translation unit.
		/// </summary>
		StatementSyntax* parse_statement(SourceProvider& reader, SyntaxNode* parent);

		/// <summary>
		/// Parses one member declaration into an existing type, for the interactive host that
		/// grows a type body one line at a time.
		/// </summary>
		MemberDeclarationSyntax* parse_member(SourceProvider& reader, SyntaxNode* parent);

		/// <summary>
		/// Parses one using directive against an existing translation unit, for the interactive
		/// host that loads a namespace after the unit already exists.
		/// </summary>
		UsingDirectiveSyntax* parse_using(SourceProvider& reader, SyntaxNode* parent);

	private:
		static AnchorClass anchor_class_of(SyntaxKind kind) noexcept;
		static bool is_resume_anchor(std::uint32_t anchors, TokenType type) noexcept;

		// Token stream helpers
		SyntaxToken expect(SourceProvider& reader, TokenType type, const wchar_t* message);
		bool matches(SourceProvider& reader, std::initializer_list<TokenType> types);
		bool try_match(SourceProvider& reader, std::initializer_list<TokenType> types, const wchar_t* errorMessage, int maxSkips = 5);
		bool try_match_identifier(SourceProvider& reader, int maxSkips = 5);
		int scan_type_argument_list_end(SourceProvider& reader);
		bool scan_generic_type_arguments(SourceProvider& reader);
		bool scan_generic_invokation(SourceProvider& reader);
		void reject_generic_type_parameters(SourceProvider& reader, const wchar_t* message);
		bool skip_towards(SourceProvider& reader, std::initializer_list<TokenType> expectedTokens, int maxSkips);
		std::uint32_t active_anchor_mask() const;
		bool try_synchronize(SourceProvider& reader);

		// Translation unit level
		TranslationUnitSyntax* read_compilation_unit(SourceProvider& reader);
		UsingDirectiveSyntax* read_using_directive(SourceProvider& reader, SyntaxNode* parent);
		NamespaceDirectiveSyntax* read_namespace_directive(SourceProvider& reader, SyntaxNode* parent);

		// Members
		MemberDeclarationSyntax* read_member_declaration(SourceProvider& reader, SyntaxNode* parent);
		StructDeclarationSyntax* read_struct_declaration(SourceProvider& reader, SyntaxNode* parent);
		InterfaceDeclarationSyntax* read_interface_declaration(SourceProvider& reader, SyntaxNode* parent);
		EnumDeclarationSyntax* read_enum_declaration(SourceProvider& reader, SyntaxNode* parent);
		EnumFieldDeclarationSyntax* read_enum_field_declaration(SourceProvider& reader, SyntaxNode* parent);
		FieldDeclarationSyntax* read_field_declaration(SourceProvider& reader, SyntaxNode* parent);
		PropertyDeclarationSyntax* read_property_declaration(SourceProvider& reader, SyntaxNode* parent);
		IndexatorDeclarationSyntax* read_indexator_declaration(SourceProvider& reader, SyntaxNode* parent);
		AccessorDeclarationSyntax* read_accessor_declaration(SourceProvider& reader, SyntaxNode* parent);
		ConstructorDeclarationSyntax* read_constructor_declaration(SourceProvider& reader, SyntaxNode* parent);
		DestructorDeclarationSyntax* read_destructor_declaration(SourceProvider& reader, SyntaxNode* parent);
		OperatorDeclarationSyntax* read_operator_declaration(SourceProvider& reader, SyntaxNode* parent);
		DelegateDeclarationSyntax* read_delegate_declaration(SourceProvider& reader, SyntaxNode* parent);
		FunctionDeclarationSyntax* read_function_declaration(SourceProvider& reader, SyntaxNode* parent);

		// Types
		TypeSyntax* read_type(SourceProvider& reader, SyntaxNode* parent);
		TypeSyntax* read_identifier_name_type(SourceProvider& reader, SyntaxNode* parent);
		GenericTypeSyntax* read_generic_type(SourceProvider& reader, SyntaxNode* parent, TypeSyntax* underlayingType);

		// Parameters & Lists
		ParameterSyntax* read_parameter(SourceProvider& reader, SyntaxNode* parent);
		ParameterSyntax* read_lambda_parameter(SourceProvider& reader, SyntaxNode* parent);
		ParametersListSyntax* read_method_parameters(SourceProvider& reader, SyntaxNode* parent);
		ParametersListSyntax* read_indexer_parameters(SourceProvider& reader, SyntaxNode* parent);
		ParametersListSyntax* read_lambda_parameters(SourceProvider& reader, SyntaxNode* parent);

		TypeParameterSyntax* read_type_parameter(SourceProvider& reader, SyntaxNode* parent);
		TypeParametersListSyntax* read_generic_type_parameters(SourceProvider& reader, SyntaxNode* parent);
		TypeArgumentsListSyntax* read_type_arguments_list(SourceProvider& reader, SyntaxNode* parent);

		ArgumentSyntax* read_argument(SourceProvider& reader, SyntaxNode* parent);
		ArgumentsListSyntax* read_arguments_list(SourceProvider& reader, SyntaxNode* parent);

		WhereClauseSyntax* read_where_clause(SourceProvider& reader, SyntaxNode* parent);
		WhereClausesListSyntax* read_where_clauses(SourceProvider& reader, SyntaxNode* parent);
		BaseTypesListSyntax* read_base_types(SourceProvider& reader, SyntaxNode* parent);

		BlockSyntax* read_body(SourceProvider& reader, SyntaxNode* parent);
		StatementsBlockSyntax* read_statements_block(SourceProvider& reader, SyntaxNode* parent);
		ArrowClauseSyntax* read_arrow_clause(SourceProvider& reader, SyntaxNode* parent);
		StatementSyntax* read_statement(SourceProvider& reader, SyntaxNode* parent);
		ExpressionStatementSyntax* read_expression_statement(SourceProvider& reader, SyntaxNode* parent);
		VariableStatementSyntax* read_variable_statement(SourceProvider& reader, SyntaxNode* parent);
		StatementSyntax* read_defer(SourceProvider& reader, SyntaxNode* parent);
		DeferStatementSyntax* read_defer_statement(SourceProvider& reader, SyntaxNode* parent);
		DeferBlockSyntax* read_defer_block(SourceProvider& reader, SyntaxNode* parent);
		DeferVariableSyntax* read_defer_variable(SourceProvider& reader, SyntaxNode* parent);
		ReturnStatementSyntax* read_return_statement(SourceProvider& reader, SyntaxNode* parent);
		BreakStatementSyntax* read_break_statement(SourceProvider& reader, SyntaxNode* parent);
		ContinueStatementSyntax* read_continue_statement(SourceProvider& reader, SyntaxNode* parent);
		ConditionalClauseBaseSyntax* read_conditional_clause(SourceProvider& reader, SyntaxNode* parent);
		ThrowStatementSyntax* read_throw_statement(SourceProvider& reader, SyntaxNode* parent);
		TryStatementSyntax* read_try_statement(SourceProvider& reader, SyntaxNode* parent);
		CatchClauseSyntax* read_catch_clause(SourceProvider& reader, SyntaxNode* parent);
		WhileStatementSyntax* read_while_statement(SourceProvider& reader, SyntaxNode* parent);
		UntilStatementSyntax* read_until_statement(SourceProvider& reader, SyntaxNode* parent);
		ForInStatementSyntax* read_for_in_statement(SourceProvider& reader, SyntaxNode* parent);

		ExpressionSyntax* read_expression(SourceProvider& reader, SyntaxNode* parent, int parentPrecedence = 0);
		ExpressionSyntax* read_operand(SourceProvider& reader, SyntaxNode* parent);

		LiteralExpressionSyntax* read_literal_expression(SourceProvider& reader, SyntaxNode* parent);
		DefaultExpressionSyntax* read_default_expression(SourceProvider& reader, SyntaxNode* parent);
		NullExpressionSyntax* read_null_expression(SourceProvider& reader, SyntaxNode* parent);
		UnaryExpressionSyntax* read_unary_expression(SourceProvider& reader, SyntaxNode* parent);
		AwaitExpressionSyntax* read_await_expression(SourceProvider& reader, SyntaxNode* parent);
		IfExpressionSyntax* read_if_expression(SourceProvider& reader, SyntaxNode* parent);
		CollectionExpressionSyntax* read_collection_expression(SourceProvider& reader, SyntaxNode* parent);
		ObjectExpressionSyntax* read_object_expression(SourceProvider& reader, SyntaxNode* parent);
		LambdaExpressionSyntax* read_lambda_expression(SourceProvider& reader, SyntaxNode* parent);
		ExpressionSyntax* read_linked_expression(SourceProvider& reader, SyntaxNode* parent, ExpressionSyntax* previous);
		ArgumentsListSyntax* read_indexer_arguments_list(SourceProvider& reader, SyntaxNode* parent);
		InvokationExpressionSyntax* read_invokation_expression(SourceProvider& reader, SyntaxNode* parent, ExpressionSyntax* previous, const SyntaxToken& identifier, const SyntaxToken& delimeter, TypeArgumentsListSyntax* typeArguments = nullptr);

		AttributeSyntax* read_attribute(SourceProvider& reader, SyntaxNode* parent);
		AttributesListSyntax* read_attributes_list(SourceProvider& reader, SyntaxNode* parent);
		void read_member_modifiers(SourceProvider& reader, std::pmr::vector<SyntaxToken>& modifiers);
	};
}
