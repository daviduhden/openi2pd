/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: single-owner IRC protocol state and private-message policy.
 */

#pragma once

#include "Protocol.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace openi2pd::irc
{
enum class Phase { Offline, Connecting, Registering, Online, Waiting, Closing, Closed };
enum class Privacy { Block, RequireOtr, VerifiedOnly, Manual, Opportunistic, AllowPlain };
enum class Security { Unavailable, Plain, Negotiating, Unverified, Verified, Changed, Finished, Failed };
enum class Operation { Start, End, Verify, Untrust, Encrypt, Decrypt, Smp, AbortSmp };
enum class SmpState { Idle, Requested, InProgress, Failed, Answered };
enum class Kind { Message, Action, Notice, Join, Part, Quit, Nick, Kick, Topic, Names, Mode, Reply, Error, Status, Otr, Invite };

/// One operator-selected plaintext ircclient tunnel per session. The
/// destination identifies the expected route. Only port goes to connect().
struct Configuration
{
	std::string destination;
	std::uint16_t port = 0;
	std::string nick;
	std::vector<std::string> channels;
	bool reconnect = false;
	Privacy privacy = Privacy::RequireOtr;
	std::string altNick;
};

bool Valid (const Configuration & config);

struct Member
{
	std::string nick, prefixes;
	bool operator== (const Member &) const = default;
};

struct Event
{
	Event () = default;
	Event (const Event &) = default;
	Event & operator= (const Event &) = delete;
	Kind kind = Kind::Status;
	std::string target, sender, text;
	bool secure = false;
	std::string time;
	Security security = Security::Plain;
	std::string account;
	std::uint64_t serial = 0;
	~Event ();
};

struct SmpStatus
{
	SmpState state = SmpState::Idle;
	unsigned progress = 0;
	bool question = false;
	bool operator== (const SmpStatus &) const = default;
};

struct PrivateResult
{
	bool ok = false;
	std::vector<std::string> frames;
	std::optional<std::string> plaintext;
};

struct PrivateFrames
{
	std::string peer;
	std::vector<std::string> frames;
};

/// One provider per network and local account, owned by the caller.
/// The peer is a folded nickname. Verify receives a user-supplied
/// fingerprint. Encrypt and Decrypt return complete protocol bodies
/// without IRC commands or CRLF. Reset retires all live conversations.
class PrivateProvider
{
public:
	virtual ~PrivateProvider () = default;
	virtual Security State (std::string_view peer) const = 0;
	virtual std::string Fingerprint (std::string_view peer) const = 0;
	virtual SmpStatus Smp (std::string_view) const { return { }; }
	virtual PrivateResult Process (Operation op, std::string_view peer, std::string_view data) = 0;
	virtual void Reset () noexcept = 0;
	virtual void Forget (std::string_view) noexcept { Reset (); }
	/// A non-frame direct message interrupts this peer's reassembly.
	virtual void DiscardPartial (std::string_view) noexcept { }
	virtual void Poll () noexcept { }
	/// Provider-initiated frames (for example an SMP timeout abort) that
	/// must be queued through the same bounded private-message path.
	virtual std::vector<PrivateFrames> TakePendingFrames () noexcept { return { }; }
};

/// A session, its transport and the optional provider share one owner
/// thread. Nothing here opens a file, resolves a name or owns a socket.
class Session final
{
public:
	using Clock = std::chrono::steady_clock;
	using Time = Clock::time_point;
	static constexpr std::size_t MaxEvents = 512, MaxQueued = 64, MaxChannels = 16, MaxPeers = 64;
	static constexpr std::size_t MaxSmpSecret = 256;
	static constexpr std::size_t MaxMembers = 512, MaxMembersTotal = 2048, MaxChanges = 128;

	static std::string_view SmpSecret (std::string_view arguments) noexcept
	{
		return arguments.size () > 4 && arguments[3] == ' ' ? arguments.substr (4) : std::string_view { };
	}
	static bool ValidSmpSecret (std::string_view secret) noexcept
	{
		return !secret.empty () && secret.size () <= MaxSmpSecret && secret.find ('\0') == secret.npos
			&& IsText (secret);
	}

	explicit Session (Configuration config, PrivateProvider * provider = nullptr);
	~Session ();
	Session (const Session &) = delete;
	Session & operator= (const Session &) = delete;

	/// Refuse new chat and protocol actions during a partial read.
	/// Rejected operands are never retained for a later retry.
	/// A queued write does not prove delivery.
	bool Command (std::string_view input, Time now = Clock::now ());
	Phase State () const { return m_Phase; }
	const Configuration & Config () const { return m_Config; }
	const std::string & Nick () const { return m_Nick; }
	const std::string & Target () const { return m_Target; }
	std::uint64_t SelectionSerial () const { return m_SelectionSerial; }
	const std::vector<std::string> & Channels () const { return m_Channels; }
	/// Per-session folded names, never evidence of a trusted identity.
	const std::set<std::string> & Queries () const { return m_Queries; }
	/// Members and topic borrow the current channel state. Copy before
	/// the next mutation. An incomplete list is suitable for display only.
	const std::vector<Member> & Members (std::string_view channel) const;
	std::string_view Topic (std::string_view channel) const;
	bool MembersComplete (std::string_view channel) const;
	const std::deque<Event> & Events () const { return m_Events; }
	const std::set<std::string> & Capabilities () const { return m_Enabled; }
	CaseMap Mapping () const { return m_Mapping; }
	Security Protection (std::string_view peer) const;
	std::string Fingerprint (std::string_view peer) const;
	SmpStatus Smp (std::string_view peer) const;
	void Clear () { m_Events.clear (); }

	/// Synchronous adapter boundary. Retire the old stream on each new
	/// epoch. A pending view expires at the next mutating call. Only
	/// consume bytes that the nonblocking write actually accepted.
	/// Feed records completed writes at the start of each input line.
	/// A later Consume cannot authorize a reply already in progress.
	std::uint64_t Epoch () const { return m_Epoch; }
	void Tick (Time now);
	void Opened (Time now);
	void Lost (Time now);
	bool Feed (std::string_view bytes, Time now);
	std::string_view Pending () const;
	void Consume (std::size_t bytes);

private:
	friend class Tunnel;
	struct Lifetime { };
	const std::shared_ptr<Lifetime> m_Lifetime = std::make_shared<Lifetime> ();

	enum class Negotiation { Initial, Listing, Requesting, Ending, Complete };
	enum class MemberOp { Join, Leave, Rename, Grant, Revoke };
	struct Change
	{
		MemberOp op;
		std::string nick, value;
	};
	struct Room
	{
		std::string topic;
		std::vector<Member> members, staging;
		std::vector<Change> changes;
		// Zero while queued. A written request with no deadline is
		// draining an abandoned reply through the next 366.
		std::optional<std::uint64_t> namesWrite;
		std::optional<Time> deadline;
		bool complete = false, partial = false, parting = false;
	};

	struct Packet
	{
		std::string bytes, target;
		Time deadline;
		bool frame = false;
		Security security = Security::Plain;
		~Packet ();
	};

	void ResetStream ();
	void Begin (Time now);
	void Finish ();
	bool Queue (std::string line, std::string_view target = { }, bool frame = false);
	bool QueueProviderFrames (std::string_view peer, const std::vector<std::string> & frames);
	bool CancelUnsent (std::string_view command, std::string_view target = { });
	bool PendingPrivate (std::string_view peer, bool includeFrames) const;
	bool Chat (Kind kind, std::string_view target, std::string_view text);
	bool ChannelCommand (std::string_view command, std::string_view arguments);
	bool OtrCommand (std::string_view arguments);
	bool Private (Operation op, std::string_view peer, std::string_view data = { });
	bool Locked (std::string_view peer) const;
	bool AdmitQuery (std::string_view peer);
	bool PlainAllowed (std::string_view peer) const;
	bool EncryptedAllowed (Security security) const;
	void ForgetConversations ();
	bool RetirePeer (std::string_view peer, std::string_view replacement);
	bool Receive (const Message & message);
	bool Cap (const Message & message);
	bool RequestCapabilities ();
	bool Support (const Message & message);
	bool IncomingChat (const Message & message);
	void Post (Kind kind, std::string_view target, std::string_view sender, std::string_view text,
		Security security = Security::Plain);
	bool Same (std::string_view left, std::string_view right) const;
	void Select (std::string_view target);
	bool Joined (std::string_view channel) const;
	bool CanReply (std::uint64_t write) const;
	bool CanJoin (std::string_view channel) const;
	bool FinishJoin (std::string_view channel);
	bool Writable (std::string_view channel) const;
	bool Leave (std::string_view channel);
	std::size_t MemberLimit (const Room & room, bool staging) const;
	void BeginNames (Room & room);
	void DropNames (Room & room);
	void InvalidateRoles ();
	void ReadNames (std::string_view channel, std::string_view names);
	void FinishNames (std::string_view channel);
	void UpdateMembers (std::string_view channel, MemberOp op, std::string_view nick, std::string_view value = { });
	void Apply (Room & room, const Change & change);
	void ReadModes (const Message & message);
	void Prefixes (std::string_view value);
	void ModeGroups (std::string_view value);
	void SetTopic (std::string_view channel, std::string_view sender, std::string_view topic);

	Configuration m_Config;
	PrivateProvider * m_Provider;
	Phase m_Phase = Phase::Offline;
	std::uint64_t m_Epoch = 0, m_EventSerial = 0, m_SelectionSerial = 0;
	bool m_Quit = false, m_AltAttempted = false;
	std::optional<std::uint64_t> m_PingWrite;
	std::uint64_t m_Writes = 0, m_WritesAtLineStart = 0, m_WelcomeWrite = 0, m_NickWrite = 0, m_CapWrite = 0;
	unsigned int m_Attempts = 0;
	Time m_Now { }, m_Deadline { }, m_LineDeadline { }, m_RateStart { }, m_Idle { };
	Time m_ProviderPoll { }, m_NickDeadline { };
	std::size_t m_Received = 0, m_Sent = 0, m_Offset = 0;
	std::string m_Nick, m_RequestedNick, m_Target, m_Line;
	std::vector<std::string> m_Channels, m_Ignored;
	std::map<std::string, std::uint64_t> m_Joining, m_DrainingNames;
	std::map<std::string, Room> m_Rooms;
	// Retire an unsent control line without copying or moving
	// other packets, which may contain private messages.
	std::list<Packet> m_Output;
	std::deque<Event> m_Events;
	CaseMap m_Mapping = CaseMap::Rfc1459;
	std::size_t m_NickLimit = MaxNick, m_ChannelLimit = MaxChannel;
	std::string m_Types = "#&+!", m_Prefixes = "@+", m_Roles = "ov";
	std::array<std::string, 4> m_Groups { "beI", "k", "l", "imnpst" };
	std::set<std::string> m_Offered, m_Enabled, m_Requested, m_Acknowledged, m_Withdrawn;
	Negotiation m_Cap = Negotiation::Initial;
	std::string m_Time, m_Account;

	// Record every attempted protected conversation across reconnects.
	// Never silently return to plaintext after a failed or closed exchange.
	std::set<std::string> m_Protected, m_Queries;
};
}
