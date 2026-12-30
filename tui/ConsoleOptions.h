/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: shared options for both terminal backends.
 */
#ifndef OPENI2PD_TUI_CONSOLE_OPTIONS_H
#define OPENI2PD_TUI_CONSOLE_OPTIONS_H

#include "Commands.h"
#include "TuiClient.h"

namespace i2p::tui
{
	/// Both platforms accept the same flags. Platform-specific resolution
	/// is limited to the data directory and endpoint syntax.
	inline i2p::expected<ClientOptions, std::string> ParseArguments (int argc, char * argv[], bool & service)
	{
		ClientOptions options;
		service = false;
		for (int i = 1; i < argc; ++i)
		{
			std::string_view arg = argv[i];
			auto value = [&] () -> std::string_view
			{
				auto equal = arg.find ('=');
				if (equal != arg.npos) return arg.substr (equal + 1);
				if (i + 1 == argc) return { };
				return argv[++i];
			};
			if (arg == "--help" || arg == "-h") options.showHelp = true;
			else if (arg == "--version") options.showVersion = true;
			else if (arg == "--watch-progress") options.watchProgress = true;
			else if (arg == "--json") options.json = true;
			else if (arg == "--query" || arg.starts_with ("--query=") || arg == "--apply" || arg.starts_with ("--apply="))
			{
				if (options.operation) return i2p::unexpected ("Choose one console operation");
				options.operation = console::Operation::Parse (arg.starts_with ("--apply"), value ());
				if (!options.operation) return i2p::unexpected ("Invalid console operation. See --help.");
			}
			else if (arg == "--service") service = true;
			else if (arg == "--mouse" || arg == "--no-mouse") options.mouse = arg == "--mouse";
			else if (arg == "--compact") options.compact = true;
			else if (arg == "--privacy") options.privacy = true;
			else if (arg == "--ascii") options.ascii = true;
			else if (arg == "--no-preferences") options.noPreferences = true;
			else if (arg == "--keymap" || arg.starts_with ("--keymap="))
			{
				options.keymap = value ();
				if (!ui::ParseProfile (options.keymap)) return i2p::unexpected ("Choose default, vi or emacs");
			}
			else if (arg == "--theme" || arg.starts_with ("--theme="))
			{
				options.theme = value ();
				if (options.theme.empty () || !ui::ValidArgument (ui::Argument::OptionalTheme, options.theme))
					return i2p::unexpected ("Unknown theme. See --help for choices.");
			}
			else if (arg == "--lang" || arg.starts_with ("--lang="))
			{
				options.language = value ();
				if (options.language.empty ()) return i2p::unexpected ("--lang requires a language");
				options.explicitLanguage = true;
			}
			else if (arg == "--dashboard" || arg.starts_with ("--dashboard="))
			{
				if (!options.dashboard.Set (value ())) return i2p::unexpected ("Invalid dashboard order");
				options.explicitDashboard = true;
			}
			else if (arg == "--socket" || arg.starts_with ("--socket="))
			{
				options.socketPath = value ();
#ifdef _WIN32
				if (options.socketPath.empty ()) return i2p::unexpected ("--socket requires an endpoint");
#else
				if (options.socketPath.empty ()) return i2p::unexpected ("--socket requires a path");
#endif
			}
			else if (arg == "--datadir" || arg.starts_with ("--datadir="))
			{
				options.dataDir = value ();
				if (options.dataDir.empty ()) return i2p::unexpected ("--datadir requires a path");
				options.explicitDataDir = true;
			}
			else if (arg == "--conf" || arg == "--config" || arg.starts_with ("--conf=") || arg.starts_with ("--config="))
			{
				options.configPath = value ();
				if (options.configPath.empty ()) return i2p::unexpected ("--conf requires a path");
			}
			else
			{
				// Neither a positional argument nor the value of a mistyped
				// option belongs in terminal scrollback.
				auto key = arg.substr (0, arg.find_first_of ("= \t"));
				if (!key.starts_with ('-') || key.size () > 64
					|| key.find_first_not_of ("-abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
						!= key.npos)
					key = "?";
				return i2p::unexpected ("unknown option: " + std::string (key));
			}
		}
		if ((options.json && !options.operation)
			|| (options.operation && (options.showHelp || options.showVersion || options.watchProgress
				|| options.mouse || options.compact || options.privacy || options.ascii || !options.keymap.empty ()
				|| !options.theme.empty () || options.explicitDashboard)))
			return i2p::unexpected ("Choose one console operation");
		return options;
	}
}
#endif
