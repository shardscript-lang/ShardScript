#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace shard::interpreter
{
	struct CompletionCandidate
	{
		std::string text;
		std::size_t start;
		std::size_t end;
	};

	using CompletionProvider = std::function<void(std::string_view buffer, std::size_t cursor, std::vector<CompletionCandidate>& out)>;
	using SubmitCheck = std::function<bool(std::string_view buffer)>;

	enum class ReadLineStatus
	{
		Line,
		Cancelled,
		Eof
	};

	/// <summary>
	/// Moves the console caret to the start of the next line when the current line already
	/// holds output, so the next prompt is not drawn after a value printed without a newline.
	/// </summary>
	void move_to_new_line_if_needed();

	bool is_console_tty();

	void init_readline(const char* continuationPrompt, std::size_t maxHistory, CompletionProvider completion, SubmitCheck submitCheck);
	void shutdown_readline();

	/// <summary>
	/// Reads one UTF-8 input with interactive editing when stdin is a terminal, or plain line
	/// input when redirected.
	/// </summary>
	ReadLineStatus read_console_line(const char* prompt, std::string& outUtf8);

	void add_readline_history(const std::string& utf8Line);
}