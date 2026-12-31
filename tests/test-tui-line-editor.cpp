/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: terminal-independent single-line editing regressions.
 */

#include <cassert>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

#include "tui/LineEditor.h"
#include "tui/TerminalInput.h"

namespace
{
using i2p::tui::LineEditor;
using namespace i2p::tui::terminal;
using Profile = LineEditor::Profile;
using Result = LineEditor::Result;

constexpr int Esc = 27;
constexpr int Ctrl (char letter) { return letter & 31; }

Result Key (LineEditor & editor, int key)
{
	const auto result = editor.Handle (key);
	const auto value = editor.Text ();
	const auto [first, last] = editor.Selection ();
	assert (first <= last && last <= value.size ());
	assert (editor.Cursor () <= value.size ());
	assert (text::IsValidUtf8 (value.substr (0, editor.Cursor ())));
	assert (text::IsValidUtf8 (value.substr (editor.Cursor ())));
	assert (text::IsValidUtf8 (value.substr (first, last - first)));
	if (editor.Cursor () < value.size ()) assert (editor.Previous (editor.Next (editor.Cursor ())) == editor.Cursor ());
	if (editor.Cursor ()) assert (editor.Next (editor.Previous (editor.Cursor ())) == editor.Cursor ());
	assert (!editor.Rejected () || (value.empty () && result != Result::Submit));
	return result;
}

void Type (LineEditor & editor, std::string_view bytes)
{
	for (const char byte : bytes)
	{
		const auto result = Key (editor, static_cast<unsigned char> (byte));
		assert (result == Result::Changed || result == Result::Unchanged);
	}
}

void Meta (LineEditor & editor, int key)
{
	assert (Key (editor, Esc) == Result::Changed);
	assert (editor.Pending ());
	const auto result = Key (editor, key);
	assert (result == Result::Changed || result == Result::Unchanged);
	assert (!editor.Pending ());
}

void Normal (LineEditor & editor, std::string_view initial, bool sensitive = false)
{
	assert (editor.Reset (Profile::Vi, initial, sensitive));
	assert (editor.Mode () == "INSERT");
	Key (editor, Esc);
	assert (editor.Mode () == "NORMAL");
	Key (editor, '0');
	assert (editor.Cursor () == 0);
}

void TestBoundaries ()
{
	LineEditor editor;
	assert (editor.Reset ());
	const std::string_view units[] = { "A", "e\xCC\x81", "\xC3\xB1", "\xD0\xAF", "\xE4\xB8\xAD",
		"\xF0\x9F\x98\x80", "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8" };
	std::string expected;
	for (auto unit : units)
	{
		const auto offset = expected.size ();
		Type (editor, unit);
		expected += unit;
		assert (editor.Text () == expected && editor.Cursor () == expected.size ());
		assert (editor.Previous (editor.Cursor ()) == offset);
		assert (editor.Next (offset) == editor.Cursor ());
		assert (!editor.Pending ());
	}
	assert (editor.Next (expected.size ()) == expected.size () && editor.Previous (0) == 0);
	assert (editor.Previous (expected.size () + 10) == expected.size ());
	Key (editor, KEY_HOME);
	for (auto unit : units)
	{
		const auto pos = editor.Cursor ();
		Key (editor, KEY_RIGHT);
		assert (editor.Cursor () == pos + unit.size ());
	}
	while (!expected.empty ())
	{
		expected.resize (editor.Previous (editor.Cursor ()));
		Key (editor, KEY_BACKSPACE);
		assert (editor.Text () == expected);
	}
	Type (editor, "ac");
	Key (editor, KEY_LEFT);
	Type (editor, "b");
	assert (editor.Text () == "abc" && editor.Cursor () == 2);
	Key (editor, KEY_END);
	assert (editor.Cursor () == 3);
	Key (editor, KEY_DC);
	assert (editor.Text ().empty ());
	for (int key : { KEY_ENTER, static_cast<int> ('\r'), static_cast<int> ('\n') })
		assert (Key (editor, key) == Result::Submit);
	assert (Key (editor, Esc) == Result::Cancel);
}

void TestRefusal ()
{
	LineEditor editor;
	constexpr std::string_view accent = "\xCC\x81";
	assert (!editor.Reset (Profile::Default, "\xCC\x81yes"));
	assert (editor.Reset (Profile::Default, "yes"));
	assert (!editor.SetText (accent) && editor.Rejected ());
	assert (editor.Reset (Profile::Default, "yes"));
	Key (editor, KEY_HOME);
	assert (editor.Paste (accent) == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	Key (editor, KEY_DC);
	assert (Key (editor, 0xCC) == Result::Changed);
	assert (Key (editor, 0x81) == Result::Rejected);
	assert (editor.Reset (Profile::Default, "e"));
	assert (editor.Paste (accent) == Result::Changed);
	assert (editor.Text () == "e\xCC\x81" && editor.Previous (editor.Cursor ()) == 0);
	const std::string_view invalid[] = { "\x80", "\xC0\xAF", "\xE4\xB8", "\xED\xA0\x80", "\xF4\x90\x80\x80",
		"y\n", "y\r", "y\t", "y\x1B", "y\x7F", "y\xC2\x85", "y\xE2\x80\xA8", "y\xE2\x80\xAE", "y\xEF\xBB\xBF",
		std::string_view ("y\0n", 3) };
	for (auto value : invalid)
	{
		assert (!editor.Reset (Profile::Default, value));
		assert (editor.Rejected () && editor.Text ().empty ());
		assert (editor.Reset (Profile::Default, "y"));
		assert (editor.Paste (value) == Result::Rejected);
		assert (!editor.SetText ("y"));
		assert (Key (editor, KEY_BACKSPACE) == Result::Rejected);
		assert (Key (editor, 'y') == Result::Rejected);
		assert (Key (editor, KEY_ENTER) == Result::Rejected);
		assert (Key (editor, KEY_DC) == Result::Changed);
		assert (!editor.Rejected () && editor.Text ().empty ());
	}
	assert (editor.Reset (Profile::Default, "yes", false, 6));
	Type (editor, "\xE4\xB8\xAD");
	assert (editor.Text ().size () == 6);
	assert (Key (editor, 'x') == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (Key (editor, Esc) == Result::Cancel);
	assert (editor.Reset (Profile::Emacs, "yes", false, 5));
	Type (editor, "\xE4\xB8");
	assert (editor.Pending () && editor.Text () == "yes");
	assert (Key (editor, 0xAD) == Result::Rejected);
	assert (editor.Reset (Profile::Vi, "yes"));
	Key (editor, 0xC3);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (editor.Reset (Profile::Emacs, "yes"));
	Key (editor, 0xC3);
	assert (editor.ExpirePrefix () == Result::Rejected);
	assert (editor.Reset (Profile::Vi, "yes"));
	assert (Key (editor, KEY_PASTE_REJECTED) == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	const std::string full (text::PromptBuffer::Limit, 'a');
	assert (!editor.Reset (Profile::Default, full + "b", false, std::numeric_limits<std::size_t>::max ()));
	assert (editor.Reset (Profile::Default, full));
	assert (editor.Paste ("y") == Result::Rejected);
	assert (editor.Reset (Profile::Default, { }, false, 0));
	assert (Key (editor, 'n') == Result::Rejected);
}

void TestPasteAndPrefixes ()
{
	LineEditor editor;
	assert (editor.Reset (Profile::Vi, "ab"));
	Key (editor, KEY_LEFT);
	assert (editor.Paste ("dd:q!") == Result::Changed);
	assert (editor.Text () == "add:q!b" && editor.Cursor () == 6);
	Key (editor, Esc);
	Key (editor, 'u');
	assert (editor.Text () == "ab");
	assert (editor.Paste ("x") == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	Normal (editor, "abc");
	Type (editor, "2d");
	assert (editor.Prefix () == "2d");
	Key (editor, KEY_NONE);
	Key (editor, KEY_RESIZE);
	assert (editor.Pending ());
	assert (editor.ExpirePrefix () == Result::Changed && !editor.Pending ());
	Key (editor, 'r');
	assert (Key (editor, KEY_ENTER) == Result::Changed);
	assert (editor.Text () == "abc" && !editor.Pending ());
	assert (Key (editor, Esc) == Result::Cancel);
	assert (editor.Reset (Profile::Emacs, "x"));
	Key (editor, Ctrl ('x'));
	assert (editor.Prefix () == "C-x" && !editor.SetText ("hidden"));
	assert (editor.ExpirePrefix () == Result::Changed && !editor.Pending ());
	Key (editor, Esc);
	assert (editor.Prefix () == "M-");
	assert (editor.ExpirePrefix () == Result::Cancel);
	assert (editor.Reset (Profile::Emacs, "o"));
	assert (editor.SetText ("open-help"));
	assert (editor.Cursor () == 9 && editor.Text () == "open-help");
	Key (editor, Ctrl ('_'));
	assert (editor.Text () == "o");
	Key (editor, Ctrl ('x'));
	assert (editor.Paste ("u") == Result::Rejected);
}

void TestDecoderBoundary ()
{
	LineEditor editor;
	input::Decoder decoder;
	assert (editor.Reset (Profile::Emacs, "one two"));
	Key (editor, decoder.Feed (0, 24, 80));
	assert (decoder.Feed (Esc, 24, 80) == KEY_NONE);
	Key (editor, decoder.Feed ('b', 24, 80));
	assert (editor.Pending ());
	Key (editor, decoder.BeginRead ());
	assert (!editor.Pending () && editor.Selection ().first == 4 && editor.Selection ().second == 7);
	Key (editor, Ctrl ('w'));
	assert (editor.Text () == "one ");

	const auto paste = [&] (std::string_view sequence)
	{
		int event = KEY_NONE;
		for (char byte : sequence)
		{
			assert (event == KEY_NONE);
			event = decoder.Feed (static_cast<unsigned char> (byte), 24, 80);
		}
		return event == KEY_PASTE ? editor.Paste (decoder.TakePaste ()) : Key (editor, event);
	};
	assert (paste ("\x1B[200~:quit\x1B[201~") == Result::Changed);
	assert (editor.Text () == "one :quit");
	Key (editor, Ctrl ('_'));
	assert (editor.Text () == "one ");
	assert (paste ("\x1B[200~y\n\x1B[201~") == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (editor.Reset (Profile::Emacs, "one", false, 4));
	assert (paste ("\x1B[200~xy\x1B[201~") == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (editor.Reset (Profile::Default, "yes", true));
	assert (Key (editor, decoder.Feed (KEY_PASTE_REJECTED, 24, 80)) == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (editor.Reset (Profile::Emacs, { }, true));
	assert (paste ("\x1B[200~synthetic\x1B[201~") == Result::Changed);
	assert (decoder.BeginRead () == KEY_NONE && decoder.TakePaste ().empty ());
	assert (editor.Text () == "synthetic");
}

void TestViMotions ()
{
	LineEditor editor;
	Normal (editor, "abc.def ghi");
	Key (editor, 'w');
	assert (editor.Cursor () == 3);
	Key (editor, 'w');
	assert (editor.Cursor () == 4);
	Key (editor, 'b');
	assert (editor.Cursor () == 3);
	Key (editor, 'B');
	assert (editor.Cursor () == 0);
	Key (editor, 'e');
	assert (editor.Cursor () == 2);
	Key (editor, 'E');
	assert (editor.Cursor () == 6);
	Type (editor, "0W");
	assert (editor.Cursor () == 8);
	Type (editor, "db");
	assert (editor.Text () == "abc.ghi");
	Key (editor, 'u');
	assert (editor.Text () == "abc.def ghi");
	Type (editor, "0dw");
	assert (editor.Text () == ".def ghi");
	Type (editor, "udW");
	assert (editor.Text () == "ghi");
	Key (editor, 'u');
	Type (editor, "2d2w");
	assert (editor.Text ().empty ());
	Key (editor, 'u');
	Type (editor, "0cwq");
	assert (editor.Mode () == "INSERT" && editor.Text () == "q.def ghi");
	Key (editor, Esc);
	Key (editor, 'u');
	assert (editor.Text () == "abc.def ghi");
	Key (editor, Ctrl ('r'));
	assert (editor.Text () == "q.def ghi");
	Type (editor, "WC");
	assert (editor.Mode () == "INSERT" && editor.Text () == "q.def ");
	Type (editor, "next");
	Key (editor, Esc);
	Type (editor, "0WD");
	assert (editor.Text () == "q.def ");
	Type (editor, "ccnew");
	assert (editor.Mode () == "INSERT" && editor.Text () == "new");
}

void TestViEditing ()
{
	LineEditor editor;
	// Each pair of regional indicators replaces one glyph. The
	// second scalar must leave the following character intact.
	constexpr std::string_view flag = "\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8";
	Normal (editor, "abc");
	Key (editor, 'R');
	Type (editor, flag);
	assert (editor.Text () == std::string (flag) + "bc" && editor.Cursor () == flag.size ());
	Type (editor, flag);
	assert (editor.Text () == std::string (flag) + std::string (flag) + "c");
	Key (editor, Esc);
	Key (editor, 'u');
	assert (editor.Text () == "abc");
	Normal (editor, "ab");
	Type (editor, "i1");
	Key (editor, Esc);
	Type (editor, "a2");
	Key (editor, Esc);
	Type (editor, "A3");
	Key (editor, Esc);
	Type (editor, "O4");
	Key (editor, Esc);
	Type (editor, "o5");
	assert (editor.Text () == "412ab35");
	Normal (editor, "   abc");
	Type (editor, "Iz");
	assert (editor.Text () == "   zabc");
	Key (editor, Esc);
	Type (editor, "^2x");
	assert (editor.Text () == "   bc");
	Type (editor, "$X");
	assert (editor.Text () == "   c");
	Normal (editor, "e\xCC\x81\xE4\xB8\xAD!");
	Type (editor, "2r\xD0\xAF");
	assert (editor.Text () == "\xD0\xAF\xD0\xAF!" && editor.Cursor () == 2);
	Type (editor, "0RX\xCC\x81");
	assert (editor.Mode () == "REPLACE" && editor.Text () == "X\xCC\x81\xD0\xAF!");
	Key (editor, Esc);
	Type (editor, "0vly");
	assert (editor.Mode () == "NORMAL" && editor.Cursor () == 0);
	Key (editor, 'P');
	assert (editor.Text () == "X\xCC\x81\xD0\xAFX\xCC\x81\xD0\xAF!");
	Type (editor, "0vl");
	const auto [first, last] = editor.Selection ();
	assert (first == 0 && last == 5 && editor.Mode () == "VISUAL");
	Type (editor, "od");
	assert (editor.Text () == "X\xCC\x81\xD0\xAF!");
	Key (editor, 'V');
	assert (editor.Mode () == "VISUAL LINE" && editor.Selection ().second == editor.Text ().size ());
	Type (editor, "cxy");
	Key (editor, Esc);
	Type (editor, "0yy$p");
	assert (editor.Text () == "xyxy");
	Type (editor, "dd");
	assert (editor.Text ().empty ());
	Key (editor, 'p');
	assert (editor.Text () == "xyxy");
}

void TestEmacsEditing ()
{
	LineEditor editor;
	assert (editor.Reset (Profile::Emacs, "one two three"));
	assert (editor.Mode () == "EMACS");
	Key (editor, Ctrl ('a'));
	Meta (editor, 'f');
	assert (editor.Cursor () == 3);
	Key (editor, Ctrl ('f'));
	assert (editor.Cursor () == 4);
	Key (editor, KEY_MARK);
	assert (editor.Mode () == "MARK");
	Meta (editor, 'f');
	assert (editor.Selection ().first == 4 && editor.Selection ().second == 7);
	Key (editor, Ctrl ('x'));
	Key (editor, Ctrl ('x'));
	assert (editor.Cursor () == 4 && editor.Selection ().second == 7);
	Meta (editor, 'w');
	assert (editor.Text () == "one two three" && editor.Mode () == "EMACS");
	Key (editor, Ctrl ('e'));
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == "one two threetwo");
	Key (editor, Ctrl ('_'));
	assert (editor.Text () == "one two three");
	Meta (editor, 'b');
	assert (editor.Cursor () == 8);
	Key (editor, KEY_MARK);
	Key (editor, Ctrl ('e'));
	Key (editor, Ctrl ('w'));
	assert (editor.Text () == "one two " && editor.Cursor () == 8);
	Key (editor, Ctrl ('y'));
	Meta (editor, 'y');
	assert (editor.Text () == "one two two");
	Meta (editor, 'y');
	assert (editor.Text () == "one two three");
	Key (editor, Ctrl ('b'));
	Meta (editor, 'y');
	assert (editor.Text () == "one two three" && editor.Cursor () == 12);
	Key (editor, Ctrl ('d'));
	assert (editor.Text () == "one two thre");
	Key (editor, Ctrl ('x'));
	Key (editor, 'u');
	assert (editor.Text () == "one two three");
	Key (editor, Ctrl ('a'));
	Meta (editor, 'd');
	assert (editor.Text () == " two three");
	Key (editor, Ctrl ('e'));
	Meta (editor, KEY_BACKSPACE);
	assert (editor.Text () == " two ");
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('k'));
	assert (editor.Text ().empty ());
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == " two ");
	Key (editor, KEY_MARK);
	assert (Key (editor, Ctrl ('g')) == Result::Changed && editor.Mode () == "EMACS");
	assert (Key (editor, Ctrl ('g')) == Result::Cancel);
}

void TestEmacsWords ()
{
	LineEditor editor;
	assert (editor.Reset (Profile::Emacs, "e\xCC\x81\xE4\xB8\xAD"));
	Key (editor, Ctrl ('t'));
	assert (editor.Text () == "\xE4\xB8\xAD" "e\xCC\x81" && editor.Cursor () == 6);
	assert (editor.Reset (Profile::Emacs, "uno, dos"));
	Meta (editor, 't');
	assert (editor.Text () == "dos, uno" && editor.Cursor () == 8);
	assert (editor.Reset (Profile::Emacs, "ni\xC3\xB1o \xD1\x91\xD0\xB6 \xE4\xB8\xAD"));
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('u'));
	Key (editor, '2');
	Meta (editor, 'u');
	assert (editor.Text () == "NI\xC3\x91O \xD0\x81\xD0\x96 \xE4\xB8\xAD");
	Key (editor, Ctrl ('a'));
	Meta (editor, 'c');
	Meta (editor, 'l');
	assert (editor.Text () == "Ni\xC3\xB1o \xD1\x91\xD0\xB6 \xE4\xB8\xAD");
	Meta (editor, 'u');
	assert (editor.Cursor () == editor.Text ().size ());
}

void TestBoundedEdits ()
{
	LineEditor editor;
	assert (editor.Reset (Profile::Emacs, "abcde"));
	Key (editor, Ctrl ('u'));
	Key (editor, Ctrl ('b'));
	assert (editor.Cursor () == 1);
	Key (editor, Ctrl ('u'));
	Type (editor, "2");
	Key (editor, Ctrl ('d'));
	assert (editor.Text () == "ade");
	Key (editor, Ctrl ('u'));
	Type (editor, "0z");
	assert (editor.Text () == "ade");
	Key (editor, Ctrl ('u'));
	Type (editor, "99999999999999999999999");
	assert (editor.Prefix () == "C-u 256");
	Key (editor, 'x');
	assert (editor.Text () == "a" + std::string (256, 'x') + "de");
	Normal (editor, std::string (300, 'x'));
	Type (editor, "99999999999999999999999x");
	assert (editor.Text () == std::string (44, 'x'));
	assert (editor.Reset (Profile::Emacs, { }, false, 3));
	Key (editor, Ctrl ('u'));
	assert (Key (editor, 'x') == Result::Rejected);
	assert (editor.Reset (Profile::Vi, "abc", false, 5));
	Key (editor, Esc);
	Type (editor, "yy");
	assert (Key (editor, 'P') == Result::Rejected);
	assert (Key (editor, KEY_ENTER) == Result::Rejected);
	assert (editor.Reset (Profile::Emacs));
	for (int i = 0; i < 40; ++i) assert (editor.Paste ("x") == Result::Changed);
	for (int i = 0; i < 40; ++i) Key (editor, Ctrl ('_'));
	assert (editor.Text () == std::string (8, 'x'));
	assert (editor.Reset (Profile::Emacs, "a b c d e f g h i"));
	for (int i = 0; i < 9; ++i) Meta (editor, 127);
	assert (editor.Text ().empty ());
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == "a ");
	for (int i = 0; i < 8; ++i) Meta (editor, 'y');
	assert (editor.Text () == "a ");
}

void TestPrivateFields ()
{
	LineEditor editor;
	assert (editor.Reset (Profile::Emacs, "previous"));
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('k'));
	assert (editor.Reset (Profile::Emacs, "synthetic", true));
	Key (editor, Ctrl ('a'));
	Key (editor, KEY_MARK);
	Key (editor, Ctrl ('e'));
	Meta (editor, 'w');
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == "synthetic");
	Key (editor, Ctrl ('w'));
	assert (editor.Text ().empty ());
	Key (editor, Ctrl ('y'));
	Key (editor, Ctrl ('_'));
	assert (editor.Text ().empty ());
	assert (editor.Reset (Profile::Emacs, "one two", true, 7));
	Meta (editor, 't');
	assert (editor.Text () == "two one");
	Key (editor, Ctrl ('a'));
	Meta (editor, 'u');
	assert (editor.Text () == "TWO one");
	Key (editor, Ctrl ('_'));
	assert (editor.Text () == "TWO one");
	assert (editor.Reset (Profile::Emacs, editor.Text ().substr (4), true, 3));
	assert (editor.Text () == "one");
	Normal (editor, "synthetic", true);
	Type (editor, "yyP");
	assert (editor.Text () == "synthetic");
	Type (editor, "ddpu");
	Key (editor, Ctrl ('r'));
	assert (editor.Text ().empty ());
	Normal (editor, "public");
	Key (editor, 'p');
	assert (editor.Text () == "public");
	Type (editor, "dd");
	Normal (editor, "next");
	Type (editor, "pu");
	assert (editor.Text () == "next");
}

void TestPrivateHistory ()
{
	LineEditor editor;
	// A public field's kill ring and undo stack must not cross into a
	// secret field, and edits inside a secret field must not refill them.
	assert (editor.Reset (Profile::Emacs, "public token"));
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('k'));
	assert (editor.Text ().empty ());
	assert (editor.Reset (Profile::Emacs, "secret", true));
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == "secret");
	Meta (editor, 'y');
	assert (editor.Text () == "secret");
	Key (editor, Ctrl ('x'));
	Key (editor, 'u');
	assert (editor.Text () == "secret");
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('k'));
	assert (editor.Text ().empty ());
	Key (editor, Ctrl ('y'));
	Meta (editor, 'y');
	Key (editor, Ctrl ('_'));
	assert (editor.Text ().empty ());
	Key (editor, Ctrl ('x'));
	Key (editor, 'u');
	assert (editor.Text ().empty ());

	Normal (editor, "secret", true);
	Key (editor, 'x');
	assert (editor.Text () == "ecret");
	Key (editor, 'u');
	Key (editor, Ctrl ('r'));
	assert (editor.Text () == "ecret");

	// A new public field starts without the previous field's history.
	assert (editor.Reset (Profile::Emacs, "first"));
	Key (editor, Ctrl ('a'));
	Key (editor, Ctrl ('k'));
	assert (editor.Reset (Profile::Emacs, "second"));
	Key (editor, Ctrl ('y'));
	assert (editor.Text () == "second");
	Key (editor, Ctrl ('x'));
	Key (editor, 'u');
	assert (editor.Text () == "second");
}
}

int main ()
{
	TestBoundaries ();
	TestRefusal ();
	TestPasteAndPrefixes ();
	TestDecoderBoundary ();
	TestViMotions ();
	TestViEditing ();
	TestEmacsEditing ();
	TestEmacsWords ();
	TestBoundedEdits ();
	TestPrivateFields ();
	TestPrivateHistory ();
	return 0;
}
