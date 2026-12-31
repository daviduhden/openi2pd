/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: mail workspace, private file and input tests.
 */

#include "mail/AppWorker.h"
#include "mail/AppWorkspace.h"
#include "mail/StoreAttachments.h"
#include "mail/StoreDrafts.h"
#include "mail/UiInput.h"
#include "TemporaryDirectory.h"
#include <array>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <future>
#include <initializer_list>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <type_traits>
#include <unistd.h>
#include <utility>
#include <vector>

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::workspace;
using Result = Editor::Result;

template <class Operation> bool Refused (Reason reason, Operation operation)
{
	try { operation (); }
	catch (const Failure & failure) { return failure.reason == reason; }
	return false;
}

auto Parse (std::initializer_list<std::string_view> args)
{
	return Options::Parse ({ args.begin (), args.size () });
}

void OptionsAndFiles ()
{
	const auto defaults = Parse ({ });
	assert (defaults && !defaults->external && defaults->socket.empty () && defaults->directory.empty ());
	assert (defaults->profile == Profile::Default);
	assert (defaults->openpgp.empty () && defaults->drafts.empty ());
#if defined(I2PD_HAVE_OPENPGP)
	assert (Parse ({ "--openpgp", "/private/keys", "--attachments", "/private/keys-files" }));
	assert (Parse ({ "--openpgp", "/private/keys", "--attachments", "/private/files", "--drafts", "/private/drafts",
		"--socket", "/private/socket", "--imap", "mail.example.i2p", "--lang", "es", "--keymap", "emacs" }));
#else
	assert (!Parse ({ "--openpgp", "/private/keys" }));
#endif
	assert (!Parse ({ "--openpgp", "/private/keys", "--attachments", "/private/keys" }));
	assert (!Parse ({ "--openpgp", "/private/keys", "--attachments", "/private/keys/a" }));
	assert (!Parse ({ "--attachments", "/private/keys", "--openpgp", "/private/keys/a" }));
	assert (!Parse ({ "--openpgp", "/private/keys", "--openpgp", "/private/other" }));
	assert (!Parse ({ "--openpgp", "/private/../home" }));
	assert (!Parse ({ "--openpgp", "/keys", "--drafts", "/keys" }));
	assert (!Parse ({ "--drafts", "/keys/drafts", "--openpgp", "/keys" }));
	assert (!Parse ({ "--openpgp", "/drafts/keys", "--drafts", "/drafts" }));
	assert (!Parse ({ "--attachments", "/files", "--drafts", "/files" }));
	assert (!Parse ({ "--attachments", "/files", "--drafts", "/files/drafts" }));
	assert (!Parse ({ "--drafts", "/files", "--attachments", "/files/attachments" }));
	const auto socketOverlap = [&] (std::string_view directory)
	{
		assert (!Parse ({ "--socket", "/private/files/socket", directory, "/private/files" }));
		assert (!Parse ({ directory, "/private/files", "--socket", "/private/files/socket" }));
		assert (!Parse ({ "--socket", "/private/files", directory, "/private/files/socket" }));
	};
	socketOverlap ("--attachments");
	socketOverlap ("--drafts");
#if defined(I2PD_HAVE_OPENPGP)
	socketOverlap ("--openpgp");
#endif
	assert (!Parse ({ "--drafts", "/one", "--drafts", "/two" }));
	assert (!Parse ({ "--drafts", "relative" }));
	assert (!Parse ({ "--drafts" }));
	const auto drafts = Parse ({ "--drafts", "/private/drafts", "--attachments", "/private/drafts-files" });
	assert (drafts && drafts->drafts == "/private/drafts" && drafts->directory == "/private/drafts-files");
	const auto local = Parse ({ "--socket", "/private/socket", "--keymap", "vi", "--lang", "zh-Hans",
		"--attachments", "/private/files" });
	assert (local && !local->external && local->profile == Profile::Vi && local->language == "zh-Hans");
	assert (local->directory == "/private/files" && local->socket == "/private/socket");
	const auto external = Parse ({ "--keymap", "emacs", "--trust-external-tunnel" });
	assert (external && external->external && external->socket.empty () && external->profile == Profile::Emacs);
	assert (!Parse ({ "--trust-external-tunnel", "--socket", "/x" }));
	assert (!Parse ({ "--socket", "/x", "--trust-external-tunnel" }));
	assert (!Parse ({ "--trust-external-tunnel", "--trust-external-tunnel" }));
	assert (!Parse ({ "--socket", "relative" }));
	assert (!Parse ({ "--socket", "/x", "--socket", "/y" }));
	assert (!Parse ({ "--attachments", "/" }));
	assert (!Parse ({ "--attachments", "relative" }));
	for (const auto * bad : { "/a/..", "/a/./b", "/tmp/../x", "/tmp//x", "/tmp/x/.", "/tmp/x/" })
	{
		assert (!Parse ({ "--attachments", bad }));
		assert (!Parse ({ "--drafts", bad }));
	}
	assert (!Parse ({ "--attachments", "/x\npath" }));
	assert (!Parse ({ "--attachments", "/x", "--attachments", "/x" }));
	assert (!Parse ({ "--keymap", "emacs", "--keymap", "default" }));
	assert (!Parse ({ "--keymap", "unknown" }));
	assert (!Parse ({ "--keymap" }));
	assert (!Parse ({ "--lang", "--trust-external-tunnel" }));
	assert (!Parse ({ "--host", "example.invalid" }));
	assert (!Parse ({ "--password", "x" }));
	assert (!Parse ({ "--help", "--password", "x" }));
	assert (LocalName ("test-0_1.bin") && LocalName (std::string (MaxFilename, 'a')));
	assert (!LocalName (std::string (MaxFilename + 1, 'a')));
	for (auto bad : { "", ".", "..", ".profile", "../x", "/x", "a/b", "a\\b", "x:", "x\n", "a b", "a." })
		assert (!LocalName (bad));
	assert (!LocalName (std::string_view ("x\0y", 3)));
	struct stat info { };
	info.st_mode = S_IFDIR | 0700;
	info.st_uid = 10;
	assert (AttachmentPolicy::Owned (info, 10) && !AttachmentPolicy::Owned (info, 11));
	info.st_mode |= 0010;
	assert (!AttachmentPolicy::Owned (info, 10));
	info.st_mode = S_IFREG | 0600;
	info.st_nlink = 1;
	assert (AttachmentPolicy::Private (info, 10, true) && !AttachmentPolicy::Private (info, 11, false));
	auto changed = info;
	assert (AttachmentPolicy::Unchanged (info, changed));
#if defined(__APPLE__)
	++changed.st_ctimespec.tv_nsec;
#else
	++changed.st_ctim.tv_nsec;
#endif
	assert (!AttachmentPolicy::Unchanged (info, changed));
	changed = info;
	++changed.st_ino;
	assert (!AttachmentPolicy::Same (info, changed));
	changed = info;
	++changed.st_nlink;
	assert (!AttachmentPolicy::Private (changed, 10, false) && !AttachmentPolicy::Unchanged (info, changed));
	info.st_mode = S_IFREG | 0400;
	assert (AttachmentPolicy::Private (info, 10, false) && !AttachmentPolicy::Private (info, 10, true));
	info.st_mode = S_IFREG | 0644;
	assert (!AttachmentPolicy::Private (info, 10, false));
	info.st_mode = S_IFLNK | 0600;
	assert (!AttachmentPolicy::Private (info, 10, false));
	Outgoing mail;
	assert (AttachmentRoom (mail) == MaxOutgoingBytes);
	mail.attachments.push_back ({ "first", std::string (MaxOutgoingBytes, 'x') });
	assert (!AttachmentRoom (mail));
	mail.attachments.push_back ({ "second", "x" });
	assert (Refused (Reason::TooLarge, [&] { (void)AttachmentRoom (mail); }));
	mail.attachments.assign (MaxEnclosures, Enclosure { "file", "" });
	assert (Refused (Reason::TooLarge, [&] { (void)AttachmentRoom (mail); }));
}

// Exercise the real Unix adapter in a disposable private directory.
// No account storage, network connection or application data is used.
void AttachmentExchange ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto path = temporary.Path ().string ();
	const PrivateDirectory root (path);
	const auto input = path + "/source.bin";
	const auto output = path + "/chosen.bin";
	const auto link = path + "/alias";
	const auto stage = path + "/.openi2pd-mail.part";
	const std::string bytes ("\0\r\n.\xff", 5);
	assert (AttachmentStore::Export (root, "source.bin", bytes, { }));
	struct stat info { };
	assert (!::lstat (input.c_str (), &info) && AttachmentPolicy::Private (info, ::geteuid (), true));
	assert (Refused (Reason::TooLarge, [&] { (void)AttachmentStore::Import (root, "source.bin", 4, { }); }));
	Outgoing draft;
	draft.to = "recipient";
	draft.subject = "test";
	draft.body = "body";
	draft.attachments.push_back (AttachmentStore::Import (root, "source.bin", bytes.size (), { }));
	const auto message = Message::Parse (Draft ("sender", draft));
	assert (message && message->attachments.size () == 1);
	const auto & item = message->attachments.front ();
	assert (item.data == bytes && item.filename == "source.bin");
	assert (AttachmentStore::Export (root, "chosen.bin", item.data, { }));
	assert (!::lstat (output.c_str (), &info) && AttachmentPolicy::Private (info, ::geteuid (), true));
	assert (Refused (Reason::Protocol, [&] { AttachmentStore::Export (root, "chosen.bin", "other", { }); }));
	assert (AttachmentStore::Import (root, "chosen.bin", MaxOutgoingBytes, { }).data == bytes);
	assert (::lstat (stage.c_str (), &info) < 0 && errno == ENOENT);

	assert (!::link (input.c_str (), link.c_str ()));
	assert (Refused (Reason::Protocol, [&] { (void)AttachmentStore::Import (root, "source.bin", 5, { }); }));
	assert (!::unlink (link.c_str ()));
	assert (!::symlink ("source.bin", link.c_str ()));
	assert (Refused (Reason::Protocol, [&] { (void)AttachmentStore::Import (root, "alias", 5, { }); }));
	assert (Refused (Reason::Protocol, [&] { AttachmentStore::Export (root, "alias", "other", { }); }));
	assert (!::lstat (link.c_str (), &info) && S_ISLNK (info.st_mode));
	assert (!::unlink (link.c_str ()));
	assert (!::symlink (".", link.c_str ()));
	assert (Refused (Reason::Protocol, [&] { (void)PrivateDirectory (link); }));
	assert (!::unlink (link.c_str ()));
	assert (!::symlink ("source.bin", stage.c_str ()));
	assert (Refused (Reason::Protocol, [&] { AttachmentStore::Export (root, "next", "other", { }); }));
	assert (!::lstat (stage.c_str (), &info) && S_ISLNK (info.st_mode));
	assert (!::unlink (stage.c_str ()));
	assert (AttachmentStore::Import (root, "source.bin", 5, { }).data == bytes);

	// The same owner spans the worker and initial armor check.
	// A rejected candidate never becomes an outgoing attachment.
	using Candidate = MailContent<Enclosure>;
	static_assert (!std::is_copy_constructible_v<Candidate> && !std::is_move_constructible_v<Candidate>);
	assert (AttachmentStore::Export (root, "invalid.asc", "-----BEGIN PGP PRIVATE KEY BLOCK-----\n", { }));
	for (const auto * name : { "invalid.asc", "source.bin" })
	{
		Worker<std::unique_ptr<Candidate>> read ([&root, name] (std::stop_token stop)
		{
			return std::make_unique<Candidate> ([&]
				{ return AttachmentStore::Import (root, name, pgp::MaxKeyBytes, stop); });
		});
		auto file = read.Take ();
		assert (file && !pgp::PublicArmor (file->value.data));
		assert (draft.attachments.size () == 1);
	}

	std::stop_source canceled;
	canceled.request_stop ();
	assert (Refused (Reason::Protocol, [&]
		{ AttachmentStore::Export (root, "next", "other", canceled.get_token ()); }));
	assert (::lstat ((path + "/next").c_str (), &info) < 0 && errno == ENOENT);
	assert (::lstat (stage.c_str (), &info) < 0 && errno == ENOENT);
}

// All replacements below have the same owner and permissions.
// A path check alone would let the two roles exchange their files.
void PrivateRoots ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto base = temporary.Path ().string ();
	const auto copies = base + "/copies", files = base + "/files", keys = base + "/keys";
	const auto spare = base + "/spare";
	for (const auto & path : { copies, files, keys }) assert (!::mkdir (path.c_str (), 0700));
	const PrivateDirectory drafts (copies), attachments (files);
	const auto home = PrivateDirectory::CheckRoots (drafts, attachments, keys);
	assert (home && drafts.Get () != attachments.Get ());
	for (int fd : { drafts.Get (), attachments.Get () })
	{
		const int flags = ::fcntl (fd, F_GETFD);
		assert (flags >= 0 && (flags & FD_CLOEXEC));
	}
	PrivateDirectory disabled;
	assert (Refused (Reason::Protocol, [&] { (void)disabled.Current ({ }); }));
	std::stop_source canceled;
	canceled.request_stop ();
	assert (Refused (Reason::Protocol, [&] { disabled.Open (files, canceled.get_token ()); }));
	assert (disabled.Get () == -1);

	Letter draft (Outgoing { });
	assert (SavedDraft::Save (drafts, "copy", "Me", draft, { }));
	assert (AttachmentStore::Export (attachments, "copy", "bytes", { }));
	const auto swap = [&]
	{
		assert (!::rename (copies.c_str (), spare.c_str ()));
		assert (!::rename (files.c_str (), copies.c_str ()));
		assert (!::rename (spare.c_str (), files.c_str ()));
	};
	swap ();
	assert (Refused (Reason::Protocol, [&] { (void)SavedDraft::Open (drafts, "copy", "Me", { }); }));
	assert (Refused (Reason::Protocol, [&] { (void)SavedDraft::Save (drafts, "new", "Me", draft, { }); }));
	assert (Refused (Reason::Protocol, [&] { (void)AttachmentStore::Import (attachments, "copy", 128, { }); }));
	assert (Refused (Reason::Protocol, [&] { (void)AttachmentStore::Export (attachments, "new", "x", { }); }));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots (drafts, attachments, copies); }));
	swap ();
	assert (SavedDraft::Open (drafts, "copy", "Me", { }));
	assert (AttachmentStore::Import (attachments, "copy", 128, { }).data == "bytes");
	assert (!::fchmod (drafts.Get (), 0500));
	assert (Refused (Reason::Protocol, [&] { (void)SavedDraft::Open (drafts, "copy", "Me", { }); }));
	assert (!::fchmod (drafts.Get (), 0700));
	assert (!::rename (keys.c_str (), spare.c_str ()));
	assert (!::mkdir (keys.c_str (), 0700));
	assert (PrivateDirectory::CheckRoots (drafts, attachments, keys) != home);
}

// Fixed version 1 records also exercise the parser independently
// of the writer. No malformed record may contribute partial fields.
void DraftRecords ()
{
	static_assert (!std::is_copy_constructible_v<SavedDraft> && !std::is_move_constructible_v<SavedDraft>);
	const std::string prefix = "openi2pd-draft 1\n2:Me";
	const auto empty = prefix + "0:0:0:0:0:";
	SavedDraft blank ("Me", empty);
	assert (blank.Preview ().to.empty () && blank.Preview ().body.empty ());
	Maildrop box ("Me");
	for (size_t i = 0; i < MaxDrafts; ++i) box.Create ();
	assert (Refused (Reason::TooLarge, [&] { blank.Restore (box); }));
	assert (box.drafts.size () == MaxDrafts && !box.drafts.front ().uncertain);
	box.Discard (0);
	assert (blank.Restore (box) == MaxDrafts - 1 && box.drafts.back ().uncertain);
	assert (Refused (Reason::InvalidInput, [&] { blank.Restore (box); }));

	const auto invalid = [] (std::string_view input, Reason reason = Reason::InvalidInput)
	{
		assert (Refused (reason, [&] { (void)SavedDraft ("Me", input); }));
	};
	invalid ("openi2pd-draft 2\n2:Me0:0:0:0:0:");
	invalid ("openi2pd-draft 1\n02:Me0:0:0:0:0:");
	invalid (empty + "0:");
	invalid (empty + empty);
	invalid (prefix + "1:x1:X0:0:0:");
	invalid (prefix + "3:x@y0:0:0:0:");
	invalid (prefix + "0:0:1:\x1b" "0:0:");
	invalid (prefix + "0:0:1:\xff" "0:0:");
	invalid (prefix + "0:0:3:\xe2\x81\xa5" "0:0:");
	invalid (prefix + "0:0:2:\xcc\x81" "0:0:");
	invalid (prefix + "0:0:0:5:x\n\xcc\x81\n0:");
	const SavedDraft combining ("Me", prefix + "0:0:3:a\xcc\x81" "4:e\xcc\x81\n0:");
	assert (combining.Preview ().subject == "a\xcc\x81" && combining.Preview ().body == "e\xcc\x81\n");
	invalid (prefix + "0:0:0:2:x\r0:");
	invalid (prefix + "0:0:0:2:xx0:");
	invalid (prefix + "0:0:0:0:1:3:../0:");
	invalid (prefix + "0:0:0:0:1:1:x0:extra");
	invalid (prefix + "0:0:0:0:-1:");
	invalid (prefix + "0:0:0:0:0000000:");
	invalid (prefix + "2561:", Reason::TooLarge);
	invalid (prefix + "0:2561:", Reason::TooLarge);
	invalid (prefix + "0:0:513:", Reason::TooLarge);
	invalid (prefix + "0:0:0:16385:", Reason::TooLarge);
	invalid (prefix + "0:0:0:4098:" + std::string (4097, 'x') + "\n0:", Reason::TooLarge);
	invalid (prefix + "0:0:0:0:31:", Reason::TooLarge);
	invalid (prefix + "0:0:0:0:1:129:", Reason::TooLarge);
	invalid (prefix + "0:0:0:0:2:1:x1:y1:z131072:", Reason::TooLarge);
	invalid (std::string (SavedDraft::MaxBytes + 1, 'x'), Reason::TooLarge);

	const auto binary = prefix + "0:0:0:0:1:1:x4:" + std::string ("\0\r\n:", 4);
	for (size_t n = 0; n < binary.size (); ++n) invalid (std::string_view (binary).substr (0, n));
	SavedDraft copy ("Me", binary);
	assert (copy.Preview ().attachments.size () == 1 && copy.Preview ().attachments.front ().data.size () == 4);
}

void DraftExchange ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto directory = temporary.Path ().string ();
	const auto nested = temporary.CreateWorkerRoot ().string ();
	i2p::test::TemporaryDirectory separate;
	const PrivateDirectory root (directory), sibling (separate.Path ().string ()), child (nested);
	assert (!PrivateDirectory::CheckRoots (root, sibling, { }));
	assert (PrivateDirectory::CheckRoots (sibling, { }, nested));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots (root, root, { }); }));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots (root, PrivateDirectory (directory), { }); }));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots (root, sibling, nested); }));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots (child, root, { }); }));
	assert (Refused (Reason::InvalidInput, [&] { PrivateDirectory::CheckRoots ({ }, child, directory); }));
	const auto path = directory + "/copy";
	const std::string bytes ("\0:\r\n\xff", 5);
	Letter draft (Outgoing { "one", "two", "", "中", "a\n\n.\n", { { "m.bin", bytes }, { "n.txt", "" } } });
	const auto save = [&] { return SavedDraft::Save (root, "copy", "Me", draft, { }); };
	const auto denied = [&]
	{
		assert (!SavedDraft::Eligible (draft) && Refused (Reason::InvalidInput, save));
		struct stat info { };
		assert (::lstat (path.c_str (), &info) < 0 && errno == ENOENT);
	};
	draft.content.bcc = "blind";
	denied ();
	draft.content.bcc.clear ();
	draft.RecordFailure ({ Reason::DeliveryUnknown });
	denied ();
	draft.uncertain = false;
	for (auto mode : { pgp::Mode::Sign, pgp::Mode::Encrypt, pgp::Mode::SignEncrypt })
	{
		draft.protection = mode;
		denied ();
	}
	draft.protection = pgp::Mode::Plain;
	std::stop_source canceled;
	canceled.request_stop ();
	assert (Refused (Reason::Protocol, [&]
		{ SavedDraft::Save (root, "copy", "Me", draft, canceled.get_token ()); }));
	assert (Refused (Reason::InvalidInput, [&] { SavedDraft::Save (root, "../copy", "Me", draft, { }); }));
	assert (SavedDraft::Eligible (draft) && save ());
	struct stat info { };
	assert (!::lstat (path.c_str (), &info) && AttachmentPolicy::Private (info, ::geteuid (), true));
	const auto expected = "openi2pd-draft 1\n2:Me3:one3:two3:中5:a\n\n.\n2:5:m.bin5:" + bytes + "5:n.txt0:";
	assert (PrivateFile::Read (root, "copy", SavedDraft::MaxBytes, { }).data == expected);
	draft.content.subject = "changed";
	assert (Refused (Reason::Protocol, save));
	assert (Refused (Reason::InvalidInput, [&] { (void)SavedDraft::Open (root, "copy", "me", { }); }));
	assert (Refused (Reason::Protocol, [&] { (void)SavedDraft::Open (root, "copy", "Me", canceled.get_token ()); }));
	assert (!::link (path.c_str (), (directory + "/alias").c_str ()));
	assert (Refused (Reason::Protocol, [&] { (void)SavedDraft::Open (root, "copy", "Me", { }); }));
	assert (!::unlink ((directory + "/alias").c_str ()));

	Worker<std::unique_ptr<SavedDraft>> reader ([&root] (std::stop_token stop)
		{ return SavedDraft::Open (root, "copy", "Me", stop); });
	auto reviewed = reader.Take ();
	assert (reviewed->Preview ().subject == "中");
	assert (!::unlink (path.c_str ()) && save ());
	Maildrop other ("me"), box ("Me");
	assert (Refused (Reason::InvalidInput, [&] { reviewed->Restore (other); }));
	assert (other.drafts.empty ());
	const auto index = reviewed->Restore (box);
	assert (Refused (Reason::InvalidInput, [&] { reviewed->Restore (box); }));
	auto & item = box.drafts.at (index);
	assert (item.content.subject == "中" && item.content.body == "a\n\n.\n");
	assert (item.content.to == "one" && item.content.cc == "two" && item.content.bcc.empty ());
	assert (item.content.attachments.size () == 2 && item.content.attachments[0].data == bytes);
	assert (item.content.attachments[1].filename == "n.txt" && item.content.attachments[1].data.empty ());
	assert (item.uncertain && !SavedDraft::Eligible (item));
	assert (Refused (Reason::DeliveryUnknown, [&] { (void)item.PreparePlain (box.account); }));
	assert (Refused (Reason::DeliveryUnknown, [&] { (void)item.ProtectedRecipients (box.account, true); }));
	assert (Refused (Reason::DeliveryUnknown, [&] { box.Accepted (index); }));
	assert (box.sent.empty ());
	item.uncertain = false;
	const auto wire = item.PreparePlain (box.account);
	assert (wire.recipients == std::vector<std::string> ({ "one", "two" }));
	const auto message = Message::Parse (wire.data);
	assert (message && message->attachments.size () == 2 && message->attachments.front ().data == bytes);
	box.Accepted (index);
	assert (box.drafts.empty () && box.sent.size () == 1);
	auto replay = SavedDraft::Open (root, "copy", "Me", { });
	assert (replay->Preview ().subject == "changed");
	assert (replay->Restore (box) == 0 && box.drafts.front ().uncertain);

	// A full attachment budget plus framing exceeds the original
	// attachment importer limit. Keep the two budgets independent.
	draft.content.attachments[0].data.assign (MaxOutgoingBytes, 'x');
	assert (SavedDraft::Save (root, "large", "Me", draft, { }));
	assert (Refused (Reason::InvalidInput, [&]
		{ (void)AttachmentStore::Import (root, "large", SavedDraft::MaxBytes, { }); }));
	const auto large = SavedDraft::Open (root, "large", "Me", { });
	assert (large->Preview ().attachments.front ().data.size () == MaxOutgoingBytes);
	draft.content.attachments.back ().data = "x";
	assert (Refused (Reason::TooLarge, [&] { SavedDraft::Save (root, "excess", "Me", draft, { }); }));
}

void DirectoryDurability ()
{
	// Unsupported directory fsync results do not negate a completed unlink
	// or publication; genuine errors still fail closed.
	const auto rejected = [] (int error)
	{
		errno = 0;
		int calls = 0;
		const bool result = i2p::fs::SyncDirectoryWith (-1,
			[&] (int descriptor)
			{
				assert (descriptor == -1);
				++calls;
				errno = error;
				return -1;
			});
		assert (calls == 1);
		return result;
	};
	for (const int error : { EINVAL, ENOTSUP, EROFS })
	{
		assert (i2p::fs::IsUnsupportedDirectorySyncError (error));
		assert (rejected (error));
	}
	assert (i2p::fs::SyncDirectoryWith (-1,
		[] (int descriptor)
		{
			assert (descriptor == -1);
			errno = EINVAL;
			return 0;
		}));
	for (const int error : { EBADF, EACCES, EIO, ENOENT, 0 })
	{
		assert (!i2p::fs::IsUnsupportedDirectorySyncError (error));
		assert (!rejected (error));
	}
}

void FileRecovery ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto path = temporary.Path ().string ();
	const PrivateDirectory root (path);
	const auto stage = path + "/.openi2pd-mail.part";
	assert (PrivateFile::StageName () == ".openi2pd-mail.part");
	assert (PrivateFile::CanRemoveStage);
	assert (PrivateFile::List (root).empty ());
	assert (!PrivateFile::HasStage (root));
	assert (!PrivateFile::RemoveStage (root));
	const Letter draft (Outgoing { });
	assert (SavedDraft::Save (root, "copy", "Me", draft, { }));
	assert (AttachmentStore::Export (root, "file.bin", "bytes", { }));
	assert (!::symlink ("copy", stage.c_str ()));
	assert (PrivateFile::HasStage (root));
	assert (PrivateFile::List (root) == std::vector<std::string> ({ "copy", "file.bin" }));
	assert (Refused (Reason::Protocol, [&] { (void)PrivateFile::RemoveStage (root); }));
	struct stat info { };
	assert (!::lstat (stage.c_str (), &info) && S_ISLNK (info.st_mode));
	assert (!::unlink (stage.c_str ()));

	const int fd = ::open (stage.c_str (), O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert (fd >= 0);
	const std::string partial = "openi2pd-draft 1\n";
	assert (::write (fd, partial.data (), partial.size ()) == static_cast<ssize_t> (partial.size ()));
	assert (!::close (fd));
	assert (PrivateFile::HasStage (root));
	assert (PrivateFile::List (root) == std::vector<std::string> ({ "copy", "file.bin" }));
	assert (Refused (Reason::Protocol, [&] { SavedDraft::Save (root, "blocked", "Me", draft, { }); }));
	assert (!::chmod (stage.c_str (), 0644));
	assert (Refused (Reason::Protocol, [&] { (void)PrivateFile::RemoveStage (root); }));
	assert (!::lstat (stage.c_str (), &info) && S_ISREG (info.st_mode));
	assert (!::chmod (stage.c_str (), 0600));
	assert (PrivateFile::RemoveStage (root));
	assert (!PrivateFile::HasStage (root));
	assert (!PrivateFile::RemoveStage (root));
	assert (::lstat (stage.c_str (), &info) < 0 && errno == ENOENT);
	assert (SavedDraft::Save (root, "new", "Me", draft, { }));
	assert (PrivateFile::List (root) == std::vector<std::string> ({ "copy", "file.bin", "new" }));

	// A crash after linkat() but before unlinking the stage leaves two
	// links to the same private inode. Recovery removes only the stage
	// and keeps the published leaf intact.
	const int linkedStage = ::open (stage.c_str (), O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert (linkedStage >= 0);
	const std::string linked = "published draft";
	assert (::write (linkedStage, linked.data (), linked.size ()) == static_cast<ssize_t> (linked.size ()));
	assert (!::close (linkedStage));
	const auto published = path + "/linked.bin";
	assert (::link (stage.c_str (), published.c_str ()) == 0);
	assert (PrivateFile::HasStage (root));
	assert (PrivateFile::RemoveStage (root));
	assert (::lstat (stage.c_str (), &info) < 0 && errno == ENOENT);
	assert (!::lstat (published.c_str (), &info) && S_ISREG (info.st_mode) && info.st_nlink == 1
		&& AttachmentPolicy::Private (info, ::geteuid (), true));
	const int publishedFd = ::open (published.c_str (), O_RDONLY | O_CLOEXEC);
	assert (publishedFd >= 0);
	std::string recovered (linked.size (), '\0');
	assert (::read (publishedFd, recovered.data (), recovered.size ()) == static_cast<ssize_t> (recovered.size ()));
	assert (!::close (publishedFd));
	assert (recovered == linked);
	assert (!::unlink (published.c_str ()));

	// A second link outside this private store is not a published leaf.
	const int foreignStage = ::open (stage.c_str (), O_WRONLY | O_CREAT | O_EXCL, 0600);
	assert (foreignStage >= 0);
	assert (!::close (foreignStage));
	const auto outside = path + ".outside-link";
	assert (::link (stage.c_str (), outside.c_str ()) == 0);
	assert (Refused (Reason::Protocol, [&] { (void)PrivateFile::RemoveStage (root); }));
	assert (!::lstat (stage.c_str (), &info) && S_ISREG (info.st_mode));
	assert (!::unlink (stage.c_str ()) && !::unlink (outside.c_str ()));
}

void PrivateInput ()
{
	Secret value;
	PasswordField field (value);
	assert (field.PollTimeout (false) > 0 && !field.PollTimeout (true));
	assert (field.Handle (term::KEY_NONE, { }, false) == Result::Unchanged);
	assert (field.Handle (term::KEY_RESIZE) == Result::Unchanged && !field.PollTimeout (true));
	assert (field.Handle (term::KEY_PASTE, "queued") == Result::Rejected && !value.used);
	assert (field.Handle (term::KEY_DC) == Result::Rejected);
	assert (field.Handle (term::KEY_NONE) == Result::Unchanged && field.PollTimeout (true) > 0);
	assert (field.Handle (term::KEY_DC) == Result::Changed);
	assert (field.Handle ('x') == Result::Changed);
	assert (field.Handle (term::KEY_NONE, { }, false) == Result::Rejected && !value.used && !value.bytes[0]);
	assert (field.Handle (term::KEY_ENTER) == Result::Rejected);
	assert (field.Handle (term::KEY_NONE) == Result::Unchanged);
	assert (field.Handle (term::KEY_DC) == Result::Changed);
	assert (field.Handle ('x') == Result::Changed);
	assert (field.Handle (term::KEY_PASTE, std::string (127, 'x')) == Result::Changed);
	assert (value.used == 128 && field.Handle (term::KEY_ENTER) == Result::Submit);
	assert (field.Handle ('x') == Result::Rejected && field.Rejected ());
	assert (value.used == 0);
	for (auto byte : value.bytes) assert (!byte);
	assert (field.Handle (term::KEY_BACKSPACE) == Result::Rejected);
	assert (field.Handle ('y') == Result::Rejected && field.Handle ('\n') == Result::Rejected);
	for (auto bad : { "", "a\nb", "a\rb", "\x7f", "\xd0\x94", "\x1b[A" })
	{
		assert (field.Handle (term::KEY_DC) == Result::Changed);
		assert (field.Handle (term::KEY_PASTE, bad) == Result::Rejected);
		assert (field.Handle ('\r') == Result::Rejected && !value.used);
	}
	assert (field.Handle (term::KEY_DC) == Result::Changed);
	assert (field.Handle (term::KEY_PASTE, "ab") == Result::Changed);
	assert (field.Handle (term::KEY_BACKSPACE) == Result::Changed && value.used == 1 && !value.bytes[1]);
	assert (field.Handle (term::KEY_PASTE_REJECTED) == Result::Rejected);
	assert (field.Handle (term::KEY_DC) == Result::Changed);
	assert (field.Handle ('\n') == Result::Rejected);
	assert (field.Handle (term::KEY_DC) == Result::Changed);
	assert (field.Handle ('x') == Result::Changed);
	assert (field.Handle (27) == Result::Cancel && !value.used);

	assert (Number ("") == 0 && Number ("1024") == MaxMessages);
	for (auto bad : { "0", "1025", "1a", "1 ", " 1", "1\n", "+1", "-1", "00000000001", "4294967296" })
		assert (Refused (Reason::InvalidInput, [&] { (void)Number (bad); }));
	for (auto profile : { Profile::Default, Profile::Vi, Profile::Emacs })
	{
		Editor input;
		assert (input.Reset (profile, { }, true, 10));
		assert (input.Paste ("12345678901") == Result::Rejected);
		assert (input.Handle ('\n') == Result::Rejected);
		assert (input.Handle (7) == Result::Cancel);
		assert (input.Reset (profile, { }, true, 10));
		assert (input.Handle (0xc3) == Result::Changed);
		assert (input.Handle ('\n') == Result::Rejected);
		assert (input.Handle (term::KEY_CTRL_C) == Result::Cancel);
		assert (input.Reset (profile, { }, true, 10));
		assert (input.Handle ('\n') == Result::Submit && !Number (input.Text ()));
	}
}

void Layout ()
{
	const auto lines = Wrap ("a\xe4\xb8\xad" "b\n\nend", 2);
	assert (lines.size () == 6 && lines[0] == "a" && lines[1] == "\xe4\xb8\xad");
	assert (lines[2] == "b" && lines[3].empty () && lines[4] == "en" && lines[5] == "d");
	assert (Refused (Reason::InvalidInput, [] { (void)Wrap ("x", 1); }));
	Review review;
	assert (review.Resize (10, 40));
	assert (!review.PollTimeout () && review.Drain ('y') && review.Drain (term::KEY_ENTER));
	assert (review.Drain (term::KEY_NONE) && review.PollTimeout () < 0 && !review.Drain (term::KEY_ENTER));
	assert (!review.Last (12, 5));
	review.Advance (12, 5);
	assert (!review.Last (12, 5) && review.top == 5);
	assert (review.Drain (term::KEY_NPAGE) && review.Drain (term::KEY_NONE));
	review.Advance (12, 5);
	assert (review.Last (12, 5) && review.top == 10);
	assert (review.Drain ('s') && review.Drain (term::KEY_ENTER) && review.Drain (term::KEY_NONE));
	assert (!review.Drain ('s') && !review.Drain (term::KEY_ENTER));
	review.Back (5);
	assert (review.top == 5 && review.Drain (term::KEY_ENTER) && review.Drain (term::KEY_NONE));
	review.Advance (12, 5);
	assert (review.Drain (term::KEY_NONE));
	assert (!review.Resize (10, 40) && review.top == 10);
	assert (review.Resize (10, 39));
	assert (!review.top && !review.Last (12, 5) && review.Drain ('y'));
	review.Advance (12, 0);
	assert (!review.top && !review.Last (12, 0));
	assert (Affirmative ("s") && Affirmative ("д") && Affirmative ("是") && Affirmative ("y"));
	assert (!Affirmative ("") && !Affirmative ("yes\n") && !Affirmative ("yesx"));
	for (auto profile : { Profile::Default, Profile::Vi, Profile::Emacs })
	{
		size_t index = 0;
		assert (Navigate (profile, term::KEY_END, index, 10, 4) && index == 9);
		assert (Navigate (profile, term::KEY_DOWN, index, 10, 4) && index == 9);
		assert (Navigate (profile, term::KEY_PPAGE, index, 10, 4) && index == 5);
		assert (Navigate (profile, term::KEY_NPAGE, index, 2, 4) && index == 1);
		assert (Navigate (profile, term::KEY_HOME, index, 0, 4) && !index);
		for (int action : { 's', 'p', 'e', 'i', 'x', 'b', 'o', '/', '?' })
			assert (!Navigate (profile, action, index, 0, 4));
	}
	size_t index = 0;
	assert (Navigate (Profile::Vi, 'j', index, 10, 2) && index == 1);
	assert (Navigate (Profile::Emacs, 14, index, 10, 2) && index == 2);
}

void Folders ()
{
	Accounts accounts;
	assert (accounts.Add ("first") == 0);
	assert (accounts.Add ("second") == 1 && accounts.Add ("first") == 0);
	assert (Refused (Reason::InvalidInput, [&] { accounts.Add ("FIRST"); }));
	assert (Refused (Reason::InvalidInput, [&] { accounts.Add ("x\n"); }));
	for (size_t i = accounts.Size (); i < MaxAccounts; ++i) accounts.Add ("box" + std::to_string (i));
	assert (Refused (Reason::TooLarge, [&] { accounts.Add ("extra"); }));
	assert (!accounts.HasDrafts ());
	auto & first = accounts.At (0);
	auto parsed = Message::Parse ("From: <from@mail.i2p>\r\nReply-To: Reply@MAIL.I2P\r\nSubject: test\r\n\r\na\r\nb\r\n");
	assert (parsed);
	auto source = std::move (*parsed);
	source.attachments.push_back ({ "file", "application/octet-stream", 1, "x" });
	auto response = Respond (source, Response::Reply, first.account);
	assert (response.to == "Reply" && response.subject == "Re: test" && response.body == "> a\n> b\n");
	assert (response.attachments.empty () && response.bcc.empty () && response.cc.empty ());
	auto forward = Respond (source, Response::Forward, first.account);
	assert (forward.to.empty () && forward.subject == "Fwd: test" && forward.attachments.empty ());
	for (const auto * bad : { "x@other.i2p", "a@mail.i2p,b@mail.i2p", "name <x@mail.i2p>", "x", "x@x@mail.i2p", "",
			"=?UTF-8?Q?x=40mail.i2p?=", "=?UTF-8?Q?x?= <x@mail.i2p>", "x<x@mail.i2p>", "<" })
	{
		const auto invalid = Message::Parse ("Reply-To: " + std::string (bad) + "\r\nFrom: <from@mail.i2p>\r\n\r\nbody");
		assert (invalid && Respond (*invalid, Response::Reply, first.account).to.empty ());
	}
	const auto simple = Message::Parse ("From: <from@mail.i2p>\r\n\r\nbody");
	assert (simple && Respond (*simple, Response::Reply, first.account).to == "from");
	source.subject = "rE: test";
	assert (Respond (source, Response::Reply, first.account).subject == source.subject);
	for (const auto * subject : { "FW: test", "Fwd: test", "fWD: test" })
	{
		source.subject = subject;
		assert (Respond (source, Response::Forward, first.account).subject == subject);
	}
	source.subject.assign (MaxSubject, 'a');
	assert (Refused (Reason::TooLarge, [&] { (void)Respond (source, Response::Forward, first.account); }));
	source.subject = "test";
	source.body.assign (MaxBody, 'b');
	assert (Refused (Reason::TooLarge, [&] { (void)Respond (source, Response::Reply, first.account); }));

	EditLine (response.body, 0, false, "start");
	EditLine (response.body, 6, true, "next");
	assert (response.body == "start\nnext\n> b\n");
	assert (Refused (Reason::InvalidInput, [&] { EditLine (response.body, 2, true, "bad"); }));
	assert (Refused (Reason::InvalidInput, [&] { EditLine (response.body, 0, true, "bad\n"); }));
	assert (Refused (Reason::TooLarge, [&] { EditLine (response.body, 0, true, std::string (MaxBody - 1, 'a')); }));
	assert (response.body == "start\nnext\n> b\n");
	response.cc = "copy";
	response.bcc = "blind";
	const auto index = first.Create (response);
	assert (accounts.HasDrafts () && accounts.At (1).drafts.empty ());
	auto & draft = first.drafts[index];
	assert (!draft.PreparePlain (first.account).data.empty ());
	assert (Refused (Reason::Protection, [&] { (void)draft.ProtectedRecipients (first.account, true); }));
	draft.RecordFailure ({ Reason::Rejected, 450 });
	assert (!draft.uncertain);
	draft.RecordFailure ({ Reason::DeliveryUnknown });
	draft.RecordFailure ({ Reason::Rejected, 550 });
	assert (draft.uncertain);
	assert (Refused (Reason::DeliveryUnknown, [&] { (void)draft.PreparePlain (first.account); }));
	assert (Refused (Reason::DeliveryUnknown, [&] { first.Accepted (index); }));
	draft.uncertain = false;
	first.Accepted (index);
	assert (!accounts.HasDrafts () && first.sent.size () == 1 && first.sent[0].bcc.empty ());
	assert (first.sent[0].cc == "copy" && accounts.At (1).sent.empty ());
	for (const auto mode : { pgp::Mode::Encrypt, pgp::Mode::SignEncrypt, pgp::Mode::Sign })
	{
		const auto previous = first.Create (response);
		const auto protectedIndex = first.Create (response);
		assert (first.drafts[protectedIndex].protection == pgp::Mode::Plain);
		first.drafts[protectedIndex].protection = mode;
		// Moving a draft after removing its neighbor must retain
		// its own policy, even when the previous draft was plain.
		first.Discard (previous);
		auto & protectedDraft = first.drafts[previous];
		assert (protectedDraft.protection == mode);
		const auto recipients = [&] (bool available)
			{ return protectedDraft.ProtectedRecipients (first.account, available); };
		assert (Refused (Reason::Protection, [&] { (void)recipients (false); }));
		assert (recipients (true) == std::vector<std::string> ({ "Reply", "copy", "blind" }));
		for (const auto reason : { Reason::Protection, Reason::Rejected, Reason::Authentication })
		{
			protectedDraft.RecordFailure ({ reason });
			assert (Refused (Reason::Protection, [&] { (void)protectedDraft.PreparePlain (first.account); }));
			assert (protectedDraft.protection == mode && !protectedDraft.uncertain);
		}
		protectedDraft.RecordFailure ({ Reason::DeliveryUnknown });
		assert (Refused (Reason::DeliveryUnknown, [&] { (void)recipients (true); }));
		assert (Refused (Reason::DeliveryUnknown, [&] { first.Accepted (previous); }));
		assert (protectedDraft.protection == mode);
		protectedDraft.uncertain = false;
		first.Accepted (previous);
		assert (first.sent.size () == (pgp::Encrypts (mode) ? 1u : 2u));
		assert (!accounts.HasDrafts () && first.sent.back ().bcc.empty ());
	}
	for (size_t i = 0; i < MaxSent; ++i)
	{
		response.subject = std::to_string (i);
		first.Accepted (first.Create (response));
	}
	assert (first.sent.size () == MaxSent && first.sent.front ().subject == "0");
	for (size_t i = 0; i < MaxDrafts; ++i) first.Create ();
	assert (Refused (Reason::TooLarge, [&] { first.Create (); }));
	accounts.Forget (0);
	assert (!accounts.HasDrafts () && accounts.At (0).account == "second");
}

void Contacts ()
{
	Maildrop box ("Me");
	assert (box.SaveContact ("Alice", "alice") == 0);
	assert (box.SaveContact ("", "Bob") == 1);
	assert (box.SaveContact ("Updated", "ALICE") == 0);
	assert (box.contacts.size () == 2 && box.contacts[0].name == "Updated"
		&& box.contacts[0].account == "alice" && box.contacts[1].account == "Bob");
	for (const auto * bad : { "bad\n", "\x1b", "\xff", "\xe2\x81\xa5" })
		assert (Refused (Reason::InvalidInput, [&] { box.SaveContact (bad, "carol"); }));
	assert (Refused (Reason::InvalidInput, [&] { box.SaveContact ("Name", "bad account"); }));
	assert (Refused (Reason::InvalidInput, [&] { box.SaveContact ("Name", ".hidden"); }));
	assert (Refused (Reason::InvalidInput, [&] { box.SaveContact (std::string (MaxContactName + 1, 'a'), "carol"); }));
	for (size_t i = box.contacts.size (); i < MaxContacts; ++i)
		assert (box.SaveContact ("", "user" + std::to_string (i)) == i);
	assert (Refused (Reason::TooLarge, [&] { box.SaveContact ("", "overflow"); }));
	box.RemoveContact (0);
	assert (box.contacts.size () == MaxContacts - 1);
	assert (Refused (Reason::Stale, [&] { box.RemoveContact (MaxContacts); }));

	std::string field;
	assert (AppendContact (field, "alice") && field == "alice");
	assert (!AppendContact (field, "ALICE"));
	assert (AppendContact (field, "bob") && field == "alice, bob");
	assert (!AppendContact (field, "bob@mail.i2p"));
	assert (AppendContact (field, "carol@mail.i2p") && field == "alice, bob, carol@mail.i2p");
	assert (!AppendContact (field, "CAROL"));
	assert (Refused (Reason::InvalidInput, [&] { (void)AppendContact (field, "bad name"); }));
	std::string full;
	for (size_t i = 0; i < MaxRecipients; ++i)
		assert (AppendContact (full, "u" + std::to_string (i)));
	assert (Refused (Reason::TooLarge, [&] { (void)AppendContact (full, "extra"); }));
	std::string longField (MaxRecipientField - 1, ' ');
	assert (Refused (Reason::TooLarge, [&] { (void)AppendContact (longField, "ab"); }));
}

void ReplySafety ()
{
	const auto nested = Message::Parse ("Reply-To: user@mail.i2p\r\nFrom: source@mail.i2p\r\n"
		"To: other@mail.i2p\r\nCc: me@mail.i2p\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n"
		"--b\r\nReply-To: inner@mail.i2p\r\nCc: hidden@mail.i2p\r\n\r\nbody\r\n--b--\r\n");
	assert (nested);
	const auto visible = Respond (*nested, Response::ReplyAll, "me");
	assert (visible.to == "user" && visible.cc == "other" && visible.bcc.empty ());
	const auto unsafe = [] (const std::string & fields)
	{
		const auto source = Message::Parse ("From: user <user@mail.i2p>\r\n" + fields + "\r\nbody");
		assert (source);
		assert (Refused (Reason::UnsafeReplyAll, [&] { (void)Respond (*source, Response::ReplyAll, "me"); }));
		assert (Respond (*source, Response::Reply, "me").cc.empty ());
		assert (Respond (*source, Response::Forward, "me").cc.empty ());
	};
	unsafe ("To: other@mail.i2p\r\nBcc: me@mail.i2p\r\n");
	unsafe ("To: ME@mail.i2p\r\n");
	unsafe ("To: me@mail.i2p\r\nReply-To: me@mail.i2p\r\n");
	unsafe ("To: me@mail.i2p\r\nReply-To: a@mail.i2p,b@mail.i2p\r\n");
	unsafe ("To: me@mail.i2p\r\nReply-To: =?UTF-8?Q?x=40mail.i2p?=\r\n");
	for (const auto * bad : { "a@external.i2p", "<a@mail.i2p>,", "a@mail.i2p,,b@mail.i2p",
			"=?UTF-8?Q?x=40mail.i2p?=", "name <a@mail.i2p>", "a", "", "a@mail.i2p\x1b" })
		unsafe ("To: me@mail.i2p, good@mail.i2p\r\nCc: " + std::string (bad) + "\r\n");
	unsafe ("To: me@mail.i2p," + std::string (800, ' ') + "\r\n " + std::string (300, ' ') + "a@mail.i2p\r\n");
	std::string list = "To: me@mail.i2p";
	for (size_t i = 1; i < MaxRecipients; ++i) list += ",\r\n\t<u" + std::to_string (i) + "@mail.i2p>";
	const auto full = Message::Parse ("From: user <user@mail.i2p>\r\n" + list + "\r\n\r\nbody");
	assert (full);
	const auto all = Respond (*full, Response::ReplyAll, "me");
	assert (all.to == "user" && all.cc.ends_with ("u31") && all.bcc.empty ());
	assert (Message::Parse (Draft ("me", all)));
	unsafe (list + "\r\nCc: extra@mail.i2p\r\n");
}

// No network, local files or logged operands. Count the protocol
// states needed for the cache and selection checks.
struct Channel
{
	std::string generation;
	std::deque<std::string> replies;
	unsigned writes = 0, headers = 0, reads = 0;
	unsigned recipients = 0, submissions = 0;

	const std::string & Generation () const { return generation; }
	void Send (std::string_view command)
	{
		++writes;
		if (command.starts_with ("TOP ")) ++headers;
		if (command.starts_with ("RETR ")) ++reads;
		if (command.starts_with ("RCPT TO:"))
		{
			constexpr std::array<std::string_view, 3> expected { "RCPT TO:<user@mail.i2p>\r\n",
				"RCPT TO:<other@mail.i2p>\r\n", "RCPT TO:<copy@mail.i2p>\r\n" };
			assert (recipients < expected.size () && command == expected[recipients]);
			++recipients;
		}
		if (command.starts_with ("Date: "))
		{
			++submissions;
			assert (command.find ("Bcc:") == command.npos && command.find ("blind") == command.npos);
		}
	}
	std::string Line ()
	{
		assert (!replies.empty ());
		auto line = std::move (replies.front ());
		replies.pop_front ();
		return line;
	}
};

Channel ScanReplies (std::string generation, bool headers)
{
	Channel channel { std::move (generation), {
		"+OK", "+OK", "UIDL", "TOP", ".", "+OK", "+OK", "+OK 2 40", "+OK", "1 20", "2 20", ".",
		"+OK", "1 first", "2 second", "." } };
	if (headers) channel.replies.insert (channel.replies.end (),
		{ "+OK", "Subject: A", "", ".", "+OK", "Subject: B", "", "." });
	channel.replies.emplace_back ("+OK");
	return channel;
}

// Model WebMail.getDefaultSender and Mail.appendRecipients at
// i2p-2.14.1. The source and response stay in memory.
void ReplyExchange ()
{
	const std::vector<std::string> fields { "From: user <user@mail.i2p>", "To: <other@mail.i2p>,",
		"\t<me@mail.i2p>", "Cc: <copy@mail.i2p>,", "\t<OTHER@mail.i2p>,", "\t<USER@mail.i2p>",
		"Bcc: <blind@mail.i2p>", "Subject: Re: test", "Content-Type: text/plain; charset=\"utf-8\"",
		"Content-Transfer-Encoding: quoted-printable", "" };
	const std::string body = "a=20b";
	size_t bytes = body.size () + 2;
	for (const auto & line : fields) bytes += line.size () + 2;
	const auto listing = "1 " + std::to_string (bytes);
	const auto stat = "+OK " + listing;
	Channel scan { "one", { "+OK", "-ERR", "+OK", "+OK", stat, "+OK", listing, ".", "+OK", "1 id", ".", "+OK" } };
	scan.replies.insert (scan.replies.end (), fields.begin (), fields.end ());
	scan.replies.insert (scan.replies.end (), { ".", "+OK" });
	const auto inbox = Scan (scan, "me", "x", true, nullptr);
	assert (scan.headers == 1 && !scan.reads && scan.replies.empty ());
	auto selected = inbox.Select (0);
	Channel open { "one", { "+OK", "-ERR", "+OK", "+OK", stat, "+OK 1 id", stat, "+OK" } };
	open.replies.insert (open.replies.end (), fields.begin (), fields.end ());
	open.replies.insert (open.replies.end (), { body, ".", "+OK" });
	MailContent<std::pair<unsigned, Message>> received ([&] { return Open (open, "me", "x", selected); });
	const auto & message = received.value;
	assert (message.first == 1 && open.reads == 1 && open.replies.empty ());
	auto response = Respond (message.second, Response::ReplyAll, "me");
	assert (response.to == "user" && response.cc == "other, copy" && response.bcc.empty ());
	assert (response.subject == "Re: test" && response.body == "> a b\n" && response.attachments.empty ());
	const auto delivered = Message::Parse (Draft ("me", response));
	assert (delivered && delivered->headers.to == "<user@mail.i2p>");
	assert (delivered->headers.cc == "<other@mail.i2p>, <copy@mail.i2p>");
	Maildrop box ("me");
	const auto index = box.Create (std::move (response));
	MailContent<detail::Submission> wire ([&] { return box.drafts[index].PreparePlain (box.account); });
	Channel smtp { "two", { "220", "250-local", "250 AUTH LOGIN", "334", "334", "235", "250",
		"250", "250", "250", "354", "250", "221" } };
	detail::Transmit (smtp, box.account, "x", wire.value);
	box.Accepted (index);
	assert (smtp.replies.empty () && smtp.recipients == 3 && smtp.submissions == 1);
	assert (box.drafts.empty () && box.sent.size () == 1 && box.sent.front ().bcc.empty ());
}

void Selections ()
{
	auto channel = ScanReplies ("one", true);
	const auto previous = Scan (channel, "a", "x", true, nullptr);
	assert (channel.replies.empty () && channel.headers == 2);
	const auto rows = previous.Filter ("");
	assert (rows.size () == 2 && rows[0] == 1 && rows[1] == 0);
	assert (previous.Filter ("a") == std::vector<size_t> { 0 });
	assert (previous.Filter ("b") == std::vector<size_t> { 1 });
	assert (previous.Filter ("missing").empty ());
	assert (previous.Filter ("  ").size () == 2);
	assert (previous.Filter ("a b").empty ());
	Inbox searched;
	searched.list.account = "a";
	searched.list.messages.resize (2);
	searched.list.messages[0].number = 1;
	searched.list.messages[0].headers.subject = "Alpha beta";
	searched.list.messages[0].headers.from = "One";
	searched.list.messages[1].number = 2;
	searched.list.messages[1].headers.subject = "Alpha";
	searched.list.messages[1].headers.from = "Two";
	assert (searched.Filter ("alpha beta") == std::vector<size_t> { 0 });
	assert (searched.Filter ("two alpha") == std::vector<size_t> { 1 });
	assert (searched.Filter ("alpha\tbeta") == std::vector<size_t> { 0 });
	assert (LocalMatch (Outgoing { "one", "copy", "blind", "Hello World", "line\n", { { "report.bin", "x" } } },
		"hello blind report.bin"));
	assert (!LocalMatch (Outgoing { "one", "", "", "Hello", "", { } }, "hello absent"));
	assert (LocalMatch (Outgoing { "one", "", "", "", "", { } }, "  \t "));

	auto same = ScanReplies ("one", false);
	const auto next = Scan (same, "a", "x", true, &previous);
	assert (same.replies.empty () && !same.headers && next.list.messages[0].headers.subject == "A");
	auto other = ScanReplies ("two", true);
	(void)Scan (other, "a", "x", true, &previous);
	assert (other.replies.empty () && other.headers == 2);
	auto different = ScanReplies ("one", true);
	(void)Scan (different, "b", "x", true, &previous);
	assert (different.replies.empty () && different.headers == 2);
	auto external = ScanReplies ("", true);
	const auto foreign = Scan (external, "a", "x", true, &previous);
	auto repeat = ScanReplies ("", true);
	(void)Scan (repeat, "a", "x", true, &foreign);
	assert (repeat.replies.empty () && repeat.headers == 2);
	auto metadata = ScanReplies ("one", false);
	const auto basic = Scan (metadata, "a", "x", false, &previous);
	assert (metadata.replies.empty () && !metadata.headers && !basic.list.messages[0].hasHeaders);

	// A zero-octet message keeps its UIDL and can be selected and
	// opened through the same verified POP3 path.
	Inbox empty;
	empty.generation = "one";
	empty.list.account = "a";
	empty.list.capabilities.uidl = true;
	empty.list.messages.resize (1);
	empty.list.messages[0].number = 1;
	empty.list.messages[0].size = 0;
	empty.list.messages[0].uid = "empty";
	empty.list.messages[0].account = "a";
	const auto emptySelected = empty.Select (0);
	assert (emptySelected.row.size == 0 && emptySelected.row.uid == "empty");
	assert (empty.SelectHeaders (0).rows.size () == 1);
	Maildrop emptyBox ("a");
	emptyBox.inbox = empty;
	const auto emptyIndex = emptyBox.NumberedIndex (1, Service::POP3);
	assert (emptyIndex && !*emptyIndex);
	Channel emptyChannel { "one", { "+OK", "+OK", "UIDL", ".", "+OK", "+OK", "+OK 1 0",
		"+OK 1 empty", "+OK 1 0", "+OK", ".", "+OK" } };
	const auto emptyMessage = Open (emptyChannel, "a", "x", emptyBox.inbox->Select (*emptyIndex));
	assert (emptyMessage.first == 1 && emptyMessage.second.body.empty ());
	assert (emptyChannel.reads == 1 && emptyChannel.replies.empty ());

	Maildrop box ("a");
	assert (!box.NumberedIndex (1, Service::POP3));
	box.inbox = next;
	assert (!box.NumberedIndex (0, Service::POP3));
	assert (box.NumberedIndex (1, Service::POP3) == 0 && box.NumberedIndex (2, Service::POP3) == 1);
	assert (Refused (Reason::InvalidInput, [&] { (void)box.NumberedIndex (3, Service::POP3); }));
	assert (Refused (Reason::Stale, [&] { (void)box.NumberedIndex (1, Service::IMAP); }));
	auto selected = box.inbox->Select (*box.NumberedIndex (1, Service::POP3));
	box.inbox->list.capabilities.uidl = false;
	assert (!box.NumberedIndex (1, Service::POP3));
	box.inbox->list.account = "b";
	assert (Refused (Reason::Stale, [&] { (void)box.NumberedIndex (1, Service::POP3); }));
	Channel changed { "two", { } };
	assert (Refused (Reason::Stale, [&] { (void)Open (changed, "a", "x", selected); }));
	assert (!changed.writes);
	Channel account { "one", { } };
	assert (Refused (Reason::Stale, [&] { (void)Open (account, "b", "x", selected); }));
	assert (!account.writes);
	Channel stale { "one", { "+OK", "+OK", "UIDL", ".", "+OK", "+OK", "+OK 2 40", "+OK 1 second" } };
	assert (Refused (Reason::Stale, [&] { (void)Open (stale, "a", "x", selected); }));
	assert (!stale.reads && stale.replies.empty ());
	Channel exact { "one", { "+OK", "+OK", "UIDL", ".", "+OK", "+OK", "+OK 2 40", "+OK 1 first",
		"+OK 1 20", "+OK", "Subject: A", "", "body", ".", "+OK" } };
	const auto message = Open (exact, "a", "x", selected);
	assert (message.first == 1 && message.second.body == "body\n" && exact.replies.empty () && exact.reads == 1);
	auto invalid = next;
	invalid.list.capabilities.uidl = false;
	assert (Refused (Reason::Unsupported, [&] { (void)invalid.Select (0); }));
	invalid.list.capabilities.uidl = true;
	invalid.list.messages[0].number = 2;
	assert (Refused (Reason::Stale, [&] { (void)invalid.Select (0); }));
	invalid.list.messages[0].number = 1;
	invalid.list.messages[0].size = MaxMessage + 1;
	assert (Refused (Reason::TooLarge, [&] { (void)invalid.Select (0); }));
	assert (Refused (Reason::Stale, [&] { (void)invalid.Select (2); }));
}

void HeaderPages ()
{
	const auto inventory = [] (size_t count)
	{
		Channel channel { "one", { "+OK", "+OK", "UIDL", "TOP", ".", "+OK", "+OK",
			"+OK " + std::to_string (count) + " " + std::to_string (count * 20), "+OK" } };
		auto & replies = channel.replies;
		for (size_t n = 1; n <= count; ++n) replies.push_back (std::to_string (n) + " 20");
		replies.insert (replies.end (), { ".", "+OK" });
		for (size_t n = 1; n <= count; ++n)
			replies.push_back (std::to_string (n) + " id" + std::to_string (n));
		replies.emplace_back (".");
		return channel;
	};
	auto initial = inventory (HeaderWindow + 2);
	initial.replies.emplace_back ("+OK");
	auto inbox = Scan (initial, "a", "x", false, nullptr);
	assert (!initial.headers && !initial.reads && initial.replies.empty ());
	const auto selected = inbox.SelectHeaders (HeaderWindow);
	assert (selected.rows.size () == HeaderWindow && selected.rows.front ().number == 2);
	assert (selected.rows.back ().number == HeaderWindow + 1);
	assert (inbox.SelectHeaders (0).rows.size () == 1);
	assert (Refused (Reason::Stale, [&] { (void)inbox.SelectHeaders (HeaderWindow + 2); }));

	Channel other { "two", { } };
	assert (Refused (Reason::Stale, [&] { (void)LoadPage (other, "a", "x", selected); }));
	Channel unused { "one", { } };
	assert (Refused (Reason::Stale, [&] { (void)LoadPage (unused, "b", "x", selected); }));
	auto invalid = selected;
	invalid.rows.front ().number = 0;
	assert (Refused (Reason::Stale, [&] { (void)LoadPage (unused, "a", "x", invalid); }));
	invalid = selected;
	invalid.rows.push_back (selected.rows.back ());
	++invalid.rows.back ().number;
	assert (Refused (Reason::Stale, [&] { (void)LoadPage (unused, "a", "x", invalid); }));
	assert (!other.writes && !unused.writes);
	auto missing = inventory (HeaderWindow);
	assert (Refused (Reason::Stale, [&] { (void)LoadPage (missing, "a", "x", selected); }));
	assert (!missing.headers && !missing.reads && missing.replies.empty ());
	for (const bool resized : { false, true })
	{
		// A stale last row prevents even the first header request.
		auto changed = selected;
		if (resized) ++changed.rows.back ().size;
		else changed.rows.back ().uid = "replaced";
		auto stale = inventory (HeaderWindow + 2);
		assert (Refused (Reason::Stale, [&] { (void)LoadPage (stale, "a", "x", changed); }));
		assert (stale.replies.empty () && !stale.headers && !stale.reads);
	}
	auto newer = inventory (HeaderWindow + 3);
	for (const auto & item : selected.rows)
		newer.replies.insert (newer.replies.end (), { "+OK", "Subject: " + std::to_string (item.number), "", "." });
	auto rejected = newer;
	rejected.replies.emplace_back ("-ERR");
	assert (Refused (Reason::Rejected, [&] { inbox = LoadPage (rejected, "a", "x", selected); }));
	assert (rejected.headers == HeaderWindow && rejected.replies.empty ());
	assert (inbox.list.messages.size () == HeaderWindow + 2 && !inbox.list.messages[1].hasHeaders);
	newer.replies.emplace_back ("+OK");
	inbox = LoadPage (newer, "a", "x", selected);
	assert (newer.headers == HeaderWindow && !newer.reads && newer.replies.empty ());
	assert (inbox.list.messages.size () == HeaderWindow + 3 && !inbox.list.messages[0].hasHeaders);
	assert (!inbox.list.messages[HeaderWindow + 1].hasHeaders && !inbox.list.messages.back ().hasHeaders);
	for (size_t i = 1; i <= HeaderWindow; ++i)
		assert (inbox.list.messages[i].headers.subject == std::to_string (i + 1));
	const auto cursor = inbox.list.messages.size () - selected.rows.back ().number;
	assert (inbox.Filter ("")[cursor] == HeaderWindow);
	const auto more = inbox.SelectHeaders (1);
	assert (more.rows.size () == 2 && !more.rows.back ().hasHeaders && more.rows.back ().headers.subject.empty ());
	inbox.list.capabilities.uidl = false;
	assert (Refused (Reason::Unsupported, [&] { (void)inbox.SelectHeaders (1); }));
}

void Operations ()
{
	// Hold the simulated server acknowledgement until cancellation.
	// An accepted or ambiguous result must survive either ordering.
	for (bool accepted : { false, true })
	{
		std::promise<void> entered, resume;
		Worker<bool> worker ([&entered, ready = resume.get_future (), accepted,
								owned = std::make_unique<Secret> ()] (std::stop_token stop)
			{
				assert (owned && !owned->used);
				entered.set_value ();
				ready.wait ();
				assert (stop.stop_requested ());
				if (!accepted) throw Failure { Reason::DeliveryUnknown };
				return true;
			});
		entered.get_future ().wait ();
		assert (!worker.Ready ());
		worker.Cancel ();
		resume.set_value ();
		if (accepted) assert (worker.Take ());
		else assert (Refused (Reason::DeliveryUnknown, [&] { (void)worker.Take (); }));
		assert (worker.Ready ());
		assert (Refused (Reason::Protocol, [&] { (void)worker.Take (); }));
	}
	Worker<bool> failure ([] (std::stop_token) -> bool { throw Failure { Reason::Rejected, 450 }; });
	try
	{
		(void)failure.Take ();
		assert (false);
	}
	catch (const Failure & problem)
	{
		assert (problem.Temporary () && !problem.Permanent () && problem.smtpCode == 450);
	}
	Worker<bool> exception ([] (std::stop_token) -> bool { throw 1; }, Reason::DeliveryUnknown);
	assert (Refused (Reason::DeliveryUnknown, [&] { (void)exception.Take (); }));

	std::promise<void> started;
	bool joined = false;
	{
		Worker<bool> closing ([&] (std::stop_token stop)
			{
				std::promise<void> finish;
				auto ready = finish.get_future ();
				std::stop_callback notify (stop, [&] { finish.set_value (); });
				started.set_value ();
				ready.wait ();
				joined = true;
				return false;
			});
		started.get_future ().wait ();
	}
	assert (joined);
}
}

int main ()
{
	OptionsAndFiles ();
	AttachmentExchange ();
	PrivateRoots ();
	DraftRecords ();
	DraftExchange ();
	DirectoryDurability ();
	FileRecovery ();
	PrivateInput ();
	Layout ();
	Folders ();
	Contacts ();
	ReplySafety ();
	ReplyExchange ();
	Selections ();
	HeaderPages ();
	Operations ();
	return 0;
}
