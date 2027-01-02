/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: single-owner system libotr adapter for private IRC.
 */

#include "Otr.h"
#include "../applications/PrivateStorage.h"
#include "../libi2pd/Modern.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <openssl/crypto.h>
#include <gcrypt.h>
extern "C"
{
#include <libotr/proto.h>
#include <libotr/message.h>
#include <libotr/privkey.h>
#include <libotr/sm.h>
}

namespace openi2pd::irc
{
// Deterministic SMP timeout seam for tests/test-irc-otr.cpp. Production
// leaves the offset at zero and keeps the provider single-owner.
void SetOtrTestClockOffset (std::chrono::seconds offset) noexcept;

namespace
{
using namespace std::chrono_literals;
using i2p::modern::ScopeExit;
using User = std::unique_ptr<std::remove_pointer_t<OtrlUserState>, decltype (&otrl_userstate_free)>;
using Prints = std::map<std::string, std::string, std::less<>>;
using Frames = std::vector<std::string>;

std::chrono::seconds TestClockOffset { };

Session::Time Now ()
{
	return Session::Clock::now () + TestClockOffset;
}

constexpr char Protocol[] = "openi2pd-irc";
constexpr char Query[] = "?OTRv3?";
constexpr char KeyFile[] = "identity.key", TrustFile[] = "verified";
constexpr std::size_t MaxFile = 16 * 1024;
constexpr auto SmpTimeout = 120s;
// libotr 4.1.1 reserves 36 envelope bytes and the terminating NUL.
// Leave space for the server-added nick, host and IRCv3 tags.
constexpr std::size_t Outgoing = 256, MaxParts = 64, Envelope = 37, Payload = Outgoing - Envelope;
static_assert (Outgoing > Envelope && Outgoing <= MaxFrame && MaxParts <= Session::MaxQueued);
static_assert (OTRL_VERSION_MAJOR == 4 && (OTRL_VERSION_MINOR > 1
	|| (OTRL_VERSION_MINOR == 1 && OTRL_VERSION_SUB >= 1)));

// libotr owns the process-wide libgcrypt allocation hooks. Refuse an
// incompatible process instead of changing its provider policy. The
// OTRL_INIT macro exits on error and cannot report unavailability.
bool Initialize ()
{
	if (!gcry_check_version (GCRYPT_VERSION) || gcry_fips_mode_active ()
		|| gcry_control (GCRYCTL_INITIALIZATION_FINISHED_P)
		|| otrl_init (OTRL_VERSION_MAJOR, OTRL_VERSION_MINOR, OTRL_VERSION_SUB)
		|| gcry_control (GCRYCTL_INITIALIZATION_FINISHED, 0))
		return false;

	// otrl_init checks major and minor, but skips the patch release.
	std::string_view version = otrl_version ();
	std::array<unsigned, 3> parts { };
	for (std::size_t i = 0; i < parts.size (); ++i)
	{
		const auto end = version.data () + version.size ();
		const auto parsed = std::from_chars (version.data (), end, parts[i]);
		if (parsed.ec != std::errc { }) return false;
		if (i + 1 == parts.size ()) return parsed.ptr == end && parts >= std::array { 4u, 1u, 1u };
		if (parsed.ptr == end || *parsed.ptr != '.') return false;
		version.remove_prefix (static_cast<std::size_t> (parsed.ptr - version.data ()) + 1);
	}
	return false;
}

// Hold the directory and its exclusive lock for the provider lifetime.
// Neither the IRC server nor its peers supply any filesystem names.
class Profile final
{
public:
	Profile () = default;
	Profile (const Profile &) = delete;
	Profile & operator= (const Profile &) = delete;

	bool Open (const std::filesystem::path & directory, bool create)
	{
		try
		{
			const auto bytes = directory.u8string ();
			const std::string utf8 (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
			bool created = false;
			if (m_Directory.Open (utf8, create, { }, &created) != i2p::app::StorageStatus::Ok) return false;
			// CreateConfirmed requires a fresh directory; never adopt an
			// existing directory or partial profile state.
			if (create && !created) return false;
			return m_Directory.LockExclusive () == i2p::app::StorageStatus::Ok;
		}
		catch (...)
		{
			return false;
		}
	}

	bool ReadBytes (const char * name, std::string & data) const
	{
		return m_Directory.Read (name, MaxFile, data) == i2p::app::StorageStatus::Ok;
	}

	bool OpenStream (const char * name, std::FILE *& stream) const
	{
		return m_Directory.OpenReadStream (name, MaxFile, stream) == i2p::app::StorageStatus::Ok;
	}

	bool PublishBytes (const char * name, bool replace, std::string_view data) const
	{
		return !data.empty ()
			&& m_Directory.Publish (name, ".pending", replace, data) == i2p::app::StorageStatus::Ok;
	}

	template <typename Writer>
	bool PublishStream (const char * name, bool replace, Writer write) const
	{
		return m_Directory.PublishStream (name, ".pending", replace,
				   [&] (std::FILE * stream) { return write (stream); })
			== i2p::app::StorageStatus::Ok;
	}

private:
	i2p::app::PrivateDirectory m_Directory;
};

struct FileCloser
{
	void operator() (std::FILE * file) const noexcept
	{
		if (file) std::fclose (file);
	}
};

bool Generate (OtrlUserState user, const char * account, std::FILE * file)
{
	// The 4.1.1 convenience wrapper ignores the calculation error.
	// Check every stage. Finish consumes the handle even on error.
	void * pending = nullptr;
	if (otrl_privkey_generate_start (user, account, Protocol, &pending) || !pending) return false;
	if (otrl_privkey_generate_calculate (pending))
	{
		otrl_privkey_generate_cancelled (user, pending);
		return false;
	}
	return !otrl_privkey_generate_finish_FILEp (user, pending, file);
}

bool ValidPrint (std::string_view print)
{
	if (print.size () != OTRL_PRIVKEY_FPRINT_HUMAN_LEN - 1) return false;
	constexpr std::string_view digits = "0123456789ABCDEF";
	for (std::size_t i = 0; i < print.size (); ++i)
		if (i % 9 == 8 ? print[i] != ' ' : digits.find (print[i]) == digits.npos) return false;
	return true;
}

std::string ActivePrint (const ConnContext * context)
{
	if (!context || context->msgstate != OTRL_MSGSTATE_ENCRYPTED || context->protocol_version != 3
		|| !context->active_fingerprint || !context->active_fingerprint->fingerprint)
		return { };
	char print[OTRL_PRIVKEY_FPRINT_HUMAN_LEN] { };
	otrl_privkey_hash_to_human (print, context->active_fingerprint->fingerprint);
	return print;
}

struct Header
{
	unsigned from = 0, to = 0;
	OtrlMessageType type = OTRL_MSGTYPE_UNKNOWN;

	bool Read (const char * wire)
	{
		if (!wire) return false;
		constexpr std::size_t limit = MaxFrame * MaxParts;
		std::string_view body (wire, ::strnlen (wire, limit + 1));
		if (body.size () > limit || body.size () < 22 || !body.starts_with ("?OTR:") || !body.ends_with ('.'))
			return false;
		body.remove_prefix (5);
		body.remove_suffix (1);
		if (body.size () % 4) return false;
		if (body.ends_with ("==")) body.remove_suffix (2);
		else if (body.ends_with ('=')) body.remove_suffix (1);
		if (body.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/") != body.npos
			|| otrl_proto_message_version (wire) != 3 || otrl_proto_instance (wire, &from, &to)
			|| from < OTRL_MIN_VALID_INSTAG)
			return false;
		type = otrl_proto_message_type (wire);
		if (type == OTRL_MSGTYPE_DH_COMMIT && !to) return true;
		return to >= OTRL_MIN_VALID_INSTAG && (type == OTRL_MSGTYPE_DH_COMMIT || type == OTRL_MSGTYPE_DH_KEY
			|| type == OTRL_MSGTYPE_REVEALSIG || type == OTRL_MSGTYPE_SIGNATURE || type == OTRL_MSGTYPE_DATA);
	}
};

// Keep fragments outside libotr until their full instance pair is
// checked. An untrusted sender cannot allocate a context per fragment.
struct Assembly
{
	unsigned from = 0, to = 0, index = 0, count = 0;
	Session::Time deadline { };
	std::string wire;

	bool Append (std::string_view frame, unsigned local, unsigned remote)
	{
		if (!IsFrame (frame)) return false;
		if (frame.starts_with ("?OTR:"))
		{
			if (index) return false;
			wire = frame;
			return true;
		}
		if (!frame.starts_with ("?OTR|")) return false;
		frame.remove_prefix (5);
		auto number = [&frame] (unsigned & value, char delimiter, int radix)
		{
			const auto end = frame.data () + frame.size ();
			const auto parsed = std::from_chars (frame.data (), end, value, radix);
			if (parsed.ec != std::errc { } || parsed.ptr == end || *parsed.ptr != delimiter) return false;
			frame.remove_prefix (static_cast<std::size_t> (parsed.ptr - frame.data ()) + 1);
			return true;
		};
		unsigned source, target, part, total;
		if (!number (source, '|', 16) || !number (target, ',', 16) || !number (part, ',', 10)
			|| !number (total, ',', 10) || part != index + 1 || part > total || total > MaxParts
			|| source < OTRL_MIN_VALID_INSTAG || (remote && remote != source) || (target && local != target)
			|| !frame.ends_with (','))
			return false;
		if (!index)
		{
			from = source;
			to = target;
			count = total;
			deadline = Now () + 30s;
		}
		else if (from != source || to != target || count != total) return false;
		frame.remove_suffix (1);
		wire.append (frame);
		index = part;
		return true;
	}
};

struct SmpEvent
{
	OtrlSMPEvent event = OTRL_SMPEVENT_NONE;
	unsigned short progress = 0;
	bool question = false;
	bool seen = false;
};

// One synchronous library call may produce a protocol reply or a
// heartbeat. Collect the entire result before exposing any frames.
struct Batch
{
	OtrlUserState user;
	const std::string & account, & peer;
	unsigned local, remote;
	bool requireData = false;
	bool failed = false;
	SmpEvent smp { };
	Frames frames { };
	std::map<std::string, Frames> * pollPending = nullptr;

	bool Matches (const char * name, const char * protocol, const char * recipient) const noexcept
	{
		return name && protocol && recipient && account == name && peer == recipient
			&& std::string_view (protocol) == Protocol;
	}

	bool Add (const char * wire, bool dataOnly)
	{
		Header header;
		if (!frames.empty () || !header.Read (wire) || header.from != local
			|| (dataOnly && header.type != OTRL_MSGTYPE_DATA) || header.to != remote)
			return false;
		const std::string_view value (wire);
		if (value.size () <= Outgoing)
		{
			if (!IsFrame (value)) return false;
			frames.emplace_back (value);
			return true;
		}

		// 4.1.1 injects disconnects and heartbeats directly. Apply
		// the same public fragmentation API to all outgoing bodies.
		const auto count = (value.size () + Payload - 1) / Payload;
		if (count > MaxParts) return false;
		auto * context = otrl_context_find (user, peer.c_str (), account.c_str (), Protocol, remote,
			0, nullptr, nullptr, nullptr);
		if (!context || context->protocol_version != 3 || context->our_instance != local
			|| context->their_instance != remote)
			return false;
		char ** parts = nullptr;
		if (otrl_proto_fragment_create (static_cast<int> (Outgoing), static_cast<int> (count), &parts, context, wire)
			|| !parts)
			return false;
		auto release = ScopeExit ([&] { otrl_proto_fragment_free (&parts, static_cast<unsigned short> (count)); });
		Assembly check;
		for (std::size_t i = 0; i < count; ++i)
		{
			if (!parts[i] || std::strlen (parts[i]) > Outgoing || !check.Append (parts[i], remote, local)) return false;
			frames.emplace_back (parts[i]);
		}
		return check.index == count && check.count == count && check.to == remote && check.wire == value;
	}

	// Poll can emit frames for several conversations in one libotr call.
	// Validate and fragment each one with the same per-peer Batch path
	// used by Process before queuing it for delivery.
	bool AddPoll (const char * peer, const char * wire)
	{
		if (!pollPending || !peer || !wire) return false;
		Header header;
		if (!header.Read (wire) || header.from != local || !header.to) return false;
		const std::string peerName (peer);
		Batch one { user, account, peerName, local, header.to };
		if (!one.Matches (account.c_str (), Protocol, peer) || !one.Add (wire, false) || one.failed
			|| one.frames.empty ())
			return false;
		auto & frames = (*pollPending)[peer];
		frames.insert (frames.end (), std::make_move_iterator (one.frames.begin ()),
			std::make_move_iterator (one.frames.end ()));
		return true;
	}
};

const OtrlMessageAppOps Operations = []
{
	OtrlMessageAppOps ops { };
	ops.policy = [] (void *, ConnContext *) noexcept -> OtrlPolicy
		{ return OTRL_POLICY_ALLOW_V3 | OTRL_POLICY_REQUIRE_ENCRYPTION; };
	ops.is_logged_in = [] (void * data, const char * account, const char * protocol, const char * peer) noexcept
	{
		if (!data) return 0;
		const auto & batch = *static_cast<Batch *> (data);
		if (batch.pollPending)
			return account && batch.account == account && protocol && std::string_view (protocol) == Protocol
				&& peer && IsPrivatePeer (peer) ? 1 : 0;
		return batch.Matches (account, protocol, peer) ? 1 : 0;
	};
	ops.inject_message = [] (void * data, const char * account, const char * protocol, const char * peer,
		const char * wire) noexcept
	{
		if (!data) return;
		auto & batch = *static_cast<Batch *> (data);
		try
		{
			const bool valid = batch.pollPending
				? account && batch.account == account && protocol && std::string_view (protocol) == Protocol
					&& batch.AddPoll (peer, wire)
				: batch.Matches (account, protocol, peer) && batch.Add (wire, batch.requireData);
			if (!valid) batch.failed = true;
		}
		catch (...) { batch.failed = true; }
	};
	ops.handle_msg_event = [] (void * data, OtrlMessageEvent event, ConnContext *, const char *, gcry_error_t) noexcept
	{
		if (data && event != OTRL_MSGEVENT_NONE && event != OTRL_MSGEVENT_LOG_HEARTBEAT_RCVD
			&& event != OTRL_MSGEVENT_LOG_HEARTBEAT_SENT)
			static_cast<Batch *> (data)->failed = true;
	};
	// Record only the event kind, progress and question presence.
	// Never read the library's question pointer: libotr may pass it
	// without a bounded terminator. A later explicit check or a
	// completed shared-secret comparison persists verification.
	ops.handle_smp_event = [] (void * data, OtrlSMPEvent event, ConnContext *,
		unsigned short progress, char * question) noexcept
	{
		if (!data) return;
		try
		{
			auto & batch = *static_cast<Batch *> (data);
			if (event == OTRL_SMPEVENT_NONE) return;
			if (batch.smp.seen)
			{
				batch.failed = true;
				return;
			}
			batch.smp = { event, progress, question != nullptr, true };
		}
		catch (...) { static_cast<Batch *> (data)->failed = true; }
	};
	return ops;
} ();

enum class SmpPhase { None, Requested, InProgress, Failed, Answered };

struct Conversation
{
	unsigned remote = 0;
	bool answeredQuery = false;
	Security state = Security::Negotiating;
	Session::Time deadline = Now () + 60s;
	Assembly incoming;
	Frames withheld;
	std::string print;
	SmpPhase smp = SmpPhase::None;
	unsigned short smpProgress = 0;
	bool smpQuestion = false;
	Session::Time smpDeadline { };
};

class Provider final : public OtrProvider
{
public:
	Provider (const Configuration & config, std::uint16_t servicePort)
		: m_Nick (config.nick), m_Account (m_Nick + "@" + config.destination + ":" + std::to_string (servicePort))
	{}

	bool Open (const std::filesystem::path & directory, bool create)
	{
		if (!m_User || !m_Profile.Open (directory, create)) return false;
		if (create)
		{
			if (!m_Profile.PublishStream (KeyFile, false, [this] (std::FILE * stream)
				{ return Generate (m_User.get (), m_Account.c_str (), stream) && CheckKey (); }))
				return false;
			return Save ({ }, false);
		}
		std::FILE * raw = nullptr;
		if (!m_Profile.OpenStream (KeyFile, raw) || !raw) return false;
		std::unique_ptr<std::FILE, FileCloser> file (raw);
		const bool read = !otrl_privkey_read_FILEp (m_User.get (), file.get ())
			&& !std::ferror (file.get ()) && CheckKey ();
		if (!read) return false;
		if (!ReadTrust (m_Verified)) return false;
		m_Known = m_Verified;
		return true;
	}

	std::string LocalFingerprint () const override { return m_Local; }

	Security State (std::string_view peer) const override
	{
		if (m_Failed) return Security::Failed;
		const auto it = m_Peers.find (peer);
		if (it != m_Peers.end ()) return it->second.state;
		// A broader server case map can close the plaintext path but
		// can never confer the verified state on another spelling.
		return std::ranges::any_of (m_Known, [&] (const auto & item)
			{ return Equal (peer, item.first, CaseMap::Rfc1459); }) ? Security::Finished : Security::Plain;
	}

	std::string Fingerprint (std::string_view peer) const override
	{
		const auto it = m_Peers.find (peer);
		return it == m_Peers.end () || m_Failed ? std::string { } : it->second.print;
	}

	SmpStatus Smp (std::string_view peer) const override
	{
		if (m_Failed) return { SmpState::Failed, 0, false };
		const auto it = m_Peers.find (peer);
		if (it == m_Peers.end ()) return { };
		const auto & chat = it->second;
		SmpStatus status;
		switch (chat.smp)
		{
		case SmpPhase::None: return { };
		case SmpPhase::Requested: status.state = SmpState::Requested; break;
		case SmpPhase::InProgress: status.state = SmpState::InProgress; break;
		case SmpPhase::Failed: status.state = SmpState::Failed; break;
		case SmpPhase::Answered: status.state = SmpState::Answered; break;
		}
		status.progress = status.state == SmpState::InProgress ? std::min<unsigned> (chat.smpProgress, 100u) : 0;
		status.question = status.state == SmpState::Requested ? chat.smpQuestion : false;
		return status;
	}

	void Reset () noexcept override
	{
		m_Peers.clear ();
		m_Pending.clear ();
		otrl_context_forget_all (m_User.get ());
		otrl_instag_forget_all (m_User.get ());
		m_Instance = 0;
	}

	void Forget (std::string_view peer) noexcept override
	{
		std::erase_if (m_Pending, [&] (const PrivateFrames & item)
			{ return std::string_view (item.peer) == peer; });
		const auto it = m_Peers.find (peer);
		if (it == m_Peers.end ()) return;
		if (Retire (it->first, it->second)) m_Peers.erase (it);
		else Reset ();
	}

	std::vector<PrivateFrames> TakePendingFrames () noexcept override
	{
		auto pending = std::move (m_Pending);
		m_Pending.clear ();
		return pending;
	}

	void DiscardPartial (std::string_view peer) noexcept override
	{
		const auto it = m_Peers.find (peer);
		if (it != m_Peers.end ()) it->second.incoming = { };
	}

	void Poll () noexcept override
	{
		const auto now = Now ();
		if (now >= m_NextPoll)
		{
			try
			{
				std::map<std::string, Frames> pendingPoll;
				const std::string noPeer;
				Batch pollBatch { m_User.get (), m_Account, noPeer, m_Instance, 0 };
				pollBatch.pollPending = &pendingPoll;
				otrl_message_poll (m_User.get (), &Operations, &pollBatch);
				if (pollBatch.failed)
				{
					m_Failed = true;
					return;
				}
				for (auto & [peer, frames] : pendingPoll)
					if (!frames.empty ()) m_Pending.push_back ({ peer, std::move (frames) });
			}
			catch (...)
			{
				m_Failed = true;
				return;
			}
			m_NextPoll = now + std::chrono::seconds (otrl_message_poll_get_default_interval (m_User.get ()));
		}
		for (auto it = m_Peers.begin (); it != m_Peers.end ();)
		{
			auto & chat = it->second;
			if ((chat.smp == SmpPhase::Requested || chat.smp == SmpPhase::InProgress)
				&& now >= chat.smpDeadline)
			{
				// Build a real SMP_ABORT TLV for the peer and release the
				// library's secret-derived MPIs before marking the attempt
				// failed. Poll may not emit a second frame for a stale
				// conversation.
				try
				{
					if (auto * context = Context (it->first, chat.remote); context && context->smstate)
					{
						Batch batch { m_User.get (), m_Account, it->first, m_Instance, chat.remote };
						batch.requireData = true;
						otrl_message_abort_smp (m_User.get (), &Operations, &batch, context);
						if (!batch.failed && !batch.frames.empty ())
							m_Pending.push_back ({ it->first, std::move (batch.frames) });
					}
				}
				catch (...)
				{
				}
				ClearSmp (it->first, chat);
				chat.smp = SmpPhase::Failed;
				chat.smpProgress = 0;
				chat.smpQuestion = false;
				chat.smpDeadline = { };
			}
			if (((chat.state == Security::Negotiating || !chat.withheld.empty ()) && now >= chat.deadline)
				|| (chat.incoming.index && now >= chat.incoming.deadline))
			{
				if (!Retire (it->first, chat)) return Reset ();
				it = m_Peers.erase (it);
			}
			else ++it;
		}
	}

	PrivateResult Process (Operation op, std::string_view peer, std::string_view data) override;

private:
	bool CheckKey ()
	{
		const auto * key = otrl_privkey_find (m_User.get (), m_Account.c_str (), Protocol);
		char print[OTRL_PRIVKEY_FPRINT_HUMAN_LEN] { };
		if (!key || m_User->privkey_root != key || key->next || key->pubkey_type != OTRL_PUBKEY_TYPE_DSA
			|| !key->privkey || gcry_pk_get_nbits (key->privkey) != 1024 || gcry_pk_testkey (key->privkey)
			|| !otrl_privkey_fingerprint (m_User.get (), print, m_Account.c_str (), Protocol) || !ValidPrint (print))
			return false;
		m_Local = print;
		return true;
	}

	// Instance tags live in the current connection epoch only.
	bool BeginEpoch ()
	{
		if (m_Instance) return true;
#ifdef _WIN32
#ifdef _MSC_VER
		std::FILE * memory = nullptr;
		if (tmpfile_s (&memory) != 0) memory = nullptr;
#else
		std::FILE * memory = std::tmpfile ();
#endif
#else
		char buffer[512] { };
		std::FILE * memory = ::fmemopen (buffer, sizeof (buffer), "w");
#endif
		if (!memory) return false;
		const bool generated
			= !otrl_instag_generate_FILEp (m_User.get (), memory, m_Account.c_str (), Protocol)
			&& !std::fflush (memory) && !std::ferror (memory);
		std::fclose (memory);
		if (!generated) return false;
		const auto * tag = otrl_instag_find (m_User.get (), m_Account.c_str (), Protocol);
		if (!tag || tag->instag < OTRL_MIN_VALID_INSTAG) return false;
		m_Instance = tag->instag;
		return true;
	}

	ConnContext * Context (const std::string & peer, unsigned instance) const noexcept
	{
		return otrl_context_find (m_User.get (), peer.c_str (), m_Account.c_str (), Protocol, instance,
			0, nullptr, nullptr, nullptr);
	}

	bool Retire (const std::string & peer, const Conversation & chat) noexcept
	{
		// At most one child per master. Forgetting the master also
		// releases its child. Do not retain context pointers.
		if (auto * master = Context (peer, OTRL_INSTAG_MASTER))
		{
			if (chat.remote)
				if (auto * child = Context (peer, chat.remote)) otrl_context_force_plaintext (child);
			otrl_context_force_plaintext (master);
			return !otrl_context_forget (master);
		}
		return true;
	}

	bool ValidPeer (std::string_view peer) const
	{
		return IsPrivatePeer (peer) && Fold (peer) == peer && !Equal (peer, m_Nick, CaseMap::Rfc1459);
	}

	// This file contains only explicitly verified public fingerprints.
	// Its mandatory trailer detects truncation at a record boundary.
	std::string Prefix () const { return "openi2pd-otr 1\t" + m_Account + "\t" + m_Local + "\n"; }

	bool ReadTrust (Prints & prints) const
	{
		std::string data;
		if (!m_Profile.ReadBytes (TrustFile, data)) return false;
		std::string_view text (data);
		const auto prefix = Prefix ();
		if (!text.starts_with (prefix)) return false;
		text.remove_prefix (prefix.size ());
		while (text != ".\n")
		{
			const auto end = text.find ('\n');
			if (end == text.npos || prints.size () >= Session::MaxPeers) return false;
			const auto line = text.substr (0, end);
			const auto tab = line.find ('\t');
			if (tab == line.npos) return false;
			const auto peer = line.substr (0, tab), print = line.substr (tab + 1);
			if (!ValidPeer (peer) || !ValidPrint (print) || !prints.emplace (peer, print).second) return false;
			text.remove_prefix (end + 1);
		}
		return true;
	}

	bool Save (const Prints & prints, bool replace)
	{
		if (replace)
		{
			Prints previous;
			if (!ReadTrust (previous) || previous != m_Verified) return false;
		}
		auto text = Prefix ();
		for (const auto & [peer, print] : prints) text.append (peer).append ("\t").append (print).append ("\n");
		text.append (".\n");
		return text.size () <= MaxFile && m_Profile.PublishBytes (TrustFile, replace, text);
	}

	bool Trust (Batch & batch, Conversation & chat, Operation op, std::string_view data);
	bool Encrypt (Batch & batch, const Conversation & chat, std::string_view text);
	bool Receive (Batch & batch, Conversation & chat, std::string_view data, PrivateResult & result);
	bool SendSmp (Batch & batch, Conversation & chat, std::string_view secret);
	bool AbortSmp (Batch & batch, Conversation & chat);
	bool AbortSmpQuiet (Batch & batch, Conversation & chat) noexcept;
	bool ApplySmp (Batch & batch, Conversation & chat);
	bool MarkVerified (const std::string & peer, Conversation & chat, const std::string & print);
	void ClearSmp (const std::string & peer, Conversation & chat) noexcept;
	std::vector<std::string> TakePendingFor (std::string_view peer);

	Profile m_Profile;
	User m_User { otrl_userstate_create (), &otrl_userstate_free };
	const std::string m_Nick, m_Account;
	std::string m_Local;
	unsigned m_Instance = 0;
	Session::Time m_NextPoll { };
	bool m_Failed = false;
	Prints m_Verified, m_Known;
	std::map<std::string, Conversation, std::less<>> m_Peers;
	std::vector<PrivateFrames> m_Pending;
};

void Provider::ClearSmp (const std::string & peer, Conversation & chat) noexcept
{
	try
	{
		// libotr owns the OtrlSMState allocation for the connection lifetime;
		// otrl_sm_state_free releases and resets its MPIs (g1 becomes NULL)
		// while keeping the struct pointer valid for lazy reinitialization.
		if (auto * context = Context (peer, chat.remote); context && context->smstate)
			otrl_sm_state_free (context->smstate);
	}
	catch (...)
	{
	}
	chat.smp = SmpPhase::None;
	chat.smpProgress = 0;
	chat.smpQuestion = false;
	chat.smpDeadline = { };
}

bool Provider::AbortSmpQuiet (Batch & batch, Conversation & chat) noexcept
{
	try
	{
		if (chat.smp == SmpPhase::Requested || chat.smp == SmpPhase::InProgress)
		{
			if (auto * context = Context (batch.peer, chat.remote); context && context->smstate)
			{
				batch.requireData = true;
				otrl_message_abort_smp (m_User.get (), &Operations, &batch, context);
			}
		}
		ClearSmp (batch.peer, chat);
		return !batch.failed;
	}
	catch (...)
	{
		batch.failed = true;
		ClearSmp (batch.peer, chat);
		return false;
	}
}

bool Provider::MarkVerified (const std::string & peer, Conversation & chat, const std::string & print)
{
	if (print.empty () || !ValidPrint (print) || chat.print != print) return false;
	const auto verified = m_Verified.find (peer);
	if (verified != m_Verified.end () && verified->second == print)
	{
		chat.state = Security::Verified;
		return true;
	}
	Prints updated = m_Verified;
	updated.insert_or_assign (peer, print);
	// Shared-secret success follows the same durable trust replacement
	// rule as an explicit fingerprint check. A failed save blocks use.
	if (!Save (updated, true))
	{
		m_Failed = true;
		return false;
	}
	m_Verified.swap (updated);
	m_Known.insert_or_assign (peer, print);
	chat.state = Security::Verified;
	return true;
}

std::vector<std::string> Provider::TakePendingFor (std::string_view peer)
{
	std::vector<std::string> frames;
	for (auto it = m_Pending.begin (); it != m_Pending.end ();)
	{
		if (std::string_view (it->peer) == peer)
		{
			frames.insert (frames.end (), std::make_move_iterator (it->frames.begin ()),
				std::make_move_iterator (it->frames.end ()));
			it = m_Pending.erase (it);
		}
		else
			++it;
	}
	return frames;
}

bool Provider::ApplySmp (Batch & batch, Conversation & chat)
{
	if (!batch.smp.seen) return true;
	const auto now = Now ();
	const auto progress = static_cast<unsigned short> (std::min<unsigned> (batch.smp.progress, 100u));
	switch (batch.smp.event)
	{
	case OTRL_SMPEVENT_NONE:
		return true;
	case OTRL_SMPEVENT_ASK_FOR_SECRET:
	case OTRL_SMPEVENT_ASK_FOR_ANSWER:
		chat.smp = SmpPhase::Requested;
		chat.smpProgress = 0;
		chat.smpQuestion = batch.smp.event == OTRL_SMPEVENT_ASK_FOR_ANSWER;
		chat.smpDeadline = now + SmpTimeout;
		return true;
	case OTRL_SMPEVENT_IN_PROGRESS:
		if (chat.smp != SmpPhase::InProgress) chat.smpDeadline = now + SmpTimeout;
		chat.smp = SmpPhase::InProgress;
		chat.smpProgress = progress;
		return true;
	case OTRL_SMPEVENT_SUCCESS:
	{
		if (chat.smpQuestion)
		{
			// Answering a peer's question proves our identity to the
			// asker. It does not authenticate the asker to us.
			const bool verified = chat.state == Security::Verified;
			ClearSmp (batch.peer, chat);
			if (!verified) chat.smp = SmpPhase::Answered;
			return true;
		}
		const bool verified = MarkVerified (batch.peer, chat, chat.print);
		ClearSmp (batch.peer, chat);
		return verified;
	}
	case OTRL_SMPEVENT_FAILURE:
		ClearSmp (batch.peer, chat);
		chat.smp = SmpPhase::Failed;
		chat.smpProgress = 0;
		chat.smpQuestion = false;
		chat.smpDeadline = { };
		return true;
	case OTRL_SMPEVENT_ABORT:
		ClearSmp (batch.peer, chat);
		return true;
	case OTRL_SMPEVENT_CHEATED:
	case OTRL_SMPEVENT_ERROR:
		try
		{
			if (auto * context = Context (batch.peer, chat.remote); context && context->smstate)
			{
				batch.requireData = true;
				otrl_message_abort_smp (m_User.get (), &Operations, &batch, context);
			}
		}
		catch (...)
		{
			batch.failed = true;
		}
		ClearSmp (batch.peer, chat);
		chat.smp = SmpPhase::Failed;
		chat.smpProgress = 0;
		chat.smpQuestion = false;
		chat.smpDeadline = { };
		return true;
	}
	return false;
}

bool Provider::SendSmp (Batch & batch, Conversation & chat, std::string_view secret)
{
	if (!Session::ValidSmpSecret (secret)) return false;
	if (chat.state != Security::Verified && chat.state != Security::Unverified) return false;
	if (chat.smp == SmpPhase::InProgress) return false;
	auto * context = Context (batch.peer, chat.remote);
	if (!context || !context->smstate || context->msgstate != OTRL_MSGSTATE_ENCRYPTED
		|| context->protocol_version != 3 || chat.print.empty () || ActivePrint (context) != chat.print)
		return false;
	const bool respond = chat.smp == SmpPhase::Requested;
	const bool question = respond && chat.smpQuestion;
	std::vector<unsigned char> key (secret.size ());
	std::memcpy (key.data (), secret.data (), key.size ());
	auto erase = ScopeExit ([&] { OPENSSL_cleanse (key.data (), key.size ()); });
	batch.requireData = true;
	if (respond)
		otrl_message_respond_smp (m_User.get (), &Operations, &batch, context, key.data (), key.size ());
	else
		otrl_message_initiate_smp (m_User.get (), &Operations, &batch, context, key.data (), key.size ());
	if (batch.failed || batch.smp.seen || batch.frames.empty ()) return false;
	chat.smp = SmpPhase::InProgress;
	chat.smpProgress = 0;
	chat.smpQuestion = question;
	chat.smpDeadline = Now () + SmpTimeout;
	return true;
}

bool Provider::AbortSmp (Batch & batch, Conversation & chat)
{
	if (chat.state != Security::Verified && chat.state != Security::Unverified) return false;
	auto * context = Context (batch.peer, chat.remote);
	if (!context || !context->smstate || context->msgstate != OTRL_MSGSTATE_ENCRYPTED
		|| context->protocol_version != 3 || chat.print.empty () || ActivePrint (context) != chat.print)
		return false;
	if (chat.smp != SmpPhase::Requested && chat.smp != SmpPhase::InProgress)
	{
		ClearSmp (batch.peer, chat);
		return true;
	}
	batch.requireData = true;
	otrl_message_abort_smp (m_User.get (), &Operations, &batch, context);
	const bool sent = !batch.failed && !batch.frames.empty ();
	ClearSmp (batch.peer, chat);
	return sent;
}

bool Provider::Trust (Batch & batch, Conversation & chat, Operation op, std::string_view data)
{
	const auto known = m_Known.find (batch.peer);
	if (known == m_Known.end () || chat.print.empty () || chat.print != ActivePrint (Context (batch.peer, chat.remote)))
		return false;
	Prints updated = m_Verified;
	auto print = chat.print;
	if (op == Operation::Verify)
	{
		if (data != print) return false;
		updated.insert_or_assign (batch.peer, print);
	}
	else if (!data.empty () || chat.state != Security::Verified || !updated.erase (batch.peer)) return false;

	// No trust changes in memory until the replacement is durable.
	// A directory sync failure after rename is ambiguous. Stop using
	// the profile until the operator reopens and checks it.
	if (!Save (updated, true))
	{
		m_Failed = true;
		return false;
	}
	m_Verified.swap (updated);
	known->second.swap (print);
	chat.state = op == Operation::Verify ? Security::Verified : Security::Unverified;
	if (chat.smp == SmpPhase::Requested || chat.smp == SmpPhase::InProgress)
		(void)AbortSmpQuiet (batch, chat);
	else
		ClearSmp (batch.peer, chat);
	if (!chat.withheld.empty ())
	{
		batch.frames.insert (batch.frames.end (), std::make_move_iterator (chat.withheld.begin ()),
			std::make_move_iterator (chat.withheld.end ()));
		chat.withheld.clear ();
	}
	return true;
}

bool Provider::Encrypt (Batch & batch, const Conversation & chat, std::string_view text)
{
	if ((chat.state != Security::Verified && chat.state != Security::Unverified)
		|| text.size () > MaxLine || !IsChatText (text) || text.find ('\0') != text.npos)
		return false;
	auto * active = Context (batch.peer, chat.remote);
	if (!active || chat.print.empty () || ActivePrint (active) != chat.print) return false;

	std::array<char, MaxLine + 1> input { };
	auto erase = ScopeExit ([&] { OPENSSL_cleanse (input.data (), input.size ()); });
	std::ranges::copy (text, input.begin ());
	char * wire = nullptr;
	ConnContext * used = nullptr;
	const auto error = otrl_message_sending (m_User.get (), &Operations, &batch, m_Account.c_str (), Protocol,
		batch.peer.c_str (), chat.remote, input.data (), nullptr, &wire, OTRL_FRAGMENT_SEND_SKIP, &used, nullptr, nullptr);
	auto release = ScopeExit ([&] { otrl_message_free (wire); });
	return !error && !batch.failed && active == used && ActivePrint (used) == chat.print && batch.Add (wire, true);
}

bool Provider::Receive (Batch & batch, Conversation & chat, std::string_view data, PrivateResult & result)
{
	// A new fingerprint blocks both directions. Never keep a message
	// for later decryption or delivery after operator verification.
	if (chat.state == Security::Changed) return true;
	Header header;
	std::string wire;
	if (data == Query) wire = Query;
	else
	{
		auto & parts = chat.incoming;
		if (!parts.Append (data, m_Instance, chat.remote)) return false;
		if (parts.index < parts.count) return true;
		wire.swap (parts.wire);
		if (!header.Read (wire.c_str ()) || (parts.index && (header.from != parts.from || header.to != parts.to))
			|| (header.to && header.to != m_Instance) || (chat.remote && header.from != chat.remote))
			return false;
		parts = { };
		// Admit one child instance, only for a live exchange. Other
		// devices have to start a fresh handshake.
		if (!chat.remote && header.type != OTRL_MSGTYPE_DH_COMMIT && header.type != OTRL_MSGTYPE_DH_KEY)
			return false;
		if (chat.state == Security::Negotiating)
		{
			if (header.type == OTRL_MSGTYPE_DATA) return false;
		}
		else if (header.type != OTRL_MSGTYPE_DATA) return false;
		batch.remote = chat.remote = header.from;
	}

	ConnContext * context = nullptr;
	char * plain = nullptr;
	OtrlTLV * tlvs = nullptr;
	const int internal = otrl_message_receiving (m_User.get (), &Operations, &batch, m_Account.c_str (), Protocol,
		batch.peer.c_str (), wire.c_str (), &plain, &tlvs, &context, nullptr, nullptr);
	auto release = ScopeExit ([&]
		{
			if (plain) OPENSSL_cleanse (plain, std::strlen (plain));
			otrl_message_free (plain);
			otrl_tlv_free (tlvs);
		});
	if (batch.failed || !context || context != Context (batch.peer, chat.remote)
		|| context->our_instance != m_Instance || context->their_instance != chat.remote)
		return false;
	bool sawSmpAbort = false;
	for (const auto * tlv = tlvs; tlv; tlv = tlv->next)
	{
		if (tlv->type == OTRL_TLV_SMP_ABORT) sawSmpAbort = true;
		switch (tlv->type)
		{
		case OTRL_TLV_PADDING:
		case OTRL_TLV_DISCONNECTED:
		case OTRL_TLV_SMP1:
		case OTRL_TLV_SMP2:
		case OTRL_TLV_SMP3:
		case OTRL_TLV_SMP4:
		case OTRL_TLV_SMP_ABORT:
		case OTRL_TLV_SMP1Q: break;
		default: return false;
		}
	}
	if (context->msgstate == OTRL_MSGSTATE_FINISHED)
	{
		chat.state = Security::Finished;
		return internal && (!plain || !*plain);
	}
	if (context->msgstate != OTRL_MSGSTATE_ENCRYPTED)
		return internal && !plain && chat.state == Security::Negotiating && !batch.frames.empty ();

	auto print = ActivePrint (context);
	if (!ValidPrint (print) || print == m_Local) return false;
	if (chat.state == Security::Negotiating)
	{
		if (!internal || plain || (header.type != OTRL_MSGTYPE_REVEALSIG && header.type != OTRL_MSGTYPE_SIGNATURE))
			return false;
		auto known = m_Known.find (batch.peer);
		if (known == m_Known.end ())
		{
			if (m_Known.size () == Session::MaxPeers) return false;
			// A server can change its case map after reconnect. A
			// prior conflicting alias requires another comparison.
			const auto alias = std::ranges::find_if (m_Known, [&] (const auto & item)
				{ return print != item.second && Equal (batch.peer, item.first, CaseMap::Rfc1459); });
			known = m_Known.emplace (batch.peer, alias == m_Known.end () ? print : alias->second).first;
		}
		chat.print = print;
		if (known->second != print)
		{
			chat.state = Security::Changed;
			// A responder can owe a final Signature at this point.
			// Hold only that protocol reply until verification.
			chat.withheld.swap (batch.frames);
		}
		else
		{
			const auto trusted = m_Verified.find (batch.peer);
			chat.state = trusted != m_Verified.end () && trusted->second == print
				? Security::Verified : Security::Unverified;
		}
		return true;
	}
	if (print != chat.print || header.type != OTRL_MSGTYPE_DATA) return false;
	if (sawSmpAbort && !batch.smp.seen) ClearSmp (batch.peer, chat);
	if (batch.smp.seen && !ApplySmp (batch, chat)) return false;
	if (internal)
	{
		if (plain && *plain) return false;
		return true;
	}
	// A null replacement is libotr's ordinary plaintext path. An SMP
	// TLV-only data message may also have an empty decrypted body.
	if (!plain || !*plain) return batch.smp.seen;
	if (!IsChatText (plain)) return false;
	// Keep short plaintext out of moved-from inline string storage.
	result.plaintext.emplace ().reserve (MaxLine);
	result.plaintext->assign (plain);
	return true;
}

PrivateResult Provider::Process (Operation op, std::string_view peer, std::string_view data)
{
	try
	{
		if (m_Failed || !ValidPeer (peer)) return { };
		Poll ();
		if (m_Failed)
		{
			Reset ();
			return { };
		}
		// Reject malformed operations before taking the peer's pending
		// asynchronous frames, otherwise an invalid request would discard a
		// timeout abort that the next Tick or valid operation must deliver.
		if (op == Operation::Smp && !Session::ValidSmpSecret (data)) return { };
		if (op == Operation::AbortSmp && !data.empty ()) return { };
		if (op == Operation::Decrypt && !data.starts_with ("?OTR|")) DiscardPartial (peer);
		if (op == Operation::Smp)
		{
			const auto existing = m_Peers.find (peer);
			if (existing != m_Peers.end () && existing->second.smp == SmpPhase::InProgress) return { };
		}
		// Take pending asynchronous frames only when returning a successful
		// result; invalid requests and failure paths leave them for Tick (or
		// let Forget/Reset retire the conversation) instead of dropping them.
		auto complete = [this, peer] (PrivateResult result)
		{
			auto pending = TakePendingFor (peer);
			if (pending.empty ()) return result;
			pending.insert (pending.end (), std::make_move_iterator (result.frames.begin ()),
				std::make_move_iterator (result.frames.end ()));
			result.frames = std::move (pending);
			return result;
		};
		const bool start = op == Operation::Start && data.empty ();
		if (start || (op == Operation::Decrypt && data == Query))
		{
			const auto previous = m_Peers.find (peer);
			if (previous != m_Peers.end ())
			{
				const auto & chat = previous->second;
				// Repeated remote queries cannot reset the original
				// deadline or displace a pending comparison.
				if (!start && chat.state == Security::Changed) return complete (PrivateResult { true, { }, { } });
				if (!start && chat.state == Security::Negotiating)
				{
					if (chat.answeredQuery || chat.remote) return complete (PrivateResult { true, { }, { } });
				}
				else if (Retire (previous->first, previous->second)) m_Peers.erase (previous);
				else Reset ();
			}
			else if (m_Peers.size () >= Session::MaxPeers) return { };
			if (!BeginEpoch ())
			{
				Reset ();
				return { };
			}
			auto & conversation = m_Peers.try_emplace (std::string (peer)).first->second;
			// The protocol query is complete. libotr's default query
			// also contains an account name, HTML and line breaks.
			if (start) return complete (PrivateResult { true, { Query }, { } });
			conversation.answeredQuery = true;
		}
		const auto it = m_Peers.find (peer);
		if (it == m_Peers.end ()) return { };
		auto & chat = it->second;
		Batch batch { m_User.get (), m_Account, it->first, m_Instance, chat.remote };
		PrivateResult result;
		switch (op)
		{
			case Operation::Start: return { };
			case Operation::End:
				if (!data.empty ()) return { };
				if (chat.state == Security::Verified || chat.state == Security::Unverified)
				{
					otrl_message_disconnect (m_User.get (), &Operations, &batch, m_Account.c_str (), Protocol,
						batch.peer.c_str (), chat.remote);
					if (batch.frames.empty ()) batch.failed = true;
				}
				result.ok = !batch.failed;
				chat.state = Security::Finished;
				break;
			case Operation::Verify:
			case Operation::Untrust:
				result.ok = Trust (batch, chat, op, data);
				if (m_Failed) { Reset (); return { }; }
				if (!result.ok) return { };
				break;
			case Operation::Encrypt:
				if (chat.state != Security::Verified && chat.state != Security::Unverified) return { };
				result.ok = Encrypt (batch, chat, data);
				break;
			case Operation::Decrypt:
				result.ok = Receive (batch, chat, data, result);
				break;
			case Operation::Smp:
				if (chat.state != Security::Verified && chat.state != Security::Unverified) return { };
				result.ok = SendSmp (batch, chat, data);
				break;
			case Operation::AbortSmp:
				if (chat.state != Security::Verified && chat.state != Security::Unverified) return { };
				result.ok = AbortSmp (batch, chat);
				break;
		}
		if (m_Failed)
		{
			Reset ();
			return { };
		}
		if (!result.ok || batch.failed)
		{
			Forget (peer);
			return { };
		}
		result.frames.swap (batch.frames);
		if (chat.state == Security::Finished) Forget (peer);
		return complete (std::move (result));
	}
	catch (...)
	{
		Forget (peer);
		return { };
	}
}
}

void SetOtrTestClockOffset (std::chrono::seconds offset) noexcept
{
	TestClockOffset = offset;
}

std::unique_ptr<OtrProvider> OpenOtr (const Configuration & config, std::uint16_t servicePort,
	const std::filesystem::path & directory, OtrIdentity action) noexcept
{
	try
	{
		if (!Valid (config) || (action != OtrIdentity::Load && action != OtrIdentity::CreateConfirmed))
			return { };
		static const bool initialized = Initialize ();
		if (!initialized) return { };
		auto provider = std::make_unique<Provider> (config, servicePort);
		if (!provider->Open (directory, action == OtrIdentity::CreateConfirmed)) return { };
		return provider;
	}
	catch (...) { return { }; }
}
}
