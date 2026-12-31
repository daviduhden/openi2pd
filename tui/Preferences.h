/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private, declarative console preferences. These settings
 * never select a socket or authorize a change to the running router.
 */
#ifndef OPENI2PD_TUI_PREFERENCES_H
#define OPENI2PD_TUI_PREFERENCES_H

#include "Dashboard.h"
#include "Keymap.h"
#include <cstdint>
#include <set>

namespace i2p::tui::ui
{
struct Preferences
{
	Profile profile = Profile::Default;
	std::string theme = "auto", language;
	Dashboard dashboard;
	Keymap keymap;
	std::chrono::milliseconds timeout { 500 };
	bool mouse = false, hints = true, showMode = true, palette = true;
	bool numbers = false, relative = false, ignoreCase = true, compact = false;
	bool reduceMotion = false, borders = true, ascii = false, privacy = false;
	// Persisted first-run marker. Older files omit this key and remain
	// valid; the Welcome overlay records its dismissal or completion.
	bool welcomeSeen = false;

	static constexpr size_t FileLimit = 32 * 1024;
	static constexpr std::array Modes { "normal"sv, "visual"sv, "visual-line"sv, "mark"sv };

	// Keep persisted and interactive names together. A change to a default
	// affects the full profile loaded on the next explicit reload.
	struct Flag
	{
		std::string_view key, option;
		bool Preferences::*value;
		bool inverted;
	};
	static constexpr std::array Flags {
		Flag { "mouse", "mouse", &Preferences::mouse, false },
		Flag { "show-key-hints", "hints", &Preferences::hints, false },
		Flag { "show-mode", "mode", &Preferences::showMode, false },
		Flag { "command-palette", "palette", &Preferences::palette, false },
		Flag { "numbers", "number", &Preferences::numbers, false },
		Flag { "relative-numbers", "relativenumber", &Preferences::relative, false },
		Flag { "ignore-case", "ignorecase", &Preferences::ignoreCase, false },
		Flag { "compact", "compact", &Preferences::compact, false },
		Flag { "reduce-motion", "motion", &Preferences::reduceMotion, true },
		Flag { "borders", "borders", &Preferences::borders, false },
		Flag { "ascii", "ascii", &Preferences::ascii, false },
		Flag { "privacy", "privacy", &Preferences::privacy, false }
	};

	bool Set (std::string_view option)
	{
		bool enable = !option.starts_with ("no");
		if (!enable) option.remove_prefix (2);
		for (auto flag : Flags)
			if (flag.option == option)
			{
				this->*flag.value = (enable != flag.inverted);
				return true;
			}
		return false;
	}

	// Zero is success. A positive diagnostic identifies the first rejected
	// line without copying any part of the untrusted file to the terminal.
	size_t Load (std::string_view input)
	{
		if (input.size () > FileLimit) return 1;
		Preferences candidate;
		std::set<std::string_view> seen;
		bool settings = false;
		std::optional<KeyScope> bindings;
		size_t lineNumber = 0;
		while (!input.empty ())
		{
			++lineNumber;
			const auto end = input.find ('\n');
			auto line = Trim (input.substr (0, end));
			input.remove_prefix (end == input.npos ? input.size () : end + 1);
			if (line.size () > 512 || line.find ('\0') != line.npos) return lineNumber;
			if (line.empty () || line.starts_with ('#') || line.starts_with (';')) continue;
			if (line.front () == '[')
			{
				if (!line.ends_with (']')) return lineNumber;
				settings = line == "[tui]";
				bindings.reset ();
				if (settings) continue;
				bindings = ParseScope (line.substr (1, line.size () - 2));
				if (!bindings) return lineNumber;
				continue;
			}
			const auto split = line.find ('=');
			if (split == line.npos) return lineNumber;
			auto key = Trim (line.substr (0, split));
			auto value = Trim (line.substr (split + 1));
			if (key.empty () || value.empty ()) return lineNumber;
			if (bindings)
			{
				auto sequence = ParseSequence (key);
				const auto * command = Lookup (value);
				if (!command && value != "disabled") return lineNumber;
				if (command && !ValidArgument (command->argument, "")) return lineNumber;
				if (!candidate.keymap.Bind ({ *bindings, std::move (sequence), command ? command->action : Action::Ignore }))
					return lineNumber;
			}
			else if (!settings || !seen.insert (key).second || !candidate.Apply (key, value)) return lineNumber;
		}
		*this = std::move (candidate);
		return 0;
	}

	std::string Serialize (bool bindingsOnly = false) const
	{
		std::string text = "[tui]\nkeymap = ";
		text += ProfileIds[static_cast<size_t> (profile)];
		text += '\n';
		if (!bindingsOnly)
		{
			text += "theme = " + theme + "\n";
			if (!language.empty ()) text += "language = " + language + "\n";
			text += "dashboard = " + dashboard.Order () + "\n";
			text += "sequence-timeout = " + std::to_string (timeout.count ()) + "\n";
			for (auto flag : Flags)
			{
				text += flag.key;
				text += this->*flag.value ? " = true\n" : " = false\n";
			}
			text += "welcome-seen = ";
			text += welcomeSeen ? "true\n" : "false\n";
		}
		std::string previous;
		for (const auto & binding : keymap.Custom ())
		{
			const auto & scope = binding.scope;
			if (bindingsOnly && scope.profile && scope.profile != profile) continue;
			std::string section = "[tui.keybindings";
			auto add = [&] (std::string_view id) { section += '.'; section += id; };
			if (scope.profile) add (ProfileIds[static_cast<size_t> (*scope.profile)]);
			if (scope.view) add (ViewIds[static_cast<size_t> (*scope.view)]);
			if (scope.mode) add (Modes[static_cast<size_t> (*scope.mode)]);
			if (scope.detail) add (*scope.detail ? "detail" : "list");
			section += "]\n";
			if (section != previous) text += "\n" + section;
			previous = std::move (section);
			text += SequenceName (binding.sequence) + " = ";
			const auto * command = Lookup (binding.action);
			text += command ? command->id : "disabled"sv;
			text += '\n';
		}
		return text;
	}

private:
	static std::string_view Trim (std::string_view value)
	{
		const auto first = value.find_first_not_of (" \t\r");
		if (first == value.npos) return { };
		return value.substr (first, value.find_last_not_of (" \t\r") - first + 1);
	}

	static std::optional<KeyScope> ParseScope (std::string_view section)
	{
		constexpr auto base = "tui.keybindings"sv;
		if (!section.starts_with (base)) return std::nullopt;
		section.remove_prefix (base.size ());
		KeyScope scope;
		while (!section.empty ())
		{
			if (section.front () != '.') return std::nullopt;
			section.remove_prefix (1);
			const auto end = section.find ('.');
			const auto field = section.substr (0, end);
			section.remove_prefix (field.size ());
			if (auto profile = ParseProfile (field); profile && !scope.profile) scope.profile = *profile;
			else if (auto view = std::ranges::find (ViewIds, field); view != ViewIds.end () && !scope.view)
				scope.view = static_cast<View> (view - ViewIds.begin ());
			else if (auto mode = std::ranges::find (Modes, field); mode != Modes.end () && !scope.mode)
				scope.mode = static_cast<Mode> (mode - Modes.begin ());
			else if (!scope.detail && (field == "list" || field == "detail")) scope.detail = field == "detail";
			else return std::nullopt;
		}
		if (scope.mode && scope.profile && *scope.mode != Mode::Navigation)
		{
			const auto required = *scope.mode == Mode::Mark ? Profile::Emacs : Profile::Vi;
			if (*scope.profile != required) return std::nullopt;
		}
		return scope;
	}

	bool Apply (std::string_view key, std::string_view value)
	{
		if (key == "keymap")
		{
			auto selected = ParseProfile (value);
			if (!selected) return false;
			profile = *selected;
			return true;
		}
		if (key == "theme" && ValidArgument (Argument::OptionalTheme, value)) { theme = value; return true; }
		if (key == "language" && ValidArgument (Argument::Locale, value)) { language = value; return true; }
		if (key == "dashboard") return dashboard.Set (value);
		if (key == "sequence-timeout")
		{
			unsigned ms = 0;
			const auto end = value.data () + value.size ();
			const auto [ptr, ec] = std::from_chars (value.data (), end, ms);
			if (ptr != end || ec != std::errc { } || ms < 150 || ms > 5000) return false;
			timeout = std::chrono::milliseconds (ms);
			return true;
		}
		for (auto flag : Flags)
			if (key == flag.key)
			{
				if (value != "true" && value != "false") return false;
				this->*flag.value = value == "true";
				return true;
			}
		if (key == "welcome-seen")
		{
			if (value != "true" && value != "false") return false;
			welcomeSeen = value == "true";
			return true;
		}
		return false;
	}
};

// The platform adapter exposes two fixed user-owned leaves. It never uses
// the socket or router data directory as a path to save presentation state.
class PreferenceStore
{
public:
	enum class Status { Ok, Missing, Unavailable, Changed, Unsafe, TooLarge, WriteError };
	Status Read (std::string & data);
	Status Save (std::string_view data, bool exportOnly);

private:
	std::optional<std::string> m_Observed;
	std::array<std::uintmax_t, 4> m_Identity { };
	bool m_Read = false;
};
}
#endif
