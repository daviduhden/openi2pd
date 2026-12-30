/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: terminal-independent keyboard profiles and prefix handling.
 */
#ifndef OPENI2PD_TUI_KEYMAP_H
#define OPENI2PD_TUI_KEYMAP_H

#include "Commands.h"
#include "Terminal.h"
#include <charconv>
#include <chrono>
#include <span>

namespace i2p::tui::ui
{
struct KeyContext
{
	Profile profile = Profile::Default;
	View view = View::Status;
	Mode mode = Mode::Navigation;
	bool detail = false;
	bool operator== (const KeyContext &) const = default;
};

struct KeyScope
{
	std::optional<Profile> profile;
	std::optional<View> view;
	std::optional<Mode> mode;
	std::optional<bool> detail;

	bool operator== (const KeyScope &) const = default;
	bool Matches (const KeyContext & context) const
	{
		return (!profile || *profile == context.profile) && (!view || *view == context.view)
			&& (!mode || *mode == context.mode) && (!detail || *detail == context.detail);
	}

	bool Overlaps (const KeyScope & other) const
	{
		return (!profile || !other.profile || profile == other.profile) && (!view || !other.view || view == other.view)
			&& (!mode || !other.mode || mode == other.mode) && (!detail || !other.detail || detail == other.detail);
	}

	// Explicit view > mode > list/detail > profile > global.
	int Priority () const { return (view ? 8 : 0) + (mode ? 4 : 0) + (detail ? 2 : 0) + (profile ? 1 : 0); }
};

struct Binding
{
	KeyScope scope;
	std::vector<int> sequence;
	Action action;
};

inline constexpr std::array KeyNames {
	std::pair { terminal::KEY_UP, "Up"sv }, std::pair { terminal::KEY_DOWN, "Down"sv },
	std::pair { terminal::KEY_LEFT, "Left"sv }, std::pair { terminal::KEY_RIGHT, "Right"sv },
	std::pair { terminal::KEY_HOME, "Home"sv }, std::pair { terminal::KEY_END, "End"sv },
	std::pair { terminal::KEY_PPAGE, "PgUp"sv }, std::pair { terminal::KEY_NPAGE, "PgDn"sv },
	std::pair { terminal::KEY_MARK, "C-Space"sv }, std::pair { terminal::KEY_BTAB, "S-Tab"sv },
	std::pair { terminal::KEY_BACKSPACE, "Backspace"sv }, std::pair { terminal::KEY_DC, "Delete"sv },
	std::pair { terminal::KEY_ENTER, "Enter"sv }, std::pair { 9, "Tab"sv }, std::pair { 27, "Esc"sv },
	std::pair { 32, "Space"sv }, std::pair { 31, "C-_"sv }, std::pair { 61, "Equal"sv }
};

inline constexpr int NormalizeKey (int key)
{
	if (key == '\r' || key == '\n') return terminal::KEY_ENTER;
	if (key == 127) return terminal::KEY_BACKSPACE;
	if (!key) return terminal::KEY_MARK;
	return key;
}

inline std::string KeyName (int key)
{
	for (auto [code, name] : KeyNames)
		if (key == code) return std::string (name);
	if (key >= terminal::KEY_F1 && key <= terminal::KEY_F12)
		return "F" + std::to_string (key - terminal::KEY_F1 + 1);
	if (key >= 1 && key <= 26) return std::string ("C-") + static_cast<char> ('a' + key - 1);
	if (key >= 33 && key <= 126) return std::string (1, static_cast<char> (key));
	return "?";
}

inline std::string SequenceName (std::span<const int> keys)
{
	std::string result;
	for (int key : keys)
	{
		if (!result.empty ()) result += ' ';
		result += KeyName (key);
	}
	return result;
}

inline std::optional<int> ParseStroke (std::string_view word)
{
	for (auto [code, name] : KeyNames)
		if (word == name) return code;
	if (word == "C-@") return terminal::KEY_MARK;
	if (word == "C-[") return 27;
	if (word.size () == 1 && word[0] >= 33 && word[0] <= 126) return word[0];
	if (word.size () == 3 && word.starts_with ("C-") && word[2] >= 'a' && word[2] <= 'z')
		return NormalizeKey (word[2] - 'a' + 1);
	if (word.size () == 3 && word.starts_with ("S-") && word[2] >= 'a' && word[2] <= 'z')
		return word[2] - 'a' + 'A';
	if (word.size () > 1 && word.front () == 'F')
	{
		for (int key = terminal::KEY_F1; key <= terminal::KEY_F12; ++key)
			if (KeyName (key) == word) return key;
	}
	return std::nullopt;
}

inline std::vector<int> ParseSequence (std::string_view keys)
{
	if (keys.empty () || keys.size () > 64) return { };
	std::vector<int> result;
	while (!keys.empty ())
	{
		const auto end = keys.find (' ');
		auto word = keys.substr (0, end);
		if (word.starts_with ("M-"))
		{
			result.push_back (27);
			word.remove_prefix (2);
			auto value = ParseStroke (word);
			if (!value) return { };
			result.push_back (*value);
		}
		else if (auto key = ParseStroke (word)) result.push_back (*key);
		else if (word.size () > 1 && word.size () <= 4 && (word[0] == 'C' || word[0] == 'M') && word[1] == '-')
			return { };
		else if (word.size () > 1 && word.size () <= 4 && word[0] >= 'a' && word[0] <= 'z')
		{
			for (char ch : word)
			{
				if (ch < 'a' || ch > 'z') return { };
				result.push_back (ch);
			}
		}
		else return { };
		if (result.size () > 4) return { };
		if (end == keys.npos) break;
		keys.remove_prefix (end + 1);
		if (keys.empty ()) return { };
	}
	return result;
}

inline constexpr bool Repeatable (Action action)
{
	switch (action)
	{
	case Action::Up: case Action::Down: case Action::First: case Action::Last:
	case Action::PageUp: case Action::PageDown: case Action::HalfUp: case Action::HalfDown:
	case Action::PanLeft: case Action::PanRight: case Action::FindNext: case Action::FindPrevious: return true;
	default: return false;
	}
}

// A shortcut can select a registered action. It cannot provide an operand,
// impersonate a confirmation, or replay a series of administrative actions.
class Keymap
{
public:
	static constexpr size_t MaxCustom = 128;
	static constexpr int MaxCount = 9999;
	using Clock = std::chrono::steady_clock;

	Keymap ()
	{
		using enum Action;
		auto bind = [this] (std::optional<Profile> profile, std::string_view keys, Action action)
		{
			m_Defaults.push_back ({ { profile, { }, { }, { } }, ParseSequence (keys), action });
		};
		auto common = [&] (std::string_view keys, Action action) { bind ({ }, keys, action); };
		auto vi = [&] (std::string_view keys, Action action) { bind (Profile::Vi, keys, action); };
		auto emacs = [&] (std::string_view keys, Action action) { bind (Profile::Emacs, keys, action); };

		common ("Up", Up);
		common ("Down", Down);
		common ("Home", First);
		common ("End", Last);
		common ("PgUp", PageUp);
		common ("PgDn", PageDown);
		common ("Left", Previous);
		common ("Right", Next);
		common ("Tab", Next);
		common ("S-Tab", Previous);
		common ("Enter", Activate);
		common ("Space", Toggle);
		common ("F1", Help);
		common ("F2", Preferences);
		common ("F3", Search);
		common ("F4", Edit);
		common ("F5", Refresh);
		common ("F6", Focus);
		common ("F9", Config);
		common ("F10", Quit);
		common ("F11", Privacy);
		common ("F12", Palette);
		common (":", CommandLine);
		common ("C-p", Palette);
		common ("C-g", Cancel);
		bind (Profile::Default, "?", Help);
		bind (Profile::Default, "/", Search);
		bind (Profile::Default, "Esc", Cancel);

		vi ("Esc", Cancel);
		vi ("h", Previous);
		vi ("j", Down);
		vi ("k", Up);
		vi ("l", Next);
		m_Defaults.push_back ({ { Profile::Vi, View::Torrents, Mode::Navigation, false }, { 'l' }, Activate });
		vi ("gg", First);
		vi ("G", Last);
		vi ("0", LineStart);
		vi ("^", LineStart);
		vi ("$", LineEnd);
		vi ("H", Top);
		vi ("M", Middle);
		vi ("L", Bottom);
		vi ("C-d", HalfDown);
		vi ("C-u", HalfUp);
		vi ("C-f", PageDown);
		vi ("C-b", PageUp);
		vi ("C-e", Down);
		vi ("C-y", Up);
		vi ("zz", Center);
		vi ("zt", AlignTop);
		vi ("zb", AlignBottom);
		vi ("gd", Dashboard);
		vi ("gp", Peers);
		vi ("gt", Tunnels);
		vi ("gn", NetDb);
		vi ("gr", RouterInfo);
		vi ("gs", Services);
		vi ("ga", Destinations);
		vi ("gi", Torrents);
		vi ("gl", Logs);
		vi ("gc", Config);
		vi ("gh", Help);
		vi ("gx", Connections);
		vi ("C-w h", Previous);
		vi ("C-w l", Next);
		vi ("C-w j", Focus);
		vi ("C-w k", Focus);
		vi ("C-w w", Focus);
		vi ("C-w v", SplitRight);
		vi ("C-w s", SplitBelow);
		vi ("C-w q", ClosePanel);
		vi ("C-w o", Maximize);
		vi ("C-o", Back);
		vi ("Tab", Forward);
		vi ("/", Search);
		vi ("?", Reverse);
		vi ("n", FindNext);
		vi ("N", FindPrevious);
		vi ("*", FindCurrent);
		vi ("v", Visual);
		vi ("V", Lines);
		m_Defaults.push_back ({ { Profile::Vi, { }, Mode::Visual, { } }, { 'o' }, Exchange });
		m_Defaults.push_back ({ { Profile::Vi, { }, Mode::VisualLine, { } }, { 'o' }, Exchange });
		vi ("y", Copy);
		// In navigation 'd' must never fall through to a destructive
		// torrent or address book shortcut, including the second d of dd.
		vi ("d", Ignore);
		for (char k = 'a'; k <= 'z'; ++k)
		{
			vi (std::string ("m ") + k, Bookmark);
			vi (std::string ("' ") + k, Recall);
		}
		emacs ("C-n", Down);
		emacs ("C-p", Up);
		emacs ("C-f", PanRight);
		emacs ("C-b", PanLeft);
		emacs ("C-a", LineStart);
		emacs ("C-e", LineEnd);
		emacs ("M-f", PanRight);
		emacs ("M-b", PanLeft);
		emacs ("M-<", First);
		emacs ("M->", Last);
		emacs ("C-v", PageDown);
		emacs ("M-v", PageUp);
		emacs ("C-l", Center);
		emacs ("C-s", Search);
		emacs ("C-r", Reverse);
		emacs ("C-Space", Mark);
		emacs ("C-x C-x", Exchange);
		emacs ("M-w", Copy);
		emacs ("C-w", Copy);
		emacs ("C-x o", Focus);
		emacs ("C-x 0", ClosePanel);
		emacs ("C-x 1", Maximize);
		emacs ("C-x 2", SplitBelow);
		emacs ("C-x 3", SplitRight);
		emacs ("C-x b", Palette);
		emacs ("C-x k", ClosePanel);
		emacs ("C-x C-s", Save);
		emacs ("C-x C-c", Quit);
		emacs ("C-h k", DescribeKey);
		emacs ("C-h b", Bindings);
		emacs ("C-h f", DescribeCommand);
		emacs ("M-x", CommandLine);
	}

	static bool IsPrefix (std::span<const int> prefix, std::span<const int> sequence)
	{
		return prefix.size () <= sequence.size () && std::equal (prefix.begin (), prefix.end (), sequence.begin ());
	}

	bool Bind (Binding binding)
	{
		const auto & seq = binding.sequence;
		if (seq.empty () || seq.size () > 4 || m_Custom.size () >= MaxCustom) return false;
		if (binding.action != Action::Ignore && !Lookup (binding.action)) return false;
		// Reserve recovery and modal escape routes, including the native
		// shortcut prefix used when a profile shadows an existing action.
		const bool meta = seq.front () == 27 && binding.scope.profile == Profile::Emacs && seq.size () >= 2;
		if ((seq.front () == 27 && (!meta || seq[1] == 'x')) || seq.front () == 3 || seq.front () == 7 || seq.front () == '\\'
			|| seq.front () == terminal::KEY_F1 || seq.front () == terminal::KEY_F2
			|| seq.front () == terminal::KEY_F10 || seq.front () == terminal::KEY_F11 || seq.front () == terminal::KEY_F12
			|| seq.front () == ':' || (seq.front () == 21 && (!binding.scope.profile || *binding.scope.profile == Profile::Emacs)))
			return false;
		if ((!binding.scope.profile || *binding.scope.profile == Profile::Vi) && seq.front () >= '1' && seq.front () <= '9')
			return false;
		for (int key : std::span<const int> (seq).subspan (meta ? 1 : 0))
			if (key == 7 || key == 3 || key == 27 || key == terminal::KEY_NONE) return false;
		for (const auto & existing : m_Custom)
		{
			if (!existing.scope.Overlaps (binding.scope)) continue;
			if (seq == existing.sequence)
			{
				if (binding.scope.Priority () == existing.scope.Priority ()) return false;
			}
			else if (IsPrefix (seq, existing.sequence) || IsPrefix (existing.sequence, seq)) return false;
		}
		for (const auto & builtIn : m_Defaults)
		{
			if (!binding.scope.Overlaps (builtIn.scope) || builtIn.sequence == seq) continue;
			if (IsPrefix (seq, builtIn.sequence) || IsPrefix (builtIn.sequence, seq)) return false;
		}
		m_Custom.push_back (std::move (binding));
		CancelSequence ();
		return true;
	}

	void ResetBindings () { m_Custom.clear (); CancelSequence (); }
	const std::vector<Binding> & Custom () const { return m_Custom; }

	// The same resolved table drives dispatch, completion hints and help.
	std::vector<const Binding *> Bindings (const KeyContext & context) const
	{
		std::vector<const Binding *> bindings;
		for (const auto * group : { &m_Defaults, &m_Custom })
			for (const auto & entry : *group)
				if (entry.scope.Matches (context) && Resolve (context, entry.sequence) == &entry
					&& entry.action != Action::Ignore)
					bindings.push_back (&entry);
		return bindings;
	}

	std::string Hint (const KeyContext & context, Action action) const
	{
		for (const auto * group : { &m_Custom, &m_Defaults })
			for (const auto & item : *group)
				if (item.action == action && item.scope.Matches (context)
					&& Resolve (context, item.sequence) == &item) return SequenceName (item.sequence);
		return { };
	}

	std::span<const int> Prefix () const { return m_Prefix; }
	bool Pending () const { return !m_Prefix.empty () || m_Count || m_Universal || m_Legacy; }
	std::string Display () const
	{
		if (m_Legacy) return "\\";
		return (m_Universal ? "C-u " : "") + (m_Count ? std::to_string (m_Count) + " " : "")
			+ SequenceName (m_Prefix);
	}

	void CancelSequence ()
	{
		m_Expired = false;
		m_Prefix.clear ();
		m_Count = 0;
		m_Universal = m_Digits = m_Legacy = false;
	}

	Intent Expire (Clock::time_point now)
	{
		if (!Pending () || now < m_Deadline) return { };
		Action result = Action::Ignore;
		if (m_Prefix.size () == 1 && m_Prefix.front () == 27) result = Action::Cancel;
		if (m_Prefix.size () == 1 && m_Prefix.front () == 8) result = Action::Help;
		CancelSequence ();
		// Expiry between reads and expiry inside Feed must both
		// consume the suffix of an abandoned command. A late 'x'
		// after 'g' must never reach the start-all compatibility key.
		m_Expired = true;
		return { result };
	}

	Intent Feed (const KeyContext & context, int code, Clock::time_point now, std::chrono::milliseconds timeout)
	{
		const int key = NormalizeKey (code);
		if (std::exchange (m_Expired, false) && key != 7 && key != 27 && key != '\\'
			&& key != terminal::KEY_CTRL_C && key < terminal::KEY_UP)
			return { Action::Invalid };
		if (Pending () && (context != m_Context || now >= m_Deadline))
		{
			// A delayed suffix must never become an unrelated command.
			CancelSequence ();
			return { Action::Invalid };
		}
		m_Context = context;
		m_Deadline = now + timeout;
		if (key == 7 || (key == 27 && (!m_Prefix.empty () || m_Legacy || context.profile != Profile::Emacs)))
		{
			CancelSequence ();
			return { Action::Cancel };
		}
		if (m_Legacy)
		{
			CancelSequence ();
			return { Action::Legacy, 1, key };
		}
		if (m_Prefix.empty () && key == '\\' && !m_Count)
		{
			m_Legacy = true;
			return { Action::Pending };
		}
		if (m_Prefix.empty () && context.profile == Profile::Emacs && key == 21)
		{
			m_Universal = true;
			m_Count = std::min (MaxCount, m_Count ? m_Count * 4 : 4);
			return { Action::Pending };
		}
		if (m_Prefix.empty () && (context.profile == Profile::Vi || m_Universal)
			&& key >= '0' && key <= '9' && (key != '0' || m_Count))
		{
			if (m_Universal && !m_Digits) m_Count = 0;
			m_Digits = true;
			m_Count = std::min (MaxCount, m_Count * 10 + key - '0');
			return { Action::Pending };
		}
		if (key == terminal::KEY_CTRL_C && (m_Prefix.size () != 1 || m_Prefix.front () != 24))
		{
			CancelSequence ();
			return { Action::Quit };
		}
		m_Prefix.push_back (key);
		const auto * binding = Resolve (context, m_Prefix);
		if (!binding)
		{
			for (const auto * group : { &m_Custom, &m_Defaults })
				for (const auto & entry : *group)
					if (entry.scope.Matches (context) && IsPrefix (m_Prefix, entry.sequence))
						return { Action::Pending };
		}
		const bool single = m_Prefix.size () == 1;
		const auto count = m_Count;
		const bool counted = m_Universal || m_Count;
		CancelSequence ();
		if (!binding)
		{
			if (!single || counted || context.mode != Mode::Navigation) return { Action::Invalid };
			// A stray editing key such as Vi x must not become a
			// session-wide action. Legacy shortcuts remain available
			// explicitly with backslash in every navigation profile.
			if (context.profile != Profile::Default && key != 'q' && key != 'Q'
				&& !(context.view == View::Torrents && (key == '[' || key == ']' || key == ',' || key == '.')))
				return { Action::Invalid };
			return { Action::Legacy, 1, key };
		}
		const auto action = binding->action;
		if (counted && !Repeatable (action)) return { Action::Invalid };
		if (counted && !count) return { };
		return { action, std::max (count, 1), key, { }, counted };
	}

private:
	const Binding * Resolve (const KeyContext & context, std::span<const int> sequence) const
	{
		for (const auto * group : { &m_Custom, &m_Defaults })
		{
			const Binding * best = nullptr;
			for (const auto & entry : *group)
				if (entry.scope.Matches (context) && std::ranges::equal (entry.sequence, sequence)
					&& (!best || entry.scope.Priority () > best->scope.Priority ()))
					best = &entry;
			if (best) return best;
		}
		return nullptr;
	}

	KeyContext m_Context { };
	Clock::time_point m_Deadline { };
	std::vector<int> m_Prefix;
	std::vector<Binding> m_Defaults, m_Custom;
	int m_Count = 0;
	bool m_Universal = false, m_Digits = false, m_Legacy = false;
	bool m_Expired = false;
};
}
#endif
