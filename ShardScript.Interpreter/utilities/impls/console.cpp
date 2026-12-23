#include "../console.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

#include <linenoise.hpp>

#ifdef _WIN32
	#include <windows.h>
	#include <io.h>
#else
	#include <termios.h>
	#include <unistd.h>
#endif

#ifndef _WIN32
namespace
{
	// asks the terminal for the cursor position (DSR 6) and reads the
	// "\x1b[row;colR" reply it sends back on stdin
	int query_cursor_column()
	{
		termios saved{};
		if (tcgetattr(STDIN_FILENO, &saved) != 0)
			return 0;

		termios raw = saved;
		raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
		raw.c_cc[VMIN] = 0;
		raw.c_cc[VTIME] = 1; // one tenth of a second, so an answering terminal is not waited on forever

		if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0)
			return 0;

		const char query[] = "\x1b[6n";
		if (::write(STDOUT_FILENO, query, sizeof(query) - 1) < 0)
		{
			tcsetattr(STDIN_FILENO, TCSANOW, &saved);
			return 0;
		}

		char reply[32];
		std::size_t used = 0;
		bool complete = false;

		while (used + 1 < sizeof(reply))
		{
			const ssize_t count = ::read(STDIN_FILENO, reply + used, 1);
			if (count <= 0)
				break;

			++used;
			if (reply[used - 1] == 'R')
			{
				complete = true;
				break;
			}
		}

		tcsetattr(STDIN_FILENO, TCSANOW, &saved);

		if (!complete)
			return 0;

		reply[used] = '\0';

		const char* semicolon = std::strrchr(reply, ';');
		if (semicolon == nullptr)
			return 0;

		return std::atoi(semicolon + 1);
	}
}
#endif // _WIN32

namespace shard::interpreter
{
	void move_to_new_line_if_needed()
	{
#if defined(_WIN32)
		// the caret has to be read after everything the previous line wrote reached the
		// console, not before a buffered print is flushed
		std::wcout.flush();

		const HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
		CONSOLE_SCREEN_BUFFER_INFO info;

		if (!GetConsoleScreenBufferInfo(handle, &info))
			return;

		if (info.dwCursorPosition.X > 0)
			std::wcout << std::endl;

#else
		// the reply arrives on stdin, so the query only makes sense when both ends are a
		// terminal; a redirected run has no caret to move
		if (isatty(STDIN_FILENO) == 0 || isatty(STDOUT_FILENO) == 0)
			return;

		std::wcout.flush();
		std::fflush(stdout);

		// DSR columns are one-based: column 1 is the start of the line
		if (query_cursor_column() > 1)
			std::wcout << std::endl;

#endif
	}

	namespace
	{
		std::string g_historyPath;

		std::string resolve_history_path()
		{
#if defined(_WIN32)
			char* raw = nullptr;
			std::size_t len = 0;
			if (_dupenv_s(&raw, &len, "USERPROFILE") != 0 || raw == nullptr)
				return {};

			std::string home(raw);
			std::free(raw);
#else
			const char* raw = std::getenv("HOME");
			if (raw == nullptr || raw[0] == '\0')
				return {};

			std::string home(raw);
#endif
			if (home.empty())
				return {};

			return (std::filesystem::path(home) / ".shard_history").string();
		}
	}

	bool is_console_tty()
	{
#if defined(_WIN32)
		return _isatty(_fileno(stdin)) != 0;
#else
		return isatty(STDIN_FILENO) != 0;
#endif
	}

	void init_readline(const char* continuationPrompt, std::size_t maxHistory, CompletionProvider completion, SubmitCheck submitCheck)
	{
		linenoise::SetMultiLine(true);
		linenoise::SetFoldEnabled(false);
		linenoise::SetContinuationPrompt(continuationPrompt != nullptr ? continuationPrompt : "");
		linenoise::SetHistoryMaxLen(maxHistory);

		if (completion)
		{
			linenoise::SetCompletionCallback([provider = std::move(completion)](const char* editBuffer, std::size_t pos, std::vector<linenoise::Completion>& out)
				{
					std::vector<CompletionCandidate> matches;
					provider(std::string_view(editBuffer), pos, matches);

					out.reserve(matches.size());
					for (CompletionCandidate& candidate : matches)
						out.push_back({ std::move(candidate.text), candidate.start, candidate.end });
				});
		}
		else
		{
			linenoise::SetCompletionCallback(nullptr);
		}

		if (submitCheck)
		{
			linenoise::SetSubmitCheckCallback([check = std::move(submitCheck)](const std::string& buffer) -> bool
				{
					return check(std::string_view(buffer));
				});
		}
		else
		{
			linenoise::SetSubmitCheckCallback(nullptr);
		}

		g_historyPath.clear();
		if (is_console_tty())
		{
			g_historyPath = resolve_history_path();
			if (!g_historyPath.empty())
				linenoise::LoadHistory(g_historyPath.c_str());
		}
	}

	void shutdown_readline()
	{
		linenoise::SetCompletionCallback(nullptr);
		linenoise::SetSubmitCheckCallback(nullptr);
		if (!g_historyPath.empty())
		{
			linenoise::SaveHistory(g_historyPath.c_str());
			g_historyPath.clear();
		}
	}

	ReadLineStatus read_console_line(const char* prompt, std::string& outUtf8)
	{
		std::wcout.flush();
		std::wcerr.flush();
		std::fflush(stdout);

		const linenoise::ReadStatus status = linenoise::ReadlineWithStatus(prompt, outUtf8);
		if (status == linenoise::ReadStatus::Cancel)
			return ReadLineStatus::Cancelled;

		if (status != linenoise::ReadStatus::Done)
			return ReadLineStatus::Eof;

		while (!outUtf8.empty() && outUtf8.back() == '\r')
			outUtf8.pop_back();

		return ReadLineStatus::Line;
	}

	void add_readline_history(const std::string& utf8Line)
	{
		if (!utf8Line.empty())
			linenoise::AddHistory(utf8Line.c_str());
	}
}