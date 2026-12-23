#pragma once

#include <ShardScript.hpp>

#include "CompletionContext.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace shard::interpreter
{
	/// <summary>
	/// Resolves context-aware REPL tab completions against the live semantic model and interactive session state.
	/// </summary>
	class CompletionEngine
	{
		struct ResolvedTarget
		{
			StructSymbol* type = nullptr;
			bool isStatic = false;
		};

		SemanticModel& m_model;
		StructSymbol* m_classSymbol = nullptr;
		std::span<UsingDirectiveSyntax* const> m_usings;
		std::span<StatementSyntax* const> m_statements;

		NamespaceSymbol* resolve_using_namespace(const UsingDirectiveSyntax* directive) const;
		NamespaceSymbol* resolve_namespace_chain(const std::vector<std::string>& segments) const;

		StructSymbol* find_type_unqualified(std::wstring_view name) const;
		MethodSymbol* find_method_unqualified(std::wstring_view name) const;
		StructSymbol* find_variable_type(std::wstring_view name, std::string_view beforeCursor) const;

		StructSymbol* search_type_of(StructSymbol* type) const;
		StructSymbol* step_index_type(StructSymbol* type) const;
		StructSymbol* find_member_type(StructSymbol* type, GenericTypeSymbol* within, std::wstring_view name, bool isStatic, bool isCall, std::unordered_set<StructSymbol*>& visited) const;

		ResolvedTarget resolve_access_head(const AccessStep& head, std::string_view beforeCursor) const;
		ResolvedTarget resolve_access_chain(const std::vector<AccessStep>& steps, std::string_view beforeCursor) const;

		void add_if_matching(std::string_view candidate, std::string_view prefix, std::vector<std::string>& out) const;
		void add_wide_if_matching(std::wstring_view candidate, std::string_view prefix, std::vector<std::string>& out) const;
		void add_namespace_children(NamespaceSymbol* ns, std::string_view prefix, std::vector<std::string>& out) const;
		void add_namespace_members(NamespaceSymbol* ns, std::string_view prefix, std::vector<std::string>& out) const;

		void collect_type_members(StructSymbol* type, bool isStatic, std::string_view prefix, std::unordered_set<StructSymbol*>& visited, std::vector<std::string>& out) const;
		void collect_extension_methods(StructSymbol* receiverType, StructSymbol* searchType, std::string_view prefix, std::vector<std::string>& out) const;
		void collect_in_buffer_declarations(std::string_view beforeCursor, std::string_view prefix, std::vector<std::string>& out) const;
		void collect_unqualified(std::string_view beforeCursor, std::string_view prefix, std::vector<std::string>& out) const;

	public:
		CompletionEngine(
			SemanticModel& model,
			StructSymbol* classSymbol,
			std::span<UsingDirectiveSyntax* const> usings,
			std::span<StatementSyntax* const> statements);

		void collect(std::string_view editBuffer, std::size_t pos, std::size_t& replaceStart, std::vector<std::string>& out) const;
	};
}
