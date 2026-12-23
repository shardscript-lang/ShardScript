#include "CompletionEngine.hpp"

#include <algorithm>

namespace shard::interpreter
{
	namespace
	{
		StructSymbol* unwrap_nullable_type(StructSymbol* type)
		{
			while (type != nullptr && type->get_kind() == SyntaxKind::NullableType)
				type = static_cast<NullableTypeSymbol*>(type)->get_underlaying_type();

			return type;
		}

		StructSymbol* lookup_primitive_type(SymbolTable& table, std::wstring_view name)
		{
			if (name == L"void")
				return table.get_void_primitive();
			if (name == L"bool")
				return table.get_boolean_primitive();
			if (name == L"int")
				return table.get_integer_primitive();
			if (name == L"float")
				return table.get_float_primitive();
			if (name == L"char")
				return table.get_char_primitive();
			if (name == L"string")
				return table.get_string_primitive();
			if (name == L"byte")
				return table.get_byte_primitive();
			if (name == L"nint")
				return table.get_nint_primitive();

			return nullptr;
		}

		const VariableStatementSyntax* extract_variable_statement(const StatementSyntax* statement)
		{
			if (statement == nullptr)
				return nullptr;

			if (statement->get_kind() == SyntaxKind::VariableStatement)
				return static_cast<const VariableStatementSyntax*>(statement);

			if (statement->get_kind() == SyntaxKind::DeferVariable)
				return static_cast<const DeferVariableSyntax*>(statement)->get_variable();

			return nullptr;
		}

		void finalize_candidates(std::vector<std::string>& out)
		{
			std::sort(out.begin(), out.end());
			out.erase(std::unique(out.begin(), out.end()), out.end());
		}
	}

	CompletionEngine::CompletionEngine(
		SemanticModel& model,
		StructSymbol* classSymbol,
		std::span<UsingDirectiveSyntax* const> usings,
		std::span<StatementSyntax* const> statements) :
		m_model(model),
		m_classSymbol(classSymbol),
		m_usings(usings),
		m_statements(statements)
	{
	}

	NamespaceSymbol* CompletionEngine::resolve_using_namespace(const UsingDirectiveSyntax* directive) const
	{
		NamespaceSymbol* root = m_model.get_table().get_root_namespace();
		if (directive == nullptr || root == nullptr)
			return nullptr;

		NamespaceSymbol* current = root;
		for (const SyntaxToken& part : directive->get_qualifier())
		{
			if (current == nullptr)
				return nullptr;

			current = current->lookup(part.get_lexeme());
		}

		return current;
	}

	NamespaceSymbol* CompletionEngine::resolve_namespace_chain(const std::vector<std::string>& segments) const
	{
		NamespaceSymbol* root = m_model.get_table().get_root_namespace();
		if (root == nullptr || segments.empty())
			return nullptr;

		auto walk_from = [&](NamespaceSymbol* base) -> NamespaceSymbol*
		{
			NamespaceSymbol* current = base;
			for (const std::string& segment : segments)
			{
				if (current == nullptr)
					return nullptr;

				const gmt::wstring wideSegment = gmt::utf8_to_wide(segment);
				current = current->lookup(wideSegment);
			}

			return current;
		};

		if (NamespaceSymbol* resolved = walk_from(root))
			return resolved;

		for (const UsingDirectiveSyntax* directive : m_usings)
		{
			if (NamespaceSymbol* imported = resolve_using_namespace(directive))
			{
				if (NamespaceSymbol* resolved = walk_from(imported))
					return resolved;
			}
		}

		return nullptr;
	}

	StructSymbol* CompletionEngine::find_type_unqualified(std::wstring_view name) const
	{
		SymbolTable& table = m_model.get_table();
		if (StructSymbol* primitive = lookup_primitive_type(table, name))
			return primitive;

		auto find_in_ns = [&](NamespaceSymbol* ns) -> StructSymbol*
		{
			if (ns == nullptr)
				return nullptr;

			for (SyntaxSymbol* member : ns->members)
			{
				if (member != nullptr && member->is_type() && member->get_name() == name)
					return static_cast<StructSymbol*>(member);
			}

			return nullptr;
		};

		NamespaceSymbol* root = table.get_root_namespace();
		if (root != nullptr)
		{
			if (StructSymbol* found = find_in_ns(root->lookup(L"__InteractiveNamespace__")))
				return found;
		}

		for (const UsingDirectiveSyntax* directive : m_usings)
		{
			if (StructSymbol* found = find_in_ns(resolve_using_namespace(directive)))
				return found;
		}

		return find_in_ns(root);
	}

	MethodSymbol* CompletionEngine::find_method_unqualified(std::wstring_view name) const
	{
		if (m_classSymbol != nullptr)
		{
			for (MethodSymbol* method : m_classSymbol->methods)
			{
				if (method != nullptr && method->get_name() == name)
					return method;
			}
		}

		auto find_in_ns = [&](NamespaceSymbol* ns) -> MethodSymbol*
		{
			if (ns == nullptr)
				return nullptr;

			for (SyntaxSymbol* member : ns->members)
			{
				if (member != nullptr && member->is_method() && member->get_name() == name)
					return static_cast<MethodSymbol*>(member);
			}

			return nullptr;
		};

		for (const UsingDirectiveSyntax* directive : m_usings)
		{
			if (MethodSymbol* found = find_in_ns(resolve_using_namespace(directive)))
				return found;
		}

		return find_in_ns(m_model.get_table().get_root_namespace());
	}

	StructSymbol* CompletionEngine::find_variable_type(std::wstring_view name, std::string_view beforeCursor) const
	{
		SymbolTable& table = m_model.get_table();

		for (std::size_t i = m_statements.size(); i > 0; --i)
		{
			const VariableStatementSyntax* varStmt = extract_variable_statement(m_statements[i - 1]);
			if (varStmt == nullptr || varStmt->get_identifier().get_lexeme() != name)
				continue;

			SyntaxSymbol* sym = table.lookup_symbol(varStmt);
			if (sym != nullptr && sym->get_kind() == SyntaxKind::VariableStatement)
				return static_cast<VariableSymbol*>(sym)->get_type();
		}

		// also recognize typed parameters and locals declared earlier in the unsubmitted buffer
		if (beforeCursor.empty())
			return nullptr;

		const gmt::wstring widePrefix = gmt::utf8_to_wide(beforeCursor);
		StringStreamReader streamReader(L"Interactive console", widePrefix);
		LexicalAnalyzer analyzer(streamReader);
		LexicalBuffer tokens = LexicalBuffer::from(analyzer);

		for (std::size_t i = tokens.size(); i >= 3; --i)
		{
			const SyntaxToken t0 = tokens.at(i - 3);
			const SyntaxToken t1 = tokens.at(i - 2);
			const SyntaxToken t2 = tokens.at(i - 1);

			if (t0.get_type() == TokenType::Identifier && t0.get_lexeme() == name
				&& t1.get_type() == TokenType::Colon && is_type_start_token(t2.get_type()))
			{
				if (StructSymbol* found = find_type_unqualified(t2.get_lexeme()))
					return found;
			}
		}

		return nullptr;
	}

	StructSymbol* CompletionEngine::search_type_of(StructSymbol* type) const
	{
		if (type == nullptr)
			return nullptr;

		if (type->get_kind() == SyntaxKind::GenericType)
			return static_cast<GenericTypeSymbol*>(type)->get_underlaying_type();

		if (type->get_kind() == SyntaxKind::ArrayType)
			return m_model.get_table().get_array_primitive();

		return type;
	}

	StructSymbol* CompletionEngine::step_index_type(StructSymbol* type) const
	{
		type = unwrap_nullable_type(type);
		if (type == nullptr)
			return nullptr;

		if (type->get_kind() == SyntaxKind::ArrayType)
			return static_cast<ArrayTypeSymbol*>(type)->get_underlaying_type();

		GenericTypeSymbol* within = type->get_kind() == SyntaxKind::GenericType
			? static_cast<GenericTypeSymbol*>(type)
			: nullptr;

		StructSymbol* searchType = search_type_of(type);
		if (searchType != nullptr && !searchType->indexators.empty() && searchType->indexators[0] != nullptr)
			return m_model.get_property_type(searchType->indexators[0], within);

		return nullptr;
	}

	StructSymbol* CompletionEngine::find_member_type(
		StructSymbol* type,
		GenericTypeSymbol* within,
		std::wstring_view name,
		bool isStatic,
		bool isCall,
		std::unordered_set<StructSymbol*>& visited) const
	{
		if (type == nullptr || !visited.insert(type).second)
			return nullptr;

		if (isCall)
		{
			for (MethodSymbol* method : type->methods)
			{
				if (method != nullptr && (method->get_linking() == LINK_STATIC) == isStatic && method->get_name() == name)
					return m_model.get_method_return_type(method, within);
			}
		}
		else
		{
			for (FieldSymbol* field : type->fields)
			{
				if (field != nullptr && (field->get_linking() == LINK_STATIC) == isStatic && field->get_name() == name)
					return m_model.get_field_type(field, within);
			}

			for (PropertySymbol* prop : type->properties)
			{
				if (prop != nullptr && (prop->get_linking() == LINK_STATIC) == isStatic && prop->get_name() == name)
					return m_model.get_property_type(prop, within);
			}
		}

		if (!isStatic)
		{
			for (StructSymbol* iface : type->interfaces)
			{
				if (StructSymbol* found = find_member_type(search_type_of(iface), within, name, false, isCall, visited))
					return found;
			}
		}

		return nullptr;
	}

	CompletionEngine::ResolvedTarget CompletionEngine::resolve_access_head(const AccessStep& head, std::string_view beforeCursor) const
	{
		SymbolTable& table = m_model.get_table();
		ResolvedTarget target;

		if (head.isStringLiteral)
		{
			target.type = table.get_string_primitive();
			target.isStatic = false;
			return target;
		}

		if (head.isArrayLiteral)
		{
			target.type = table.get_array_primitive();
			target.isStatic = false;
			return target;
		}

		const gmt::wstring headName = gmt::utf8_to_wide(head.name);

		if (!head.qualifier.empty())
		{
			NamespaceSymbol* ns = resolve_namespace_chain(head.qualifier);
			if (ns == nullptr)
				return target;

			for (SyntaxSymbol* member : ns->members)
			{
				if (member == nullptr || member->get_name() != headName)
					continue;

				if (member->is_type())
				{
					target.type = static_cast<StructSymbol*>(member);
					target.isStatic = true;
					return target;
				}

				if (member->is_method() && head.isCall)
				{
					target.type = static_cast<MethodSymbol*>(member)->get_return_type();
					target.isStatic = false;
					return target;
				}
			}

			return target;
		}

		if (StructSymbol* primitive = lookup_primitive_type(table, headName))
		{
			target.type = primitive;
			target.isStatic = true;
			return target;
		}

		if (!head.isCall)
		{
			if (StructSymbol* varType = find_variable_type(headName, beforeCursor))
			{
				target.type = varType;
				target.isStatic = false;
				return target;
			}

			if (StructSymbol* typeSym = find_type_unqualified(headName))
			{
				target.type = typeSym;
				target.isStatic = true;
				return target;
			}
		}

		if (head.isCall)
		{
			if (MethodSymbol* method = find_method_unqualified(headName))
			{
				target.type = method->get_return_type();
				target.isStatic = false;
			}
		}

		return target;
	}

	CompletionEngine::ResolvedTarget CompletionEngine::resolve_access_chain(const std::vector<AccessStep>& steps, std::string_view beforeCursor) const
	{
		if (steps.empty())
			return {};

		ResolvedTarget current = resolve_access_head(steps[0], beforeCursor);
		if (current.type != nullptr && steps[0].isIndex)
		{
			current.type = step_index_type(current.type);
			current.isStatic = false;
		}

		for (std::size_t i = 1; i < steps.size() && current.type != nullptr; ++i)
		{
			const AccessStep& step = steps[i];
			const gmt::wstring memberName = gmt::utf8_to_wide(step.name);

			StructSymbol* unwrapped = unwrap_nullable_type(current.type);
			GenericTypeSymbol* within = unwrapped != nullptr && unwrapped->get_kind() == SyntaxKind::GenericType
				? static_cast<GenericTypeSymbol*>(unwrapped)
				: nullptr;

			std::unordered_set<StructSymbol*> visited;
			current.type = find_member_type(search_type_of(unwrapped), within, memberName, current.isStatic, step.isCall, visited);
			current.isStatic = false;

			if (current.type != nullptr && step.isIndex)
				current.type = step_index_type(current.type);
		}

		return current;
	}

	void CompletionEngine::add_if_matching(std::string_view candidate, std::string_view prefix, std::vector<std::string>& out) const
	{
		if (candidate.size() >= prefix.size() && candidate.compare(0, prefix.size(), prefix) == 0)
			out.emplace_back(candidate);
	}

	void CompletionEngine::add_wide_if_matching(std::wstring_view candidate, std::string_view prefix, std::vector<std::string>& out) const
	{
		if (!is_completable_symbol_name(candidate))
			return;

		const gmt::string utf8 = gmt::wide_to_utf8(candidate);
		add_if_matching(std::string_view(utf8.data(), utf8.size()), prefix, out);
	}

	void CompletionEngine::add_namespace_children(NamespaceSymbol* ns, std::string_view prefix, std::vector<std::string>& out) const
	{
		if (ns == nullptr)
			return;

		for (const auto& [name, child] : ns->get_children())
		{
			(void)name;
			if (child != nullptr)
				add_wide_if_matching(child->get_name(), prefix, out);
		}
	}

	void CompletionEngine::add_namespace_members(NamespaceSymbol* ns, std::string_view prefix, std::vector<std::string>& out) const
	{
		if (ns == nullptr)
			return;

		for (SyntaxSymbol* member : ns->members)
		{
			if (member != nullptr)
				add_wide_if_matching(member->get_name(), prefix, out);
		}
	}

	void CompletionEngine::collect_type_members(
		StructSymbol* type,
		bool isStatic,
		std::string_view prefix,
		std::unordered_set<StructSymbol*>& visited,
		std::vector<std::string>& out) const
	{
		if (type == nullptr || !visited.insert(type).second)
			return;

		for (FieldSymbol* field : type->fields)
		{
			if (field != nullptr && (field->get_linking() == LINK_STATIC) == isStatic)
				add_wide_if_matching(field->get_name(), prefix, out);
		}

		for (PropertySymbol* prop : type->properties)
		{
			if (prop != nullptr && (prop->get_linking() == LINK_STATIC) == isStatic)
				add_wide_if_matching(prop->get_name(), prefix, out);
		}

		for (MethodSymbol* method : type->methods)
		{
			if (method != nullptr && (method->get_linking() == LINK_STATIC) == isStatic)
				add_wide_if_matching(method->get_name(), prefix, out);
		}

		if (!isStatic)
		{
			for (StructSymbol* iface : type->interfaces)
				collect_type_members(search_type_of(iface), false, prefix, visited, out);
		}
	}

	void CompletionEngine::collect_extension_methods(
		StructSymbol* receiverType,
		StructSymbol* searchType,
		std::string_view prefix,
		std::vector<std::string>& out) const
	{
		auto try_add_extension = [&](MethodSymbol* method)
		{
			if (method == nullptr || method->get_linking() != LINK_STATIC || method->get_name() == L"Main")
				return;

			const auto& params = method->get_parameters();
			if (params.empty() || params[0] == nullptr)
				return;

			StructSymbol* firstParamType = params[0]->get_type();
			if (firstParamType == nullptr)
				return;

			if (firstParamType->get_kind() == SyntaxKind::TypeParameter)
			{
				const TypeParameterSymbol* typeParam = static_cast<const TypeParameterSymbol*>(firstParamType);
				for (StructSymbol* constraint : typeParam->get_constraints())
				{
					if (constraint != nullptr && !m_model.type_satisfies_constraint(receiverType, constraint))
						return;
				}

				add_wide_if_matching(method->get_name(), prefix, out);
				return;
			}

			if (m_model.contains_type_parameter(firstParamType))
			{
				StructSymbol* paramBase = search_type_of(unwrap_nullable_type(firstParamType));
				if (paramBase != nullptr && searchType != nullptr)
				{
					if (searchType == paramBase)
					{
						add_wide_if_matching(method->get_name(), prefix, out);
						return;
					}

					for (StructSymbol* iface : searchType->interfaces)
					{
						if (search_type_of(iface) == paramBase)
						{
							add_wide_if_matching(method->get_name(), prefix, out);
							return;
						}
					}
				}

				return;
			}

			if (m_model.is_assignable_to(firstParamType, receiverType))
				add_wide_if_matching(method->get_name(), prefix, out);
		};

		auto collect_ns = [&](NamespaceSymbol* ns)
		{
			if (ns == nullptr)
				return;

			for (SyntaxSymbol* member : ns->members)
			{
				if (member != nullptr && member->is_method())
					try_add_extension(static_cast<MethodSymbol*>(member));
			}
		};

		collect_ns(m_model.get_table().get_root_namespace());

		for (const UsingDirectiveSyntax* directive : m_usings)
			collect_ns(resolve_using_namespace(directive));

		if (m_classSymbol != nullptr)
		{
			for (MethodSymbol* method : m_classSymbol->methods)
				try_add_extension(method);
		}
	}

	void CompletionEngine::collect_in_buffer_declarations(std::string_view beforeCursor, std::string_view prefix, std::vector<std::string>& out) const
	{
		if (beforeCursor.empty())
			return;

		const gmt::wstring widePrefix = gmt::utf8_to_wide(beforeCursor);
		StringStreamReader streamReader(L"Interactive console", widePrefix);
		LexicalAnalyzer analyzer(streamReader);
		LexicalBuffer tokens = LexicalBuffer::from(analyzer);

		for (std::size_t i = 0; i < tokens.size(); ++i)
		{
			const SyntaxToken tok = tokens.at(i);

			if (tok.get_type() == TokenType::ForKeyword && i + 2 < tokens.size()
				&& tokens.at(i + 1).get_type() == TokenType::Identifier
				&& tokens.at(i + 2).get_type() == TokenType::InKeyword)
			{
				add_wide_if_matching(tokens.at(i + 1).get_lexeme(), prefix, out);
				continue;
			}

			if (tok.get_type() == TokenType::Identifier && i + 1 < tokens.size())
			{
				const TokenType nextType = tokens.at(i + 1).get_type();
				if (nextType == TokenType::DeclareAssignOperator)
				{
					add_wide_if_matching(tok.get_lexeme(), prefix, out);
					continue;
				}

				if (nextType == TokenType::Colon && i + 2 < tokens.size() && is_type_start_token(tokens.at(i + 2).get_type()))
				{
					add_wide_if_matching(tok.get_lexeme(), prefix, out);
					continue;
				}
			}

			if (tok.get_type() == TokenType::VarKeyword && i + 1 < tokens.size()
				&& tokens.at(i + 1).get_type() == TokenType::Identifier)
			{
				add_wide_if_matching(tokens.at(i + 1).get_lexeme(), prefix, out);
			}
		}
	}

	void CompletionEngine::collect_unqualified(std::string_view beforeCursor, std::string_view prefix, std::vector<std::string>& out) const
	{
		static constexpr const char* Keywords[] =
		{
			"and", "as", "async", "await", "bool", "break", "byte", "catch", "char",
			"continue", "default", "defer", "delegate", "else", "enum", "exit", "false",
			"float", "for", "func", "if", "in", "int", "interface", "is", "new", "nint",
			"not", "null", "or", "private", "public", "quit", "return", "static", "string",
			"struct", "then", "this", "throw", "true", "try", "unless", "until", "using",
			"void", "weak", "while"
		};

		for (const char* kw : Keywords)
			add_if_matching(kw, prefix, out);

		SymbolTable& table = m_model.get_table();

		for (const StatementSyntax* stmt : m_statements)
		{
			const VariableStatementSyntax* varStmt = extract_variable_statement(stmt);
			if (varStmt == nullptr)
				continue;

			SyntaxSymbol* sym = table.lookup_symbol(varStmt);
			if (sym != nullptr)
				add_wide_if_matching(sym->get_name(), prefix, out);
			else
				add_wide_if_matching(varStmt->get_identifier().get_lexeme(), prefix, out);
		}

		collect_in_buffer_declarations(beforeCursor, prefix, out);

		NamespaceSymbol* root = table.get_root_namespace();
		if (root != nullptr)
		{
			add_namespace_children(root, prefix, out);
			add_namespace_members(root, prefix, out);

			if (NamespaceSymbol* interactiveNs = root->lookup(L"__InteractiveNamespace__"))
			{
				add_namespace_children(interactiveNs, prefix, out);
				add_namespace_members(interactiveNs, prefix, out);
			}

			for (const UsingDirectiveSyntax* directive : m_usings)
			{
				if (NamespaceSymbol* imported = resolve_using_namespace(directive))
				{
					add_namespace_children(imported, prefix, out);
					add_namespace_members(imported, prefix, out);
				}
			}
		}

		if (m_classSymbol != nullptr)
		{
			for (MethodSymbol* method : m_classSymbol->methods)
			{
				if (method != nullptr && method->get_name() != L"Main")
					add_wide_if_matching(method->get_name(), prefix, out);
			}

			for (FieldSymbol* field : m_classSymbol->fields)
			{
				if (field != nullptr)
					add_wide_if_matching(field->get_name(), prefix, out);
			}

			for (PropertySymbol* prop : m_classSymbol->properties)
			{
				if (prop != nullptr)
					add_wide_if_matching(prop->get_name(), prefix, out);
			}
		}
	}

	void CompletionEngine::collect(std::string_view editBuffer, std::size_t pos, std::size_t& replaceStart, std::vector<std::string>& out) const
	{
		const CompletionQuery query = parse_completion_query(editBuffer, pos);
		replaceStart = query.replaceStart;

		switch (query.kind)
		{
			case CompletionQueryKind::None:
				return;

			case CompletionQueryKind::UsingDirective:
				add_namespace_children(m_model.get_table().get_root_namespace(), query.prefix, out);
				finalize_candidates(out);
				return;

			case CompletionQueryKind::NamespaceQualified:
			{
				if (NamespaceSymbol* ns = resolve_namespace_chain(query.namespaceQualifier))
				{
					add_namespace_children(ns, query.prefix, out);
					if (!query.inUsingStatement)
						add_namespace_members(ns, query.prefix, out);

					finalize_candidates(out);
				}

				return;
			}

			case CompletionQueryKind::MemberAccess:
			{
				const std::string_view beforeCursor = editBuffer.substr(0, query.replaceStart);
				const ResolvedTarget target = resolve_access_chain(query.accessSteps, beforeCursor);
				if (target.type == nullptr)
					return;

				StructSymbol* searchType = search_type_of(unwrap_nullable_type(target.type));
				std::unordered_set<StructSymbol*> visited;
				collect_type_members(searchType, target.isStatic, query.prefix, visited, out);

				if (!target.isStatic)
					collect_extension_methods(target.type, searchType, query.prefix, out);

				finalize_candidates(out);
				return;
			}

			case CompletionQueryKind::Unqualified:
				collect_unqualified(editBuffer.substr(0, query.replaceStart), query.prefix, out);
				finalize_candidates(out);
				return;
		}
	}
}
