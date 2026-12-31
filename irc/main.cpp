/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional terminal client for I2P IRC networks.
 */

#include "Runtime.h"
#include "Otr.h"
#include "Theme.h"
#include "TerminalText.h"
#include "../applications/ConsoleRuntime.h"
#include "../applications/PrivateStorage.h"
#include "I18N.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>
#include <openssl/crypto.h>

namespace
{
using namespace openi2pd::irc;
using i2p::i18n::tr;
using Role = i2p::tui::ThemeRole;
namespace term = i2p::tui::terminal;
namespace text = term::text;
using namespace std::chrono_literals;

// A process signal or console control event can arrive on a helper thread.
static_assert (std::atomic<bool>::is_always_lock_free);
std::atomic<bool> interrupted { false };

void Diagnostic (std::string_view message)
{
	std::fprintf (stderr, "i2pd-irc: %s\n", text::DiagnosticLine (message).c_str ());
}

void Usage ()
{
	std::puts ("openi2pd IRC - optional terminal client for I2P IRC networks");
	std::puts ("i2pd-irc [--lang TAG] [--keymap default|vi|emacs] [--socket PATH | --trust-external-tunnel]\n"
		"          --network NAME DEST.i2p LOCAL_PORT I2P_PORT NICK\n"
		"          [--alt-nick NICK] [--join CHANNEL] [--connect] [--reconnect]\n"
		"          [--otr-profile DIRECTORY] [--network ...]\n"
		"i2pd-irc --network NAME DEST.i2p LOCAL_PORT I2P_PORT NICK --otr-profile DIRECTORY --create-identity NAME");
	std::puts (std::string (tr ("Use an I2P IRC client tunnel. Private messages require OTR by default.")).c_str ());
	std::puts (std::string (tr ("F1 for help. Use /connect to start and /quit to exit.")).c_str ());
}

std::string_view StateName (Phase state)
{
	switch (state)
	{
	case Phase::Offline: return tr ("Offline");
	case Phase::Connecting: return tr ("Connecting");
	case Phase::Registering: return tr ("Registering");
	case Phase::Online: return tr ("Online");
	case Phase::Waiting: return tr ("Waiting to reconnect");
	case Phase::Closing: return tr ("Closing");
	case Phase::Closed: return tr ("Closed");
	}
	return { };
}

std::string_view Protection (Security state)
{
	switch (state)
	{
	case Security::Unavailable: return tr ("OTR unavailable");
	case Security::Plain: return tr ("Unencrypted");
	case Security::Negotiating: return tr ("Negotiating OTR");
	case Security::Unverified: return tr ("Encrypted · unverified");
	case Security::Verified: return tr ("Encrypted · verified");
	case Security::Changed: return tr ("Identity changed");
	case Security::Finished: return tr ("OTR session ended");
	case Security::Failed: return tr ("OTR error");
	}
	return { };
}

std::string_view Policy (Privacy value)
{
	switch (value)
	{
	case Privacy::Block: return tr ("Private messages blocked");
	case Privacy::AllowPlain: return tr ("Plaintext allowed");
	case Privacy::Manual: return tr ("Manual OTR · plaintext allowed");
	case Privacy::Opportunistic: return tr ("Automatic OTR");
	case Privacy::RequireOtr: return tr ("OTR required");
	case Privacy::VerifiedOnly: return tr ("Verified OTR only");
	}
	return { };
}

std::string_view SmpName (SmpState value)
{
	switch (value)
	{
	case SmpState::Idle: return tr ("SMP not started");
	case SmpState::Requested: return tr ("SMP requested");
	case SmpState::InProgress: return tr ("SMP in progress");
	case SmpState::Failed: return tr ("SMP failed");
	case SmpState::Answered: return tr ("SMP answered · peer not verified");
	}
	return { };
}

std::string_view EventName (Kind value)
{
	switch (value)
	{
	case Kind::Message: return { };
	case Kind::Action: return "*";
	case Kind::Notice: return tr ("Notice");
	case Kind::Join: return tr ("Joined");
	case Kind::Part: return tr ("Left");
	case Kind::Quit: return tr ("Quit");
	case Kind::Nick: return tr ("Nickname changed");
	case Kind::Kick: return tr ("Removed");
	case Kind::Topic: return tr ("Topic");
	case Kind::Names: return tr ("Participants");
	case Kind::Mode: return tr ("Mode");
	case Kind::Reply: return tr ("Server reply");
	case Kind::Error: return tr ("Server error");
	case Kind::Status: return tr ("Status");
	case Kind::Otr: return "OTR";
	case Kind::Invite: return tr ("Invited");
	}
	return { };
}

int Cells (std::string_view value)
{
	int columns = 0;
	for (std::size_t offset = 0; offset < value.size ();)
	{
		const auto unit = text::DisplayUnit (value, offset);
		columns += unit.width;
		offset += unit.length;
	}
	return columns;
}

/// Right-align the product identity in a header row only when every
/// existing network, state and nickname column still fits.
std::string BrandHeader (int width, std::string_view content)
{
	std::string line (content);
	if (width < 1 || content.find ("openi2pd") != std::string_view::npos) return line;
	const int room = width - 1;
	constexpr std::string_view brand = "openi2pd IRC";
	constexpr std::string_view compact = "openi2pd";
	const int contentWidth = Cells (line);
	if (contentWidth + 2 + Cells (brand) <= room)
	{
		line.append (static_cast<std::size_t> (room - contentWidth - Cells (brand)), ' ');
		line.append (brand.data (), brand.size ());
	}
	else if (contentWidth + 2 + Cells (compact) <= room)
	{
		line.append (static_cast<std::size_t> (room - contentWidth - Cells (compact)), ' ');
		line.append (compact.data (), compact.size ());
	}
	return line;
}

/// Build wrapped lines borrowing the immutable event text for this frame.
/// Never concatenate the decrypted body into a persistent scrollback.
struct Row
{
	Role role = Role::Text;
	std::string label;
	std::string_view text;
};

void Wrap (std::vector<Row> & rows, int width, std::string label, std::string_view value, Role role)
{
	if (width < 2) return;
	while (Cells (label) > width - 2)
	{
		const auto size = text::FitLength (label, width);
		if (!size) return;
		rows.push_back ({ role, label.substr (0, size), { } });
		label.erase (0, size);
		if (label.empty () && value.empty ()) return;
	}
	do
	{
		const auto size = text::FitLength (value, width - Cells (label));
		if (!size && !value.empty ()) return;
		rows.push_back ({ role, std::move (label), value.substr (0, size) });
		value.remove_prefix (size);
		label = "  ";
	} while (!value.empty ());
}

enum class Page { Conversation, Help, Networks, Members, SecurityInfo };

/// A local overview can show unread senders but never private content
/// from another conversation. The account index also scopes read marks.
struct Visits
{
	std::uint64_t last = 0;
	std::map<std::string, std::uint64_t> seen;

	bool Unread (const View & view, std::string_view target) const
	{
		const auto key = Fold (target, view.selection.mapping);
		const auto mark = seen.find (key);
		for (const auto & event : std::views::reverse (*view.events))
		{
			if (mark != seen.end () && event.serial <= mark->second) break;
			if ((event.kind == Kind::Message || event.kind == Kind::Notice || event.kind == Kind::Action)
				&& Equal (event.target, target, view.selection.mapping)) return true;
		}
		return false;
	}

	void Seen (const View & view)
	{
		last = view.networks[view.selection.network].last;
		if (view.selection.target.empty ()) return;
		if (seen.size () >= Session::MaxEvents) seen.clear ();
		seen[Fold (view.selection.target, view.selection.mapping)] = last;
	}
};

class Console final
{
public:
	Console (const Preferences & prefs, Runtime & runtime) : m_Prefs (prefs), m_Runtime (runtime)
	{
		m_Theme.Init ();
		Reset ();
	}
	~Console () { ClearSearch (); }

	int Run ()
	{
		while (!interrupted)
		{
			if (m_Runtime.Failed ()) return EXIT_FAILURE;
			auto view = m_Runtime.Snapshot ();
			if (view != m_View) Update (std::move (view));
			if (m_Dirty) Draw ();
			const auto key = term::ReadKey (100);
			if (interrupted) break;
			if (m_Discard)
			{
				if (key == term::KEY_NONE) m_Discard = false;
				if (key == term::KEY_RESIZE) m_Dirty = true;
				continue;
			}
			if (key == term::KEY_NONE)
			{
				if (m_Editor.Pending () && Session::Clock::now () >= m_Expiry)
				{
					const auto result = m_Editor.ExpirePrefix ();
					if (m_SmpPrompt)
					{
						if (result == Editor::Result::Cancel) CancelSmpPrompt ();
						else m_Dirty = true;
					}
					else Edited (result);
				}
				continue;
			}
			if (key == term::KEY_RESIZE)
			{
				m_Review = Review::None;
				m_Dirty = true;
				continue;
			}
			if (key == term::KEY_CTRL_C && (m_Small || !m_View || (!m_SmpPrompt && m_Editor.Text ().empty ()
				&& !m_Editor.Rejected () && !m_Editor.Pending () && !Reviewing () && m_Page == Page::Conversation)))
				return EXIT_SUCCESS;
			if (!m_View || m_Small)
			{
				if (m_View) Reset ();
				continue;
			}
			if (term::IsMetaContinuation () && !m_Editor.Pending ()) continue;
			if (!Handle (key)) break;
		}
		return EXIT_SUCCESS;
	}

private:
	bool Reviewing () const { return m_Review != Review::None; }
	const Selection & Current () const { return m_View->selection; }
	const Account & Active () const { return m_Prefs.accounts[Current ().network]; }
	const Activity & Status () const { return m_View->networks.at (Current ().network); }

	void Reset ()
	{
		m_Editor.Reset (m_Prefs.profile, { }, true, MaxLine);
		m_Binding.reset ();
		m_Review = Review::None;
		m_SmpPrompt = false;
		m_Pasted = m_Stale = false;
		m_Dirty = true;
	}

	void CancelSmpPrompt ()
	{
		Reset ();
		m_Notice = { };
	}

	void StartSmpPrompt ()
	{
		const auto selection = Current ();
		if (!IsPrivatePeer (selection.target) || m_View->localFingerprint.empty ()
			|| selection.fingerprint.empty ()
			|| (selection.protection != Security::Unverified && selection.protection != Security::Verified))
		{
			Reset ();
			m_Notice = tr ("SMP requires an encrypted conversation.");
			return;
		}
		if (m_View->smp.state == SmpState::InProgress)
		{
			Reset ();
			m_Notice = tr ("SMP is already in progress.");
			return;
		}
		Reset ();
		m_Binding = selection;
		m_SmpPrompt = true;
		m_Editor.Reset (m_Prefs.profile, { }, true, Session::MaxSmpSecret);
		m_Page = Page::Conversation;
		m_Scroll = 0;
		m_Notice = { };
		m_Dirty = true;
	}

	void SubmitSmpPrompt ()
	{
		const auto secret = m_Editor.Text ();
		if (secret.empty ())
		{
			m_Notice = tr ("Shared secret cannot be empty.");
			m_Dirty = true;
			return;
		}
		if (!m_Binding || *m_Binding != Current ())
		{
			CancelSmpPrompt ();
			m_Notice = tr ("Conversation changed. Cancel and retype.");
			return;
		}
		constexpr std::string_view prefix = "/otr smp ";
		if (secret.size () > Session::MaxSmpSecret || prefix.size () + secret.size () > MaxLine)
		{
			CancelSmpPrompt ();
			m_Notice = tr ("Shared secret is too long.");
			return;
		}
		std::array<char, MaxLine> command { };
		std::ranges::copy (prefix, command.begin ());
		std::ranges::copy (secret, command.data () + prefix.size ());
		const auto size = prefix.size () + secret.size ();
		const bool accepted = m_Runtime.Submit (Current (), std::string_view (command.data (), size), Review::Smp);
		OPENSSL_cleanse (command.data (), command.size ());
		if (!accepted)
		{
			Reset ();
			m_Notice = tr ("Command refused. Check the target and privacy policy.");
			return;
		}
		m_Notice = { };
		Reset ();
		m_Busy = true;
		PageTo (Page::Conversation);
	}

	void ClearSearch ()
	{
		if (!m_Search.empty ()) OPENSSL_cleanse (m_Search.data (), m_Search.size ());
		m_Search.clear ();
	}

	void Update (std::shared_ptr<const View> view)
	{
		if (!view) return;
		if (m_View && m_View->selection != view->selection)
		{
			ClearSearch ();
			m_Scroll = 0;
			m_Review = Review::None;
			if (m_Binding && *m_Binding != view->selection)
			{
				// Wipe the draft. A later return to the same spelling
				// cannot revive an earlier line or its approval.
				Reset ();
				(void)m_Editor.Handle (term::KEY_PASTE_REJECTED);
				m_Stale = true;
				m_Notice = tr ("Conversation changed. Cancel and retype.");
			}
		}
		if (m_View && view->completed != m_View->completed)
		{
			m_Busy = false;
			switch (view->result)
			{
			case View::Result::Changed: m_Notice = tr ("Conversation changed. Nothing sent."); break;
			case View::Result::Refused: m_Notice = tr ("Command refused. Check the target and privacy policy."); break;
			case View::Result::Accepted: m_Notice = tr ("Accepted locally · delivery unconfirmed"); break;
			case View::Result::Idle: m_Notice = { }; break;
			}
		}
		m_View = std::move (view);
		m_Dirty = true;
	}

	void Put (int row, int column, int width, std::string_view label, Role role = Role::Text,
		std::string_view body = { })
	{
		const int limit = std::min (width, m_Width - column - 1);
		if (limit <= 0 || column < 0 || row < 0 || row >= m_Height) return;
		term::Move (row, column);
		m_Theme.Apply (role);
		term::Put (label, limit);
		const int remaining = limit - Cells (label);
		if (remaining > 0 && !body.empty ()) term::Put (body, remaining);
	}

	void ShowRows (const std::vector<Row> & rows, int left, int width, int height, bool tail)
	{
		const int last = std::max (0, static_cast<int> (rows.size ()) - height);
		m_Scroll = std::clamp (m_Scroll, 0, last);
		const int start = tail ? last - m_Scroll : m_Scroll;
		for (int i = 0; i < height && i + start < static_cast<int> (rows.size ()); ++i)
		{
			const auto & row = rows[static_cast<std::size_t> (i + start)];
			Put (i + 2, left, width, row.label, row.role, row.text);
		}
	}

	std::vector<std::string> Targets () const
	{
		auto targets = m_View->channels;
		for (const auto & peer : m_View->queries) targets.push_back (peer);
		const auto mapping = Current ().mapping;
		for (const auto & event : std::views::reverse (*m_View->events))
		{
			if (targets.size () == Session::MaxChannels + Session::MaxPeers) break;
			if (event.kind != Kind::Message && event.kind != Kind::Notice && event.kind != Kind::Action) continue;
			if (!IsPrivatePeer (event.target)) continue;
			if (std::ranges::none_of (targets, [&] (const auto & name) { return Equal (name, event.target, mapping); }))
				targets.push_back (event.target);
		}
		return targets;
	}

	std::vector<Row> Directory (int width) const
	{
		std::vector<Row> rows;
		for (std::size_t i = 0; i < m_Prefs.accounts.size (); ++i)
		{
			const auto & state = m_View->networks[i];
			const bool changed = state.last > m_Visits[i].last;
			Wrap (rows, width, std::string (changed ? "* " : "  ") + m_Prefs.accounts[i].name + " ",
				StateName (state.phase), i == Current ().network ? Role::SelectedRow : Role::Title);
		}
		for (const auto & name : Targets ())
		{
			const bool selected = Equal (name, Current ().target, Current ().mapping);
			const bool unread = m_Visits[Current ().network].Unread (*m_View, name);
			Wrap (rows, width, std::string (unread ? "* " : "  ") + name, { },
				selected ? Role::SelectedRow : Role::Text);
		}
		return rows;
	}

	std::vector<Row> Participants (int width) const
	{
		std::vector<Row> rows;
		Wrap (rows, width, std::string (tr ("Participants")) + " " + std::to_string (m_View->members.size ()),
			{ }, Role::Title);
		if (!m_View->complete)
			Wrap (rows, width, { }, tr ("Partial roster · use /names"), Role::Warning);
		for (const auto & member : m_View->members)
			Wrap (rows, width, member.prefixes + member.nick, { }, Role::Text);
		return rows;
	}

	std::vector<Row> Content (int width) const
	{
		std::vector<Row> rows;
		const auto & selected = Current ();
		auto info = [&] (std::string_view value, Role role = Role::Text)
		{ Wrap (rows, width, { }, value, role); };
		if (m_Page == Page::Networks) return Directory (width);
		if (m_Page == Page::Members) return Participants (width);
		if (m_Page == Page::SecurityInfo)
		{
			info (Active ().name, Role::Title);
			Wrap (rows, width, Active ().config.destination + " · " + std::to_string (Active ().service),
				{ }, Role::Text);
			info (m_Prefs.external ? tr ("External tunnel · verify the listener yourself")
				: tr ("Native tunnel · listener generation checked on connect"), Role::Warning);
			info (Policy (selected.policy));
			info (tr ("OTR protects private messages only. The server sees metadata."), Role::Warning);
			if (!m_View->localFingerprint.empty ())
			{
				info (tr ("Your public fingerprint"), Role::Title);
				info (m_View->localFingerprint);
			}
			else info (tr ("OTR unavailable"), Role::Warning);
			if (IsPrivatePeer (selected.target))
			{
				info (selected.target, Role::Title);
				info (Protection (selected.protection));
				if (!selected.fingerprint.empty ())
				{
					info (tr ("Peer fingerprint · compare independently"), Role::Title);
					info (selected.fingerprint);
				}
				if (!m_View->localFingerprint.empty ())
				{
					info (tr ("SMP authentication"), Role::Title);
					info (SmpName (m_View->smp.state));
					if (m_View->smp.state == SmpState::InProgress)
						info (std::to_string (m_View->smp.progress) + "%");
					if (m_View->smp.state == SmpState::Requested)
						info (m_View->smp.question ? tr ("Peer requested an SMP answer.")
							: tr ("Peer requested an SMP secret."));
				}
			}
			info (tr ("Negotiated capabilities"), Role::Title);
			for (const auto & capability : m_View->capabilities) info (capability);
			return rows;
		}
		if (m_Page == Page::Help)
		{
			info ("openi2pd IRC", Role::Title);
			info (tr ("F1 help · F2 next network · F3 next conversation"), Role::Title);
			info (tr ("F4 participants · F5 security · F6 directory · F7 unread"));
			info (tr ("F9 side panels · Tab complete · PgUp/PgDn scroll"));
			info (tr ("Esc closes a panel. Ctrl+C cancels input or exits."));
			info (tr ("Type a message in the active conversation or use a command."));
			info ("/network NAME  /server NAME  /connect  /reconnect  /disconnect  /quit");
			info ("/join #channel  /switch #channel  /part  /close  /list  /topic  /names");
			info ("/nick NICK  /query NICK  /msg NICK TEXT  /notice NICK TEXT  /me TEXT");
			info ("/who  /whois  /whowas  /away  /back  /ignore  /unignore  /invite");
			info ("/kick  /mode  /op  /deop  /voice  /devoice  /ban  /unban");
			info ("/search TEXT  /search  /clear  /help");
			info (tr ("Private messages require OTR by default. Channels are unencrypted."), Role::Warning);
			info ("/otr start  /otr stop  /otr cancel  /otr refresh  /otr status");
			info ("/otr fingerprint  /otr verify FINGERPRINT  /otr untrust");
			info ("/otr smp  /otr smp-abort  /otr help");
			info ("/otr policy block|manual|opportunistic|required|verified|plain");
			info (tr ("Compare fingerprints through a separate trusted channel before verification."));
			info (tr ("Never type a password or authentication command here."), Role::Warning);
			return rows;
		}
		if (selected.phase == Phase::Offline) info (tr ("Use /connect to start."), Role::Title);
		if (selected.phase == Phase::Online && selected.target.empty ())
			info (tr ("Use /join #channel or /query NICK."), Role::Title);
		for (const auto & event : *m_View->events)
		{
			const bool here = !event.target.empty () && Equal (event.target, selected.target, selected.mapping);
			const bool response = event.kind == Kind::Error || event.kind == Kind::Reply;
			if (!here && !event.target.empty () && !response) continue;
			if (!m_Search.empty () && event.text.find (m_Search) == event.text.npos
				&& event.sender.find (m_Search) == event.sender.npos) continue;
			Role role = event.kind == Kind::Error ? Role::Error : Role::Text;
			std::string prefix;
			if (!event.time.empty ()) prefix.append (event.time, 11, 8).append (" ");
			if (response && !here && !event.target.empty ()) prefix.append (event.target).append (" ");
			if (const auto name = EventName (event.kind); !name.empty ()) prefix.append (name).append (" ");
			if (event.kind == Kind::Otr || event.secure
				|| (here && IsPrivatePeer (selected.target) && !response))
			{
				prefix.append ("[").append (Protection (event.security)).append ("] ");
				role = event.security == Security::Verified ? Role::Success : Role::Warning;
			}
			else if (event.kind == Kind::Message && !selected.nick.empty ()
				&& event.text.find (selected.nick) != event.text.npos)
			{
				prefix.append ("@ ");
				role = Role::Accent;
			}
			if (!event.sender.empty ()) prefix.append ("<").append (event.sender).append ("> ");
			Wrap (rows, width, std::move (prefix), event.text, role);
		}
		if (rows.empty ()) info (m_Search.empty () ? tr ("No messages yet") : tr ("No matches"));
		return rows;
	}

	bool DrawReview ()
	{
		std::vector<Row> rows;
		const auto width = m_Width - 2;
		Wrap (rows, width, Active ().name + " · " + Active ().config.destination + " · "
			+ std::to_string (Active ().service), { }, Role::Title);
		Wrap (rows, width, Current ().nick + " → " + Current ().target, { }, Role::Title);
		if (m_Review == Review::Smp)
		{
			Wrap (rows, width, { }, tr ("Start SMP authentication with the shared secret."), Role::Warning);
			Wrap (rows, width, { }, "****", Role::Title);
		}
		else if (m_Review == Review::Policy)
		{
			Wrap (rows, width, { }, tr ("Change private messaging policy for the whole network?"), Role::Warning);
			Wrap (rows, width, { }, tr ("Manual and plain policies can send unencrypted private messages."), Role::Warning);
			Wrap (rows, width, { }, m_Editor.Text (), Role::Text);
		}
		else
		{
			Wrap (rows, width, { }, m_Review == Review::Verify
				? tr ("Confirm only after independently comparing the peer fingerprint.")
				: tr ("Remove trust for this identity?"), Role::Warning);
			Wrap (rows, width, { }, Current ().fingerprint, Role::Title);
			Wrap (rows, width, { }, m_Editor.Text (), Role::Text);
		}
		Wrap (rows, width, { }, tr ("F8 confirm · Esc cancel"), Role::SelectedRow);
		if (rows.size () > static_cast<std::size_t> (m_Height)) return false;
		int rowIndex = 0;
		for (const auto & row : rows) Put (rowIndex++, 0, width, row.label, row.role, row.text);
		return true;
	}

	bool DrawSmpPrompt ()
	{
		std::vector<Row> rows;
		const auto width = m_Width - 2;
		Wrap (rows, width, Active ().name + " · " + Active ().config.destination + " · "
			+ std::to_string (Active ().service), { }, Role::Title);
		Wrap (rows, width, Current ().nick + " → " + Current ().target, { }, Role::Title);
		if (m_View->smp.state == SmpState::Requested)
			Wrap (rows, width, { }, m_View->smp.question ? tr ("Peer requested an SMP answer.")
				: tr ("Peer requested an SMP secret."), Role::Warning);
		else
			Wrap (rows, width, { }, tr ("Start SMP authentication with the shared secret."), Role::Warning);
		Wrap (rows, width, { }, tr ("The secret is hidden and is not saved."), Role::Text);
		std::string field (tr ("Secret > "));
		if (!m_Editor.Text ().empty ()) field += "****";
		Wrap (rows, width, { }, field, Role::SelectedRow);
		if (!m_Notice.empty ()) Wrap (rows, width, { }, m_Notice, Role::Warning);
		if (m_Editor.Rejected ())
			Wrap (rows, width, { }, tr ("Input rejected · Ctrl+C cancels"), Role::Error);
		Wrap (rows, width, { }, tr ("Enter to continue · Esc cancel"), Role::SelectedRow);
		if (rows.size () > static_cast<std::size_t> (m_Height)) return false;
		int rowIndex = 0;
		for (const auto & row : rows) Put (rowIndex++, 0, width, row.label, row.role, row.text);
		return true;
	}

	void Draw ()
	{
		m_Dirty = false;
		term::Dimensions (m_Height, m_Width);
		term::ShowCursor (false);
		term::Clear ();
		m_Small = m_Height < 7 || m_Width < 40;
		if (m_Small || !m_View)
		{
			Put (0, 0, m_Width, m_Small ? tr ("Enlarge the terminal") : tr ("Opening accounts"), Role::Warning);
			term::Refresh ();
			return;
		}
		if (m_SmpPrompt)
		{
			if (!DrawSmpPrompt ())
			{
				CancelSmpPrompt ();
				m_Notice = tr ("Review did not fit. Enlarge the terminal.");
				m_Dirty = true;
			}
			term::Refresh ();
			return;
		}
		if (Reviewing ())
		{
			if (!DrawReview ())
			{
				m_Review = Review::None;
				Reset ();
				m_Notice = tr ("Review did not fit. Enlarge the terminal.");
				m_Dirty = true;
			}
			term::Refresh ();
			return;
		}
		const auto & selection = Current ();
		const auto & target = selection.target;
		const auto network = selection.network;
		if (m_Page == Page::Conversation && !m_Scroll && m_Search.empty ()) m_Visits[network].Seen (*m_View);
		const auto state = StateName (selection.phase);
		Put (0, 0, m_Width,
			BrandHeader (m_Width,
				Active ().name + " · " + std::string (state) + " · " + selection.nick),
			Role::HeaderBar);
		std::string title = target;
		if (m_Page == Page::Conversation)
		{
			if (IsPrivatePeer (target))
				title.append (" · ").append (Protection (selection.protection)).append (" · ").append (Policy (selection.policy));
			else if (!target.empty ())
				title.append (" · ").append (tr ("Unencrypted channel")).append (" · ").append (m_View->topic);
			else title = Active ().config.destination;
		}
		else if (m_Page == Page::Members) title = std::string (tr ("Participants")) + " · " + target;
		else if (m_Page == Page::Help) title = tr ("Help");
		else if (m_Page == Page::Networks) title = tr ("Networks and conversations");
		else title = tr ("Security");
		Put (1, 0, m_Width, title, Role::Title);
		const int height = m_Height - 5;
		const bool panels = m_Panels && m_Page == Page::Conversation;
		const int left = panels && m_Width >= 86 ? 24 : 0;
		const int right = panels && m_Width >= 122 && IsChannel (target) ? 24 : 0;
		auto side = [&] (const auto & rows, int pos)
		{
			for (int i = 0; i < height && i < static_cast<int> (rows.size ()); ++i)
			{
				const auto & row = rows[static_cast<std::size_t> (i)];
				Put (i + 2, pos, 22, row.label, row.role, row.text);
			}
		};
		if (left) side (Directory (22), 0);
		if (right) side (Participants (22), m_Width - right);
		const int width = m_Width - left - right - 2;
		ShowRows (Content (width), left, width, height, m_Page == Page::Conversation);

		auto status = m_Notice;
		if (Status ().routeRefused) status = tr ("I2P tunnel check failed. Verify the listener.");
		if (m_Busy) status = tr ("Working");
		if (m_Stale) status = tr ("Conversation changed. Cancel and retype.");
		else if (m_Editor.Rejected ()) status = tr ("Input rejected · Ctrl+C cancels");
		if (status.empty ())
			status = !m_Search.empty () ? tr ("Local search · /search resets") :
				m_Prefs.external ? tr ("External tunnel · verify the listener yourself") : Policy (selection.policy);
		Put (m_Height - 3, 0, m_Width, status, Role::StatusBar);
		Put (m_Height - 1, 0, m_Width, m_Page == Page::Conversation
			? tr ("F1 help · F2 network · F3 chat · F5 OTR · /quit")
			: tr ("Esc return · PgUp/PgDn or profile keys scroll"), Role::SecondaryText);
		if (m_Page == Page::Conversation)
		{
			const auto prompt = std::string (m_Editor.Mode ()).append (" > ");
			const int budget = m_Width - Cells (prompt) - 2;
			const auto cursor = m_Editor.Cursor ();
			const auto input = m_Editor.Text ();
			if (ReservedInput (input))
			{
				Put (m_Height - 2, 0, m_Width, tr ("Never type a password or authentication command here."), Role::Warning);
				term::Refresh ();
				return;
			}
			std::size_t start = 0;
			while (start < cursor && Cells (input.substr (start, cursor - start)) >= budget)
				start = m_Editor.Next (start);
			const auto visible = start + text::FitLength (input.substr (start), std::max (1, budget));
			const auto [first, last] = m_Editor.Selection ();
			const auto a = std::clamp (first, start, visible), b = std::clamp (last, start, visible);
			const int column = Cells (prompt);
			term::Move (m_Height - 2, 0);
			Put (m_Height - 2, 0, m_Width, prompt, Role::Text);
			const int limit = std::max (1, m_Width - column - 1);
			term::Move (m_Height - 2, column);
			m_Theme.Apply (Role::Text);
			term::Put (input.substr (start, a - start), limit);
			term::SetAttribute (term::ATTR_REVERSE);
			term::Put (input.substr (a, b - a), limit);
			term::SetAttribute (term::ATTR_NORMAL);
			m_Theme.Apply (Role::Text);
			term::Put (input.substr (b, visible - b), limit);
			term::Move (m_Height - 2, column + Cells (input.substr (start, cursor - start)));
			term::ShowCursor (true);
		}
		term::Refresh ();
	}

	void Edited (Editor::Result result)
	{
		if (result == Editor::Result::Cancel) return Reset ();
		if (result == Editor::Result::Unchanged) return;
		if (!m_Editor.Rejected ()) m_Stale = false;
		m_Dirty = true;
		m_Notice = { };
		if (!m_Binding && (!m_Editor.Text ().empty () || m_Editor.Pending ())) m_Binding = Current ();
		if (m_Editor.Pending ()) m_Expiry = Session::Clock::now () + 1500ms;
	}

	void PageTo (Page page)
	{
		m_Page = page;
		m_Scroll = 0;
		m_Dirty = true;
	}

	void SelectNetwork (std::size_t next)
	{
		if (!m_Runtime.Switch (next)) return;
		m_Busy = true;
		PageTo (Page::Conversation);
		Reset ();
	}

	void Dispatch (std::string_view input, Review approved)
	{
		if (!m_Runtime.Submit (Current (), input, approved))
			m_Notice = tr ("Command refused. Check the target and privacy policy.");
		else m_Busy = true;
		Reset ();
		PageTo (Page::Conversation);
	}

	void Cycle (bool unread)
	{
		const auto targets = Targets ();
		if (targets.empty ()) return;
		const auto & selected = Current ();
		const auto find = std::ranges::find_if (targets,
			[&] (const auto & target) { return Equal (target, selected.target, selected.mapping); });
		const std::size_t current = find == targets.end () ? targets.size () - 1
			: static_cast<std::size_t> (find - targets.begin ());
		for (std::size_t i = 1; i <= targets.size (); ++i)
		{
			const auto & target = targets[(current + i) % targets.size ()];
			if (unread && !m_Visits[selected.network].Unread (*m_View, target)) continue;
			if (IsChannel (target)) Dispatch ("/switch " + target, Review::None);
			else if (IsPrivatePeer (target)) Dispatch ("/query " + target, Review::None);
			return;
		}
	}

	bool Submit ()
	{
		const auto line = m_Editor.Text ();
		if (line.empty ()) return true;
		if (ReservedInput (line))
		{
			Reset ();
			m_Notice = tr ("Command refused. Check the target and privacy policy.");
			return true;
		}
		if (!m_Binding || *m_Binding != Current ())
		{
			m_Notice = tr ("Conversation changed. Cancel and retype.");
			return true;
		}
		if (m_Pasted && line.starts_with ('/'))
		{
			m_Notice = tr ("Pasted input cannot run a command.");
			Reset ();
			return true;
		}
		std::string_view args;
		std::string verb;
		if (line.starts_with ('/'))
		{
			args = line.substr (1);
			verb = Fold (TakeWord (args));
		}
		if (verb == "quit" && args.empty ()) return false;
		if (verb == "network" || verb == "server")
		{
			if (args.empty ())
			{
				Reset ();
				PageTo (Page::Networks);
				return true;
			}
			for (std::size_t i = 0; i < m_Prefs.accounts.size (); ++i)
				if (Equal (m_Prefs.accounts[i].name, args, CaseMap::Ascii))
				{
					SelectNetwork (i);
					return true;
				}
			Reset ();
			m_Notice = tr ("Unknown network");
			return true;
		}
		if (verb == "search")
		{
			ClearSearch ();
			m_Search.assign (args);
			m_Scroll = 0;
			Reset ();
			return true;
		}
		if (verb == "otr")
		{
			auto rest = args;
			const auto sub = Fold (TakeWord (rest));
			if (sub == "smp")
			{
				if (!rest.empty ())
				{
					Reset ();
					m_Notice = tr ("Use /otr smp and enter the secret at the prompt.");
				}
				else StartSmpPrompt ();
				return true;
			}
		}
		if ((verb == "help" && args.empty ()) || (verb == "otr" && args == "help"))
		{
			Reset ();
			PageTo (Page::Help);
			return true;
		}
		if (verb == "otr" && (args == "status" || args == "accounts" || args == "identities"
			|| args == "fingerprints" || args == "fingerprint" || args == "policy"))
		{
			Reset ();
			PageTo (args == "accounts" ? Page::Networks : Page::SecurityInfo);
			return true;
		}
		if (verb == "clear") ClearSearch ();
		m_Review = RequiredReview (Current (), line);
		if (m_Review == Review::Invalid)
		{
			m_Notice = tr ("Check the active peer, fingerprint and policy.");
			Reset ();
		}
		else if (!Reviewing ()) Dispatch (line, Review::None);
		m_Dirty = true;
		return true;
	}

	bool Handle (int key)
	{
		m_Dirty = true;
		if (m_SmpPrompt)
		{
			if (key == 27 || key == term::KEY_CTRL_C)
			{
				CancelSmpPrompt ();
				return true;
			}
			if (key == term::KEY_RESIZE) return true;
			if (key >= term::KEY_F1 && key <= term::KEY_F12) return true;
			if (term::IsMetaContinuation () && !m_Editor.Pending ()) return true;
			if (key == term::KEY_PASTE)
			{
				const auto result = m_Editor.Paste (term::TakePaste ());
				if (result == Editor::Result::Rejected)
					m_Notice = tr ("Input rejected · Ctrl+C cancels");
				else if (result == Editor::Result::Changed) m_Notice = { };
				return true;
			}
			const auto result = m_Editor.Handle (key);
			if (result == Editor::Result::Cancel) CancelSmpPrompt ();
			else if (result == Editor::Result::Submit) SubmitSmpPrompt ();
			else if (result == Editor::Result::Rejected)
				m_Notice = tr ("Input rejected · Ctrl+C cancels");
			else
			{
				if (result == Editor::Result::Changed) m_Notice = { };
				if (m_Editor.Pending ()) m_Expiry = Session::Clock::now () + 1500ms;
			}
			return true;
		}
		if (Reviewing ())
		{
			if (key == term::KEY_F8 && m_Binding && *m_Binding == Current ())
				Dispatch (m_Editor.Text (), m_Review);
			else Reset ();
			return true;
		}
		if (key == term::KEY_PPAGE || key == term::KEY_NPAGE)
		{
			const bool up = key == term::KEY_PPAGE;
			const bool more = m_Page == Page::Conversation ? up : !up;
			const int step = std::max (1, m_Height - 6);
			m_Scroll = more ? term::AdvanceScroll (m_Scroll, step) : std::max (0, m_Scroll - step);
			m_Dirty = true;
			return true;
		}
		if (key == term::KEY_F1 || key == term::KEY_F4 || key == term::KEY_F5 || key == term::KEY_F6)
		{
			const auto page = key == term::KEY_F1 ? Page::Help : key == term::KEY_F4 ? Page::Members
				: key == term::KEY_F5 ? Page::SecurityInfo : Page::Networks;
			PageTo (m_Page == page ? Page::Conversation : page);
			return true;
		}
		if (key == term::KEY_F9)
		{
			m_Panels = !m_Panels;
			m_Dirty = true;
			return true;
		}
		if (m_Busy)
		{
			// A pending target or policy switch cannot inherit a line
			// that the user started typing on the previous screen.
			if (key != term::KEY_CTRL_C) Edited (m_Editor.Handle (term::KEY_PASTE_REJECTED));
			else Reset ();
			return true;
		}
		if (key == term::KEY_F2 || key == term::KEY_F3 || key == term::KEY_F7)
		{
			if (!m_Editor.Text ().empty () || m_Editor.Pending () || m_Editor.Rejected ())
				m_Notice = tr ("Cancel input before switching conversations.");
			else if (key == term::KEY_F2) SelectNetwork ((Current ().network + 1) % m_Prefs.accounts.size ());
			else Cycle (key == term::KEY_F7);
			return true;
		}
		if (m_Page != Page::Conversation)
		{
			if (key == 27 || key == term::KEY_CTRL_C || key == 'q')
			{
				PageTo (Page::Conversation);
				return true;
			}
			const bool vi = m_Prefs.profile == Editor::Profile::Vi;
			const bool emacs = m_Prefs.profile == Editor::Profile::Emacs;
			const bool up = key == term::KEY_UP || (vi && key == 'k') || (emacs && key == 16);
			const bool down = key == term::KEY_DOWN || (vi && key == 'j') || (emacs && key == 14);
			const bool home = key == term::KEY_HOME || (vi && key == 'g') || (emacs && key == 1);
			const bool end = key == term::KEY_END || (vi && key == 'G') || (emacs && key == 5);
			if (up || down || home || end)
			{
				if (home) m_Scroll = 0;
				else if (end) m_Scroll = 1 << 20;
				else if (up) m_Scroll = std::max (0, m_Scroll - 1);
				else m_Scroll = term::AdvanceScroll (m_Scroll, 1);
				m_Dirty = true;
			}
			return true;
		}
		if (key == '\t' && !m_Editor.Pending () && !m_Editor.Rejected ()
			&& m_Editor.Cursor () == m_Editor.Text ().size ())
		{
			auto suggestion = Completion (m_Editor.Text (), Current ().mapping, m_View->members, m_View->channels);
			if (suggestion)
			{
				m_Editor.SetText (*suggestion);
				OPENSSL_cleanse (suggestion->data (), suggestion->size ());
			}
			return true;
		}
		if (key == term::KEY_PASTE)
		{
			m_Pasted = true;
			Edited (m_Editor.Paste (term::TakePaste ()));
			return true;
		}
		const auto result = m_Editor.Handle (key);
		if (result == Editor::Result::Submit)
		{
			// Also reject a burst of already-buffered input on a terminal
			// that sends a multiline paste as normal keys.
			if (term::ReadKey (0) != term::KEY_NONE)
			{
				Edited (m_Editor.Handle (term::KEY_PASTE_REJECTED));
				m_Discard = true;
				m_Dirty = true;
				return true;
			}
			return Submit ();
		}
		Edited (result);
		return true;
	}

	const Preferences & m_Prefs;
	Runtime & m_Runtime;
	i2p::tui::Theme m_Theme;
	std::shared_ptr<const View> m_View;
	std::array<Visits, Preferences::MaxNetworks> m_Visits;
	Page m_Page = Page::Conversation;
	Editor m_Editor;
	std::optional<Selection> m_Binding;
	bool m_Stale = false;
	Review m_Review = Review::None;
	Session::Time m_Expiry { };
	std::string_view m_Notice;
	std::string m_Search;
	int m_Height = 0, m_Width = 0, m_Scroll = 0;
	bool m_Dirty = true, m_Small = false, m_Busy = false, m_Pasted = false, m_Panels = true, m_Discard = false;
	bool m_SmpPrompt = false;
};

struct Terminal
{
	~Terminal () { term::Shutdown (); }
};

#ifdef I2PD_HAVE_OTR
int CreateIdentity (const Account & account)
{
	// Key generation is a separate, offline action. Require the complete
	// destination, account, profile path and retention warning to be visible.
	const auto & config = account.config;
	const auto instruction = tr ("F8 creates a new OTR identity. Any other key cancels.");
	const auto warning = tr ("The private key is stored unencrypted in this private directory.");
	const std::string details = account.name + " · " + config.nick + " · " + config.destination + " · "
		+ std::to_string (account.service);
	const auto show = [] (std::initializer_list<std::string_view> lines)
	{
		int height, width;
		term::Dimensions (height, width);
		if (height < 1 || width < 40) return term::KEY_NONE;
		std::vector<Row> rows;
		for (const auto line : lines) Wrap (rows, width - 1, { }, line, Role::Text);
		if (rows.size () > static_cast<std::size_t> (height)) return term::KEY_NONE;
		term::Clear ();
		int index = 0;
		for (const auto & row : rows)
		{
			term::Move (index++, 0);
			term::Put (row.label);
			term::Put (row.text);
		}
		term::Refresh ();
		while (!interrupted)
		{
			const auto key = term::ReadKey (100);
			if (key != term::KEY_NONE) return key;
		}
		return term::KEY_NONE;
	};
	if (show ({ details, account.identity, warning, instruction }) != term::KEY_F8 || interrupted)
		return EXIT_FAILURE;
	auto provider = OpenOtr (config, account.service, i2p::app::Utf8FilesystemPath (account.identity),
		OtrIdentity::CreateConfirmed);
	if (!provider) return EXIT_FAILURE;
	const auto fingerprint = provider->LocalFingerprint ();
	(void)show ({ tr ("Your public fingerprint"), fingerprint });
	return EXIT_SUCCESS;
}
#endif

int Run (const Preferences & prefs)
{
	Terminal terminal;
	if (!term::Init ()) return EXIT_FAILURE;
	term::ShowCursor (false);
#ifdef I2PD_HAVE_OTR
	if (!prefs.create.empty ()) return CreateIdentity (prefs.accounts.front ());
#endif
	const auto endpoint = i2p::app::ResolveEndpoint (prefs.socket, prefs.external);
	if (!endpoint) return EXIT_FAILURE;
	Runtime runtime (prefs, *endpoint);
	Console console (prefs, runtime);
	return console.Run ();
}
}

int main (int argc, char ** argv)
{
	try
	{
		i2p::i18n::SetLanguage ({ });
		const auto arguments = i2p::app::CommandLineArguments (argc, argv);
		if (arguments.empty ()) return EXIT_FAILURE;
		if (arguments.size () == 2 && (arguments[1] == "--help" || arguments[1] == "-h"))
		{
			Usage ();
			return EXIT_SUCCESS;
		}
		if (arguments.size () < 2 || arguments.size () > 384) return EXIT_FAILURE;
		std::vector<std::string_view> args;
		for (std::size_t i = 1; i < arguments.size (); ++i) args.emplace_back (arguments[i]);
		const auto prefs = Preferences::Parse (args);
		if (!prefs)
		{
			Usage ();
			return EXIT_FAILURE;
		}
		i2p::i18n::SetLanguage (prefs->language);
#ifndef I2PD_HAVE_OTR
		if (std::ranges::any_of (prefs->accounts, [] (const Account & account) { return !account.identity.empty (); }))
		{
			Diagnostic (tr ("OTR unavailable"));
			return EXIT_FAILURE;
		}
#endif
		i2p::app::ConsoleProcess process;
		if (!process.Prepare (&interrupted) || !process.SetUtf8Locale ()) return EXIT_FAILURE;
		const int status = Run (*prefs);
		if (status != EXIT_SUCCESS) Diagnostic (tr ("Unable to open the IRC account or its protected profile."));
		return status;
	}
	catch (...)
	{
		Diagnostic (tr ("Console interrupted"));
		return EXIT_FAILURE;
	}
}
