/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated system libotr exchanges and profile boundaries.
 */

#include "irc/Otr.h"
#include "TemporaryDirectory.h"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace openi2pd::irc
{
// Defined in irc/Otr.cpp to trigger SMP timeout checks deterministically.
void SetOtrTestClockOffset (std::chrono::seconds offset) noexcept;
}

namespace
{
using namespace openi2pd::irc;
using namespace std::string_view_literals;
namespace fs = std::filesystem;

const Configuration Alice { "chat.test.i2p", 6669, "Alice", { }, false, Privacy::VerifiedOnly, { } };
const Configuration Bob { "chat.test.i2p", 6669, "Bob", { }, false, Privacy::RequireOtr, { } };
constexpr auto Create = OtrIdentity::CreateConfirmed;
constexpr auto Start = Operation::Start, Decrypt = Operation::Decrypt, Encrypt = Operation::Encrypt;
constexpr auto Verify = Operation::Verify, Untrust = Operation::Untrust, End = Operation::End;
constexpr auto SmpOp = Operation::Smp, AbortSmp = Operation::AbortSmp;

void Refused (const PrivateResult & result)
{
	assert (!result.ok && !result.plaintext && result.frames.empty ());
}

void CheckFrame (std::string_view frame)
{
	assert (frame.size () <= 256 && IsFrame (frame));
	assert (frame == "?OTRv3?" || frame.starts_with ("?OTR:") || frame.starts_with ("?OTR|"));
	assert (frame.find ("chat.test.i2p") == frame.npos && frame.find ("fixture text") == frame.npos);
}

PrivateResult Deliver (OtrProvider & receiver, std::string_view sender, const PrivateResult & sent)
{
	assert (sent.ok && !sent.frames.empty () && sent.frames.size () <= 64 && !sent.plaintext);
	PrivateResult received;
	for (const auto & frame : sent.frames)
	{
		CheckFrame (frame);
		assert (received.frames.empty () && !received.plaintext);
		received = receiver.Process (Decrypt, sender, frame);
		assert (received.ok);
	}
	return received;
}

PrivateResult Commit (OtrProvider & alice, OtrProvider & bob)
{
	const auto query = alice.Process (Start, "bob", { });
	assert (query.ok && query.frames.size () == 1 && query.frames.front () == "?OTRv3?");
	assert (alice.State ("bob") == Security::Negotiating);
	Refused (alice.Process (Encrypt, "bob", "fixture text"));
	const auto commit = Deliver (bob, "alice", query);
	assert (bob.State ("alice") == Security::Negotiating && commit.frames.size () > 1);
	return commit;
}

PrivateResult Signature (OtrProvider & alice, OtrProvider & bob)
{
	const auto key = Deliver (alice, "bob", Commit (alice, bob));
	const auto reveal = Deliver (bob, "alice", key);
	auto signature = Deliver (alice, "bob", reveal);
	assert (alice.Fingerprint ("bob") == bob.LocalFingerprint ());
	return signature;
}

void Connect (OtrProvider & alice, OtrProvider & bob)
{
	const auto done = Deliver (bob, "alice", Signature (alice, bob));
	assert (done.frames.empty () && !done.plaintext);
	assert (bob.Fingerprint ("alice") == alice.LocalFingerprint ());
}

void InvalidFrames (OtrProvider & alice, OtrProvider & bob)
{
	Refused (alice.Process (SmpOp, "bob", "fixture secret"));
	Refused (alice.Process (AbortSmp, "bob", { }));
	Refused (alice.Process (Start, "#room", { }));
	Refused (alice.Process (Start, "nickserv", { }));
	Refused (alice.Process (Start, "alice", { }));
	Refused (alice.Process (Start, "bob", "fixture text"));
	Refused (alice.Process (Encrypt, "bob", "fixture text"));
	for (const auto frame : { "fixture text"sv, "?OTRv2?"sv, "?OTRv23?"sv, "?OTRv3? extra"sv,
		"?OTRv3?\0suffix"sv, "?OTR Error: test"sv, "?OTR:AAICAA==."sv, "?OTR,1,1,?OTR:AAAA.,"sv,
		"?OTR|000000ff|0,1,2,?OTR:AAAA,"sv, "?OTR|100|0,1,65,?OTR:AAAA,"sv })
	{
		assert (alice.Process (Start, "bob", { }).ok);
		Refused (alice.Process (Decrypt, "bob", frame));
		assert (alice.Fingerprint ("bob").empty ());
	}
	assert (alice.Process (Start, "bob", { }).ok);
	Refused (alice.Process (Decrypt, "bob", "?OTR:" + std::string (MaxFrame, 'A') + "."));

	const auto reversed = Commit (alice, bob);
	const auto repeat = bob.Process (Decrypt, "alice", "?OTRv3?");
	assert (repeat.ok && repeat.frames.empty () && !repeat.plaintext);
	Refused (alice.Process (Decrypt, "bob", reversed.frames.back ()));
	bob.Forget ("alice");
	const auto duplicate = Commit (alice, bob);
	assert (alice.Process (Decrypt, "bob", duplicate.frames.front ()).ok);
	Refused (alice.Process (Decrypt, "bob", duplicate.frames.front ()));
	bob.Forget ("alice");

	// No final fragment can complete an interrupted chain. A new
	// query also interrupts the old chain, even during negotiation.
	for (const bool query : { false, true })
	{
		const auto interrupted = Commit (alice, bob);
		assert (alice.Process (Decrypt, "bob", interrupted.frames.front ()).ok);
		if (query) assert (alice.Process (Decrypt, "bob", "?OTRv3?").ok);
		else alice.DiscardPartial ("bob");
		Refused (alice.Process (Decrypt, "bob", interrupted.frames.at (1)));
		bob.Forget ("alice");
	}

	// All envelopes agree, but their sender differs from the body.
	auto mismatched = Commit (alice, bob);
	for (auto & frame : mismatched.frames)
	{
		assert (frame.starts_with ("?OTR|"));
		frame[5] = frame[5] == 'a' ? 'b' : 'a';
		const auto result = alice.Process (Decrypt, "bob", frame);
		if (&frame == &mismatched.frames.back ()) Refused (result);
		else assert (result.ok && result.frames.empty () && !result.plaintext);
	}
	bob.Forget ("alice");
	const auto abandoned = Commit (alice, bob);
	assert (alice.Process (Decrypt, "bob", abandoned.frames.front ()).ok);
	assert (alice.Process (End, "bob", { }).ok);
	Refused (alice.Process (Decrypt, "bob", abandoned.frames.back ()));
	bob.Reset ();
}

void Exchange (OtrProvider & alice, OtrProvider & bob)
{
	Connect (alice, bob);
	assert (alice.State ("bob") == Security::Unverified && bob.State ("alice") == Security::Unverified);
	Refused (alice.Process (Verify, "bob", alice.LocalFingerprint ()));
	Refused (alice.Process (Verify, "bob", "bob"));
	assert (alice.State ("bob") == Security::Unverified);
	assert (alice.Process (Verify, "bob", bob.LocalFingerprint ()).ok);
	assert (alice.State ("bob") == Security::Verified);
	assert (alice.Process (Start, "other", { }).ok);
	alice.Forget ("other");
	alice.Poll ();
	assert (alice.State ("bob") == Security::Verified);
	const std::string text = "fixture text " + std::string (MaxLine - 13, 'a');
	const auto encrypted = alice.Process (Encrypt, "bob", text);
	assert (encrypted.frames.size () > 1);
	assert (Deliver (bob, "alice", encrypted).plaintext == text);
	const auto reply = bob.Process (Encrypt, "alice", "fixture text, reply");
	assert (Deliver (alice, "bob", reply).plaintext == "fixture text, reply");
	const auto close = alice.Process (End, "bob", { });
	assert (alice.State ("bob") == Security::Finished);
	assert (!Deliver (bob, "alice", close).plaintext && bob.State ("alice") == Security::Finished);
	Refused (alice.Process (Encrypt, "bob", "fixture text"));
	Refused (bob.Process (Encrypt, "alice", "fixture text"));

	Connect (alice, bob);
	assert (alice.State ("bob") == Security::Verified);
	const auto stale = alice.Process (Encrypt, "bob", text);
	assert (stale.ok && stale.frames.size () > 1);
	assert (bob.Process (Decrypt, "alice", stale.frames.front ()).ok);
	alice.Reset ();
	bob.Reset ();
	assert (bob.Fingerprint ("alice").empty () && alice.Fingerprint ("bob").empty ());
	Refused (bob.Process (Decrypt, "alice", stale.frames.back ()));
}

void Alias (OtrProvider & alice, OtrProvider & bob, OtrProvider & replacement)
{
	auto handshake = [&] (OtrProvider & peer, std::string_view alias)
	{
		const auto query = alice.Process (Start, alias, { });
		const auto commit = Deliver (peer, "alice", query);
		const auto key = Deliver (alice, alias, commit);
		const auto reveal = Deliver (peer, "alice", key);
		return Deliver (alice, alias, reveal);
	};
	const auto signature = handshake (bob, "bob[");
	assert (!Deliver (bob, "alice", signature).plaintext);
	assert (alice.Process (Verify, "bob[", bob.LocalFingerprint ()).ok);
	alice.Reset ();
	bob.Reset ();
	assert (alice.State ("bob{") == Security::Finished);
	const auto withheld = handshake (replacement, "bob{");
	assert (withheld.frames.empty () && alice.State ("bob{") == Security::Changed);
	Refused (alice.Process (Encrypt, "bob{", "fixture text"));
	alice.Reset ();
	replacement.Reset ();
}

void Smp (OtrProvider & alice, OtrProvider & bob)
{
	Connect (alice, bob);
	assert (alice.State ("bob") == Security::Unverified && bob.State ("alice") == Security::Unverified);
	Refused (alice.Process (SmpOp, "bob", ""));
	Refused (alice.Process (SmpOp, "bob", std::string (Session::MaxSmpSecret + 1, 'a')));
	Refused (alice.Process (SmpOp, "#room", "fixture secret"));
	assert (alice.Smp ("bob").state == SmpState::Idle && bob.Smp ("alice").state == SmpState::Idle);

	const auto first = alice.Process (SmpOp, "bob", "fixture secret");
	assert (first.ok && !first.frames.empty () && !first.plaintext);
	assert (alice.Smp ("bob").state == SmpState::InProgress);
	assert (!alice.Process (SmpOp, "bob", "second secret").ok);
	const auto ask = Deliver (bob, "alice", first);
	assert (ask.frames.empty () && !ask.plaintext);
	assert (bob.Smp ("alice").state == SmpState::Requested && !bob.Smp ("alice").question);
	const auto wrong = bob.Process (SmpOp, "alice", "wrong secret");
	assert (wrong.ok && !wrong.frames.empty () && !wrong.plaintext);
	assert (bob.Smp ("alice").state == SmpState::InProgress);
	const auto wrong3 = Deliver (alice, "bob", wrong);
	assert (!wrong3.frames.empty () && !wrong3.plaintext);
	assert (alice.Smp ("bob").state == SmpState::InProgress);
	const auto wrong4 = Deliver (bob, "alice", wrong3);
	assert (!wrong4.frames.empty () && !wrong4.plaintext);
	assert (bob.Smp ("alice").state == SmpState::Failed);
	const auto failed = Deliver (alice, "bob", wrong4);
	assert (failed.frames.empty () && !failed.plaintext);
	assert (alice.Smp ("bob").state == SmpState::Failed && bob.Smp ("alice").state == SmpState::Failed);
	assert (alice.State ("bob") == Security::Unverified && bob.State ("alice") == Security::Unverified);

	const auto retry = alice.Process (SmpOp, "bob", "fixture secret");
	assert (retry.ok && !retry.frames.empty () && !retry.plaintext);
	const auto ask2 = Deliver (bob, "alice", retry);
	assert (ask2.frames.empty () && bob.Smp ("alice").state == SmpState::Requested);
	const auto reply = bob.Process (SmpOp, "alice", "fixture secret");
	assert (reply.ok && !reply.frames.empty () && !reply.plaintext);
	const auto step3 = Deliver (alice, "bob", reply);
	assert (!step3.frames.empty () && !step3.plaintext);
	assert (alice.Smp ("bob").state == SmpState::InProgress);
	const auto step4 = Deliver (bob, "alice", step3);
	assert (!step4.frames.empty () && !step4.plaintext);
	assert (bob.Smp ("alice").state == SmpState::Idle && bob.State ("alice") == Security::Verified);
	const auto done = Deliver (alice, "bob", step4);
	assert (done.frames.empty () && !done.plaintext);
	assert (alice.Smp ("bob").state == SmpState::Idle && alice.State ("bob") == Security::Verified);
	assert (alice.Fingerprint ("bob") == bob.LocalFingerprint ());
	assert (bob.Fingerprint ("alice") == alice.LocalFingerprint ());
	assert (Deliver (bob, "alice", alice.Process (Encrypt, "bob", "fixture after smp")).plaintext == "fixture after smp");

	assert (alice.Process (Untrust, "bob", { }).ok && alice.State ("bob") == Security::Unverified);
	assert (bob.Process (Untrust, "alice", { }).ok && bob.State ("alice") == Security::Unverified);
	const auto abort1 = alice.Process (SmpOp, "bob", "fixture abort");
	assert (abort1.ok && !abort1.frames.empty ());
	const auto abortAsk = Deliver (bob, "alice", abort1);
	assert (abortAsk.frames.empty () && bob.Smp ("alice").state == SmpState::Requested);
	const auto aborted = alice.Process (AbortSmp, "bob", { });
	assert (aborted.ok && !aborted.frames.empty () && !aborted.plaintext);
	assert (alice.Smp ("bob").state == SmpState::Idle);
	const auto endAbort = Deliver (bob, "alice", aborted);
	assert (endAbort.frames.empty () && bob.Smp ("alice").state == SmpState::Idle);
	assert (alice.State ("bob") == Security::Unverified && bob.State ("alice") == Security::Unverified);
}

void SmpTimeout (OtrProvider & alice, OtrProvider & bob)
{
	assert (alice.State ("bob") == Security::Unverified && bob.State ("alice") == Security::Unverified);
	const auto first = alice.Process (SmpOp, "bob", "fixture timeout one");
	assert (first.ok && !first.frames.empty ());
	const auto ask = Deliver (bob, "alice", first);
	assert (ask.frames.empty () && bob.Smp ("alice").state == SmpState::Requested);

	SetOtrTestClockOffset (std::chrono::seconds (121));
	const auto encrypted = alice.Process (Encrypt, "bob", "fixture after timeout");
	SetOtrTestClockOffset (std::chrono::seconds (0));
	assert (encrypted.ok && encrypted.frames.size () > 1 && !encrypted.plaintext);
	assert (alice.Smp ("bob").state == SmpState::Failed);
	const auto delivered = Deliver (bob, "alice", encrypted);
	assert (delivered.frames.empty () && delivered.plaintext == "fixture after timeout");
	assert (bob.Smp ("alice").state == SmpState::Idle);

	const auto second = alice.Process (SmpOp, "bob", "fixture timeout two");
	assert (second.ok && !second.frames.empty ());
	const auto ask2 = Deliver (bob, "alice", second);
	assert (ask2.frames.empty () && bob.Smp ("alice").state == SmpState::Requested);
	const auto reply = bob.Process (Encrypt, "alice", "fixture decrypt");
	assert (reply.ok && !reply.frames.empty () && !reply.plaintext);
	assert (bob.Smp ("alice").state == SmpState::Requested);

	SetOtrTestClockOffset (std::chrono::seconds (121));
	PrivateResult decrypted;
	decrypted.ok = true;
	for (const auto & frame : reply.frames)
	{
		auto part = alice.Process (Decrypt, "bob", frame);
		assert (part.ok && (!part.plaintext || !decrypted.plaintext));
		if (part.plaintext) decrypted.plaintext = std::move (*part.plaintext);
		decrypted.frames.insert (decrypted.frames.end (), part.frames.begin (), part.frames.end ());
	}
	SetOtrTestClockOffset (std::chrono::seconds (0));
	assert (decrypted.ok && !decrypted.frames.empty () && decrypted.plaintext == "fixture decrypt");
	assert (alice.Smp ("bob").state == SmpState::Failed);
	for (const auto & frame : decrypted.frames)
	{
		CheckFrame (frame);
		const auto aborted = bob.Process (Decrypt, "alice", frame);
		assert (aborted.ok && aborted.frames.empty () && !aborted.plaintext);
	}
	assert (bob.Smp ("alice").state == SmpState::Idle);

	// A fresh OTR start must not discard the timeout abort queued by Poll
	// while retiring the previous conversation.
	const auto third = alice.Process (SmpOp, "bob", "fixture timeout three");
	assert (third.ok && !third.frames.empty ());
	const auto ask3 = Deliver (bob, "alice", third);
	assert (ask3.frames.empty () && bob.Smp ("alice").state == SmpState::Requested);
	SetOtrTestClockOffset (std::chrono::seconds (121));
	alice.Poll ();
	assert (alice.Smp ("bob").state == SmpState::Failed);
	const auto restarted = alice.Process (Start, "bob", { });
	SetOtrTestClockOffset (std::chrono::seconds (0));
	assert (restarted.ok && restarted.frames.size () > 1 && restarted.frames.back () == "?OTRv3?");
	assert (alice.Smp ("bob").state == SmpState::Idle);
	for (size_t i = 0; i + 1 < restarted.frames.size (); ++i)
	{
		CheckFrame (restarted.frames[i]);
		const auto abortedStart = bob.Process (Decrypt, "alice", restarted.frames[i]);
		assert (abortedStart.ok && abortedStart.frames.empty () && !abortedStart.plaintext);
	}
	assert (bob.Smp ("alice").state == SmpState::Idle);
}

void Register (Session & session)
{
	assert (session.Command ("/connect"));
	session.Opened (Session::Clock::now ());
	for (int line = 0; line < 3; ++line)
	{
		const auto size = session.Pending ().size ();
		assert (size);
		session.Consume (size);
	}
	assert (session.Feed (":srv 001 " + session.Nick () + " :Welcome\r\n", Session::Clock::now ()));
	assert (session.State () == Phase::Online && session.Pending ().empty ());
	session.Tick (Session::Clock::now ());
}

void Relay (Session & from, Session & to)
{
	assert (!from.Pending ().empty ());
	const auto prefix = "PRIVMSG " + to.Nick () + " :";
	while (!from.Pending ().empty ())
	{
		const std::string line (from.Pending ());
		assert (line.starts_with (prefix) && line.ends_with ("\r\n"));
		CheckFrame (std::string_view (line).substr (prefix.size (), line.size () - prefix.size () - 2));
		from.Consume (line.size ());
		assert (to.Feed (":" + from.Nick () + "!guest@chat.test.i2p " + line, Session::Clock::now ()));
	}
}

void SessionPolicy (OtrProvider & alice, OtrProvider & bob)
{
	Session a (Alice, &alice), b (Bob, &bob);
	Register (a);
	Register (b);
	assert (a.Command ("/query Bob") && b.Command ("/query Alice"));
	assert (b.Command ("/otr start Alice"));
	Relay (b, a);
	Relay (a, b);
	Relay (b, a);
	Relay (a, b);
	Relay (b, a);
	assert (a.Protection ("Bob") == Security::Unverified);
	assert (!a.Command ("fixture text") && a.Pending ().empty ());
	a.Clear ();
	assert (b.Command ("fixture text"));
	Relay (b, a);
	for (const auto & event : a.Events ()) assert (event.kind != Kind::Message);
	assert (!a.Command ("/otr verify Bob " + alice.LocalFingerprint ()));
	assert (a.Command ("/otr verify Bob " + bob.LocalFingerprint ()));
	assert (a.Protection ("Bob") == Security::Verified);
	assert (b.Command ("fixture text, verified"));
	Relay (b, a);
	assert (!a.Events ().empty () && a.Events ().back ().secure && a.Events ().back ().text == "fixture text, verified");
	assert (a.Command ("fixture text, outgoing"));
	Relay (a, b);
	assert (!b.Events ().empty () && b.Events ().back ().secure && b.Events ().back ().text == "fixture text, outgoing");
	assert (a.Command ("/otr stop Bob"));
	Relay (a, b);
	assert (a.Command ("/otr policy plain") && !a.Command ("fixture text") && a.Pending ().empty ());
}

void Replacement (OtrProvider & alice, OtrProvider & replacement, std::string_view old)
{
	const auto withheld = Signature (alice, replacement);
	assert (withheld.frames.empty () && !withheld.plaintext && alice.State ("bob") == Security::Changed);
	Refused (alice.Process (Encrypt, "bob", "fixture text"));
	Refused (alice.Process (Verify, "bob", old));
	Refused (alice.Process (Untrust, "bob", { }));
	const auto repeat = alice.Process (Decrypt, "bob", "?OTRv3?");
	assert (repeat.ok && repeat.frames.empty () && !repeat.plaintext);
	assert (alice.State ("bob") == Security::Changed);
	assert (replacement.State ("alice") == Security::Negotiating);
	const auto released = alice.Process (Verify, "bob", replacement.LocalFingerprint ());
	assert (!Deliver (replacement, "alice", released).plaintext);
	assert (alice.State ("bob") == Security::Verified && replacement.State ("alice") == Security::Unverified);
	assert (Deliver (alice, "bob", replacement.Process (Encrypt, "alice", "fixture text")).plaintext == "fixture text");
}

void UnsafeStorage (const fs::path & root, const fs::path & profile)
{
	const auto key = profile / "identity.key", trust = profile / "verified";
	assert ((fs::status (profile).permissions () & fs::perms::mask) == fs::perms::owner_all);
	for (const auto & file : { key, trust })
	{
		const auto mode = fs::perms::owner_read | fs::perms::owner_write;
		assert ((fs::status (file).permissions () & fs::perms::mask) == mode);
		fs::permissions (file, mode | fs::perms::group_read);
		assert (!OpenOtr (Alice, 0, profile));
		fs::permissions (file, mode);
		fs::create_hard_link (file, root / "extra");
		assert (!OpenOtr (Alice, 0, profile));
		assert (fs::remove (root / "extra"));
		fs::rename (file, root / "moved");
		fs::create_symlink (root / "moved", file);
		assert (!OpenOtr (Alice, 0, profile));
		assert (fs::remove (file));
		assert (!::mkfifo (file.c_str (), 0600));
		assert (!OpenOtr (Alice, 0, profile));
		assert (fs::remove (file));
		fs::rename (root / "moved", file);
	}
	fs::create_directory_symlink (profile, root / "link");
	assert (!OpenOtr (Alice, 0, root / "link"));
	assert (!OpenOtr (Alice, 0, root / "link" / "new", Create));
	assert (!OpenOtr (Alice, 0, profile / ".." / "new", Create));
	fs::permissions (profile, fs::perms::group_exec, fs::perm_options::add);
	assert (!OpenOtr (Alice, 0, profile));
	fs::permissions (profile, fs::perms::owner_all);
	assert (OpenOtr (Alice, 0, profile));
	fs::resize_file (trust, fs::file_size (trust) - 1);
	assert (!OpenOtr (Alice, 0, profile));
	fs::resize_file (trust, 16 * 1024 + 1);
	assert (!OpenOtr (Alice, 0, profile));
	assert (fs::remove (trust));
	assert (!OpenOtr (Alice, 0, profile));
}
}

int main ()
{
	// No sockets, router, external accounts, fixed paths or key files
	// from the host. Destroy all providers before deleting the tree.
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto a = root / "alice", b = root / "bob", other = root / "replacement";
	assert (!OpenOtr (Alice, 0, a) && !fs::exists (a));
	assert (!OpenOtr (Alice, 0, { }, Create));
	auto alice = OpenOtr (Alice, 0, a, Create);
	auto bob = OpenOtr (Bob, 0, b, Create);
	assert (alice && bob && !OpenOtr (Alice, 0, a));
	const auto local = alice->LocalFingerprint (), first = bob->LocalFingerprint ();
	assert (local.size () == 44 && first.size () == 44 && local != first);
	InvalidFrames (*alice, *bob);
	Exchange (*alice, *bob);
	alice.reset ();
	assert (!OpenOtr (Alice, 0, a, Create));
	assert (!OpenOtr (Bob, 0, a) && !OpenOtr (Alice, 1, a));
	auto changed = Alice;
	changed.destination = "other.test.i2p";
	assert (!OpenOtr (changed, 0, a));
	changed = Alice;
	++changed.port;
	alice = OpenOtr (changed, 0, a);
	assert (alice && alice->LocalFingerprint () == local && alice->State ("bob") == Security::Finished);
	Connect (*alice, *bob);
	assert (alice->State ("bob") == Security::Verified);
	assert (alice->Process (Untrust, "bob", { }).ok && alice->State ("bob") == Security::Unverified);
	Smp (*alice, *bob);
	SmpTimeout (*alice, *bob);
	alice.reset ();
	alice = OpenOtr (Alice, 0, a);
	assert (alice);
	SessionPolicy (*alice, *bob);

	auto replacement = OpenOtr (Bob, 0, other, Create);
	assert (replacement && replacement->LocalFingerprint () != first);
	Alias (*alice, *bob, *replacement);
	Replacement (*alice, *replacement, first);
	alice.reset ();
	alice = OpenOtr (Alice, 0, a);
	assert (alice);
	Connect (*alice, *replacement);
	assert (alice->State ("bob") == Security::Verified);

	// A conflicting staging entry must not be followed or removed.
	fs::create_symlink (a / "identity.key", a / ".pending");
	Refused (alice->Process (Untrust, "bob", { }));
	assert (alice->State ("bob") == Security::Failed);
	Refused (alice->Process (Encrypt, "bob", "fixture text"));
	assert (fs::is_symlink (a / ".pending") && fs::remove (a / ".pending"));
	alice.reset ();
	alice = OpenOtr (Alice, 0, a);
	assert (alice && alice->LocalFingerprint () == local);
	Connect (*alice, *replacement);
	assert (alice->State ("bob") == Security::Verified);
	alice.reset ();
	UnsafeStorage (root, a);
}
