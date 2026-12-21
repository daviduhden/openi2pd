/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#include <clocale>
#include <csignal>
#include <cstdlib>
#include <vector>
#include <sys/resource.h>
#include "Tunnel.h"
#include "I18N.h"
#include <ncurses.h>

// Do not let the screen macro intercept vector::clear().
#ifdef clear
#undef clear
#endif

namespace
{
	using namespace i2p::mail;
	using i2p::i18n::tr;
	namespace text = i2p::tui::terminal::text;
	struct Cancel {};

	void Row (int row, std::string_view value)
	{
		if (row < LINES && COLS > 1 && !value.empty ())
			mvaddnstr (row, 0, value.data (), static_cast<int> (text::FitLength (value, COLS - 1)));
	}

	void Screen (std::string_view label)
	{
		erase ();
		Row (0, label);
		refresh ();
	}

	std::string Input (std::string_view label, size_t limit)
	{
		std::string value;
		for (;;)
		{
			Screen (label);
			const auto visible = Display (value, false);
			auto tail = std::string_view (visible);
			while (!tail.empty () && text::FitLength (tail, COLS - 2) < tail.size ())
				tail.remove_prefix (text::Decode (tail, 0).length);
			Row (2, tail);
			refresh ();
			const int key = getch ();
			if (key == ERR || key == 27) throw Cancel {};
			if (key == '\r' || key == '\n' || key == KEY_ENTER)
			{
				Require (text::IsValidUtf8 (value) && Display (value, false) == value);
				return value;
			}
			if (key == KEY_BACKSPACE || key == 127 || key == 8) text::EraseLastUnit (value);
			else if (key >= 32 && key <= 255)
			{
				Require (value.size () < limit);
				value += static_cast<char> (key);
			}
		}
	}

	void Password (Secret & password)
	{
		flushinp ();
		Screen (tr ("Mail password (hidden)"));
		for (;;)
		{
			const int key = getch ();
			if (key == ERR || key == 27) throw Cancel {};
			if (key == '\r' || key == '\n' || key == KEY_ENTER)
			{
				Require (password.used > 0);
				return;
			}
			if (key == KEY_BACKSPACE || key == 127 || key == 8)
			{
				if (password.used) password.bytes[--password.used] = 0;
			}
			else
			{
				if (key < 32 || key > 126 || password.used >= 128)
				{
					flushinp ();
					throw Failure {};
				}
				password.bytes[password.used++] = static_cast<char> (key);
			}
		}
	}

	void Show (unsigned index, const Message & message)
	{
		const auto data = "#" + std::to_string (index) + "  " + message.from + "\n"
			+ message.subject + "\n\n" + message.body;
		std::vector<size_t> positions;
		size_t top = 0;
		int width = 0;
		for (;;)
		{
			if (width != COLS)
			{
				width = COLS;
				Require (width >= 4 && LINES >= 3);
				positions.clear ();
				for (size_t pos = 0; pos < data.size ();)
				{
					positions.push_back (pos);
					auto start = pos;
					int remaining = width - 1;
					while (pos < data.size ())
					{
						const auto unit = text::Decode (data, pos);
						if (unit.width > remaining || pos - start >= 4096) break;
						pos += unit.length;
						if (unit.codePoint == '\n') break;
						remaining -= unit.width;
					}
				}
				top = std::min (top, positions.size () - 1);
			}
			Screen (tr ("Mail · Up/Down scroll · q close"));
			for (int row = 1; row < LINES; ++row)
			{
				const auto line = top + static_cast<size_t> (row - 1);
				if (line >= positions.size ()) break;
				const auto end = line + 1 == positions.size () ? data.size () : positions[line + 1];
				auto value = std::string_view (data).substr (positions[line], end - positions[line]);
				if (value.ends_with ('\n')) value.remove_suffix (1);
				Row (row, value);
			}
			refresh ();
			const auto key = getch ();
			if (key == ERR || key == 'q' || key == 27) return;
			if (key == KEY_UP && top) --top;
			if (key == KEY_DOWN && top + 1 < positions.size ()) ++top;
		}
	}

	void Inbox (const std::string & account)
	{
		auto id = Input (tr ("Message number (empty for newest)"), 10);
		unsigned number = 0;
		if (!id.empty ())
		{
			auto parsed = std::from_chars (id.data (), id.data () + id.size (), number);
			Require (parsed.ec == std::errc {} && parsed.ptr == id.data () + id.size () && number);
		}
		const auto [index, message] = [&] ()
		{
			Secret password;
			Password (password);
			Tunnel tunnel (Service::POP3);
			return Read (tunnel, account, password.View (), number);
		} ();
		if (index) Show (index, message);
		else
		{
			Screen (tr ("Empty mailbox"));
			getch ();
		}
	}

	void Compose (const std::string & account)
	{
		const auto to = Input (tr ("Recipient without @mail.i2p"), 64);
		Require (Account (to));
		const auto subject = Input (tr ("Subject (up to 45 bytes)"), 45);
		Require (!subject.empty ());
		std::string body;
		for (;;)
		{
			auto line = Input (tr ("Message · single dot ends input · Esc cancels"), 512);
			if (line == ".") break;
			Require (body.size () + line.size () + 1 <= 16384);
			body += line + "\n";
		}
		Require (!body.empty () && COLS >= static_cast<int> (to.size ()) + 11 && LINES >= 5);
		Screen (tr ("Send to this address? [y/N]"));
		Row (2, to + "@mail.i2p");
		Row (3, subject);
		refresh ();
		const int key = getch ();
		if (key != 'y' && key != 'Y' && key != 's' && key != 'S'
			&& !((key == 0xd0) && [] { auto next = getch (); return next == 0xb4 || next == 0x94; } ()))
			return;
		try
		{
			Secret password;
			Password (password);
			Tunnel tunnel (Service::SMTP);
			Send (tunnel, account, password.View (), to, subject, body);
		}
		catch (const Failure &)
		{
			Screen (tr ("No delivery confirmation. Check before retrying."));
			getch ();
			return;
		}
		Screen (tr ("Mail accepted by server"));
		getch ();
	}
}

int main ()
{
	using namespace i2p::mail;
	rlimit disabled { 0, 0 };
	if (!isatty (STDIN_FILENO) || !isatty (STDOUT_FILENO) || setrlimit (RLIMIT_CORE, &disabled) != 0 ||
		std::signal (SIGPIPE, SIG_IGN) == SIG_ERR) return 1;
	std::setlocale (LC_CTYPE, "");
	if (MB_CUR_MAX == 1) std::setlocale (LC_CTYPE, "C.UTF-8");
	if (MB_CUR_MAX == 1 || !initscr ()) return 1;
	if (cbreak () == ERR || noecho () == ERR || keypad (stdscr, TRUE) == ERR)
	{
		endwin ();
		return 1;
	}
	int status = 0;
	try
	{
		for (;;)
		{
			Screen (tr ("I2P mail · r read · w write · q quit"));
			Row (2, tr ("Use only trusted local mail tunnels on ports 7660 and 7659."));
			refresh ();
			const int key = getch ();
			if (key == ERR || key == 'q') break;
			if (key != 'r' && key != 'w') continue;
			try
			{
				const auto account = Input (tr ("Account without @mail.i2p"), 64);
				Require (Account (account));
				if (key == 'r') Inbox (account);
				else Compose (account);
			}
			catch (const Cancel &) {}
			catch (const Failure &)
			{
				Screen (tr ("Mail operation failed"));
				getch ();
			}
		}
	}
	catch (...) { status = 1; }
	erase ();
	refresh ();
	endwin ();
	return status;
}
