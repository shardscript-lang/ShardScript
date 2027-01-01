#include "InteractiveConsole.hpp"

#include "CompletionEngine.hpp"
#include "InputCompleteness.hpp"

#include "../StandardLibrary.hpp"
#include "../utilities/console.hpp"

#include <exception>
#include <iostream>
#include <string>
#include <vector>

using namespace shard;
using namespace shard::interpreter;

namespace
{
	template<typename T>
	std::span<T> span_of(gmt::vector<T>& values)
	{
		return std::span<T>(values.data(), values.size());
	}

	SyntaxToken make_token(TokenType type, const wchar_t* lexeme)
	{
		return SyntaxToken(type, lexeme, TextLocation(), false);
	}
}

InteractiveConsole::InteractiveConsole(CompilationContext& context) :
	m_tree(context.get_syntax_tree()),
	m_model(context.get_semantic_model()),
	m_pragmatic(context.get_pragmatic_model()),
	m_diagnostics(context.get_diagnostics()),
	m_parser(m_tree, m_diagnostics)
{
	gmt::Arena& arena = m_tree.get_arena();

	m_unit = arena.emplace_obj<TranslationUnitSyntax>();

	m_namespaceName.push_back(make_token(TokenType::Identifier, L"__InteractiveNamespace__"));
	NamespaceDirectiveSyntax* namespaceDirective = arena.emplace_obj<NamespaceDirectiveSyntax>(m_unit);
	namespaceDirective->set_namespace_keyword(make_token(TokenType::NamespaceKeyword, L"namespace"));
	namespaceDirective->set_qualifier(span_of(m_namespaceName));
	m_unit->set_namespace(namespaceDirective);

	m_class = arena.emplace_obj<StructDeclarationSyntax>(m_unit);
	m_class->set_declare_token(make_token(TokenType::StructKeyword, L"struct"));
	m_class->set_identifier(make_token(TokenType::Identifier, L"__InteractiveClass__"));

	m_entryDeclaration = arena.emplace_obj<FunctionDeclarationSyntax>(m_class);
	m_entryDeclaration->set_declare_token(make_token(TokenType::FunctionKeyword, L"func"));
	m_entryDeclaration->set_identifier(make_token(TokenType::Identifier, L"Main"));

	m_entryModifiers.push_back(make_token(TokenType::StaticKeyword, L"static"));
	m_entryDeclaration->set_modifiers(span_of(m_entryModifiers));

	PredefinedTypeSyntax* returnType = arena.emplace_obj<PredefinedTypeSyntax>(m_entryDeclaration);
	returnType->set_type_token(make_token(TokenType::VoidKeyword, L"void"));
	m_entryDeclaration->set_return_type(returnType);
	m_entryDeclaration->set_parameters_list(arena.emplace_obj<ParametersListSyntax>(m_entryDeclaration));

	m_entryBody = arena.emplace_obj<StatementsBlockSyntax>(m_entryDeclaration);
	m_entryDeclaration->set_body(m_entryBody);

	m_unitMembers.push_back(m_class);
	m_classMembers.push_back(m_entryDeclaration);

	sync_usings();
	sync_unit_members();
	sync_class_members();
	sync_statements();

	m_tree.add_unit(m_unit);
}

void InteractiveConsole::sync_usings()
{
	m_unit->set_usings(span_of(m_usings));
}

void InteractiveConsole::sync_unit_members()
{
	m_unit->set_members(span_of(m_unitMembers));
}

void InteractiveConsole::sync_class_members()
{
	m_class->set_members(span_of(m_classMembers));
}

void InteractiveConsole::sync_statements()
{
	m_entryBody->set_statements(span_of(m_statements));
}

void InteractiveConsole::report_diagnostics()
{
	if (!m_diagnostics.has_errors() && !m_diagnostics.has_warns())
		return;

	m_diagnostics.write_diagnostics_pretty(std::wcerr);
	m_diagnostics.reset();
}

bool InteractiveConsole::analyze()
{
	SemanticAnalyzer semanter(m_diagnostics);
	semanter.analyze(m_tree, m_model);

	PragmaticAnalyzer pragmaticAnalyzer(m_diagnostics);
	pragmaticAnalyzer.analyze(m_tree, m_model, m_pragmatic);

	if (!m_diagnostics.has_errors())
	{
		report_diagnostics();
		return true;
	}

	report_diagnostics();
	return false;
}

void InteractiveConsole::evaluate_using(LexicalBuffer& buffer)
{
	UsingDirectiveSyntax* directive = m_parser.parse_using(buffer, m_unit);
	if (directive == nullptr || directive->get_qualifier().empty())
	{
		report_diagnostics();
		return;
	}

	m_usings.push_back(directive);
	sync_usings();

	if (analyze())
		return;

	m_usings.pop_back();
	sync_usings();
}

MemberDeclarationSyntax* InteractiveConsole::read_member(LexicalBuffer& buffer, SyntaxNode* parent, gmt::wstring& fullInput)
{
	if (!read_multiline_input(buffer, false, fullInput))
		return nullptr;

	MemberDeclarationSyntax* member = m_parser.parse_member(buffer, parent);
	if (member == nullptr)
	{
		report_diagnostics();
		return nullptr;
	}

	if (!is_supported_member(member->get_kind()))
	{
		m_diagnostics.report_error(member->get_identifier(), L"Only methods and type declarations are supported in interactive mode");
		report_diagnostics();
		return nullptr;
	}

	if (member->get_kind() != SyntaxKind::FunctionDeclaration)
		return member;

	FunctionDeclarationSyntax* function = static_cast<FunctionDeclarationSyntax*>(member);
	const std::span<const SyntaxToken> modifiers = function->get_modifiers();

	bool isStatic = false;
	for (const SyntaxToken& modifier : modifiers)
	{
		if (modifier.get_type() == TokenType::StaticKeyword)
		{
			isStatic = true;
			break;
		}
	}

	// the prompt has no instance to call through, so a method typed without a modifier
	// is static here rather than rejected at the call site
	if (!isStatic)
	{
		gmt::Arena& arena = m_tree.get_arena();
		std::span<SyntaxToken> updated = arena.emplace_array<SyntaxToken>(modifiers.size() + 1);

		for (std::size_t i = 0; i < modifiers.size(); ++i)
			updated[i] = modifiers[i];

		updated[modifiers.size()] = make_token(TokenType::StaticKeyword, L"static");
		function->set_modifiers(updated);
	}

	return member;
}

StatementSyntax* InteractiveConsole::read_statement(LexicalBuffer& buffer, gmt::wstring& fullInput)
{
	if (buffer.size() == 0)
		return nullptr;

	const SyntaxToken first = buffer.first();
	const SyntaxToken last = buffer.last();
	const bool blockStatement = is_statement_keyword(first.get_type());

	if (blockStatement || last.get_type() == TokenType::Semicolon)
	{
		if (!read_multiline_input(buffer, false, fullInput))
			return nullptr;

		StatementSyntax* statement = m_parser.parse_statement(buffer, m_entryBody);
		if (statement == nullptr)
			report_diagnostics();

		return statement;
	}

	// an expression prompt line is a discarded statement to the parser, so it needs the
	// terminator the user did not type; the emitter still keeps its value for the prompt
	if (!read_multiline_input(buffer, true, fullInput))
		return nullptr;

	buffer.push_back(make_token(TokenType::Semicolon, L";"));

	StatementSyntax* statement = m_parser.parse_statement(buffer, m_entryBody);
	if (statement == nullptr)
		report_diagnostics();

	return statement;
}

bool InteractiveConsole::emit_member(MemberDeclarationSyntax* member)
{
	if (member == nullptr)
		return false;

	const std::size_t before = m_program->get_text_section().size();

	ByteCodeEmitter emitter(*m_program, m_model, m_pragmatic, m_diagnostics);

	switch (member->get_kind())
	{
		case SyntaxKind::FunctionDeclaration:
			emitter.visit_function_declaration(static_cast<FunctionDeclarationSyntax*>(member));
			break;

		case SyntaxKind::StructDeclaration:
			emitter.visit_struct_declaration(static_cast<StructDeclarationSyntax*>(member));
			break;

		// an interface, an enum and a delegate declare no body, so they need no code
		default:
			return true;
	}

	if (!m_diagnostics.has_errors())
		return true;

	// the body never became reachable: drop the bytes it wrote and report the refusal
	m_program->get_text_section().resize(before);
	report_diagnostics();
	return false;
}

bool InteractiveConsole::emit_statement(StatementSyntax* statement, std::size_t& offset)
{
	const std::size_t before = m_program->get_text_section().size();

	ByteCodeEmitter emitter(*m_program, m_model, m_pragmatic, m_diagnostics);
	offset = emitter.emit_interactive_statement(m_entryPoint, statement);

	if (!m_diagnostics.has_errors())
		return true;

	m_program->get_text_section().resize(before);
	report_diagnostics();
	return false;
}

void InteractiveConsole::remove_declared_member(MemberDeclarationSyntax* member)
{
	if (member == nullptr)
		return;

	SyntaxSymbol* symbol = m_model.get_table().lookup_symbol(member);
	if (symbol == nullptr)
		return;

	// a type is declared in the interactive namespace; a method, in the implicit class
	if (symbol->is_type())
	{
		NamespaceSymbol* space = m_model.get_table().get_root_namespace()->lookup(L"__InteractiveNamespace__");
		if (space == nullptr)
			return;

		gmt::vector<SyntaxSymbol*>& members = space->members;
		for (auto it = members.begin(); it != members.end(); ++it)
		{
			if (*it != symbol)
				continue;

			members.erase(it);
			return;
		}

		return;
	}

	if (m_classSymbol == nullptr)
		return;

	gmt::vector<MethodSymbol*>& methods = m_classSymbol->methods;
	for (auto it = methods.begin(); it != methods.end(); ++it)
	{
		if (*it != symbol)
			continue;

		methods.erase(it);
		return;
	}
}

void InteractiveConsole::print_result(ObjectInstance value)
{
	if (value == nullptr)
		return;

	std::wcout << PrimitiveMath::to_display_string(value) << std::endl;
}

void InteractiveConsole::run_line(const gmt::wstring& line, gmt::wstring& fullInput)
{
	StringStreamReader streamReader(L"Interactive console", line);
	LexicalAnalyzer analyzer(streamReader);
	LexicalBuffer buffer = LexicalBuffer::from(analyzer);

	if (!buffer.can_consume())
		return;

	const SyntaxToken first = buffer.current();
	if (first.get_type() == TokenType::Semicolon)
		return;

	if (first.get_type() == TokenType::UsingKeyword)
	{
		evaluate_using(buffer);
		return;
	}

	const SyntaxToken second = buffer.size() > 1 ? buffer.at(1) : SyntaxToken();
	bool memberDeclaration = is_member_declaration(first.get_type(), second.get_type());

	// 'name: Type' is a variable declaration at the prompt, not a struct field
	if (first.get_type() == TokenType::Identifier && second.get_type() == TokenType::Colon)
		memberDeclaration = false;

	if (memberDeclaration)
	{
		// a type belongs beside the implicit class in the namespace; a method belongs in
		// the class, because that is the only scope the prompt can call through
		const bool typeDeclaration = is_type_declaration_keyword(first.get_type());
		SyntaxNode* parent = typeDeclaration ? static_cast<SyntaxNode*>(m_unit) : static_cast<SyntaxNode*>(m_class);
		gmt::vector<MemberDeclarationSyntax*>& members = typeDeclaration ? m_unitMembers : m_classMembers;

		MemberDeclarationSyntax* member = read_member(buffer, parent, fullInput);
		if (member == nullptr)
			return;

		members.push_back(member);
		if (typeDeclaration)
			sync_unit_members();
		else
			sync_class_members();

		if (!analyze() || !emit_member(member))
		{
			remove_declared_member(member);
			members.pop_back();
			if (typeDeclaration)
				sync_unit_members();
			else
				sync_class_members();

			return;
		}

		return;
	}

	StatementSyntax* statement = read_statement(buffer, fullInput);
	if (statement == nullptr)
		return;

	m_statements.push_back(statement);
	sync_statements();

	if (!analyze())
	{
		m_statements.pop_back();
		sync_statements();
		return;
	}

	std::size_t offset = 0;
	if (!emit_statement(statement, offset))
	{
		m_statements.pop_back();
		sync_statements();
		return;
	}

	ObjectInstance result = m_runtimer->run_interactive(m_entryPoint, offset);
	print_result(result);

	if (m_runtimer->get_has_unhandled_exception())
		write_exception_pretty(std::wcerr, *m_runtimer, m_runtimer->get_unhandled_exception(), true);
}

void InteractiveConsole::Run(ApplicationDomain& domain)
{
	m_program = &domain.get_program();
	m_runtimer = &domain.get_virtual_machine();
	m_entryPoint = m_program->get_entry_point();

	std::wcout << L"ShardScript Interactive Console v" << gmt::utf8_to_wide(SHARDSCRIPT_VERSION) << std::endl;
	std::wcout << L"Type 'exit' or 'quit' to exit" << std::endl;

	if (m_entryPoint == nullptr)
	{
		std::wcerr << L"### Interactive entry point was not emitted" << std::endl;
		return;
	}

	SyntaxSymbol* classSymbol = m_model.get_table().lookup_symbol(m_class);
	if (classSymbol != nullptr && classSymbol->is_type())
		m_classSymbol = static_cast<StructSymbol*>(classSymbol);

	init_readline("... ", 500,
		[this](std::string_view editBuffer, std::size_t pos, std::vector<CompletionCandidate>& completions)
		{
			CompletionEngine engine(m_model, m_classSymbol, span_of(m_usings), span_of(m_statements));

			std::size_t start = pos;
			std::vector<std::string> matches;
			engine.collect(editBuffer, pos, start, matches);

			completions.reserve(matches.size());
			for (std::string& match : matches)
				completions.push_back({ std::move(match), start, pos });
		},
		[](std::string_view editBuffer) -> bool
		{
			return is_input_complete(gmt::utf8_to_wide(editBuffer));
		});

	struct ReadlineGuard
	{
		~ReadlineGuard()
		{
			shutdown_readline();
		}
	} guard;

	while (true)
	{
		try
		{
			move_to_new_line_if_needed();

			gmt::wstring line;
			const ReadLineStatus status = read_prompt_line(">>> ", line);
			if (status == ReadLineStatus::Eof)
				break;

			if (status == ReadLineStatus::Cancelled || line.empty())
				continue;

			if (line == L"exit" || line == L"quit")
				break;

			gmt::wstring fullInput = line;
			run_line(line, fullInput);

			const gmt::string utf8History = gmt::wide_to_utf8(fullInput);
			add_readline_history(std::string(utf8History.data(), utf8History.size()));
		}
		catch (const std::exception& error)
		{
			std::wcerr << L"### Runtime error: " << gmt::utf8_to_wide(error.what()) << std::endl;
		}
		catch (...)
		{
			std::wcerr << L"### Unknown error occurred" << std::endl;
		}
	}
}
