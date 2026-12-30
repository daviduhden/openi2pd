/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: unprivileged offline PGP/MIME integration with a disposable GPGME home.
 */

#include "mail/OpenPgpWorker.h"
#include "mail/PgpMime.h"
#include "libi2pd/Modern.h"
#ifdef __linux__
#include "privsep/LinuxSandbox.h"
#endif
#include <gpgme.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::pgp;

struct Rejected { };

void Check (bool expected)
{
	if (!expected) throw Rejected { };
}

template <class Operation> void Refused (Operation operation)
{
	try { operation (); }
	catch (const Failure & failure)
	{
		Check (failure.reason == Reason::Protection);
		return;
	}
	throw Rejected { };
}

// This fixture creates an expendable identity in a fresh private
// directory only. No secret export, network lookup or passphrase UI.
std::string CreateIdentity (const std::string & home)
{
#if GPGME_VERSION_NUMBER >= 0x020000
	const auto version = gpgme_check_version ("2.3.1");
	Check (version && std::string_view (version).starts_with ("2."));
#else
#if defined(I2PD_HAVE_GPGME_IMPORT)
	const auto version = gpgme_check_version ("1.24.0");
#else
	const auto version = gpgme_check_version ("1.18.0");
#endif
	Check (version && std::string_view (version).starts_with ("1."));
#endif
	gpgme_ctx_t context = nullptr;
	Check (!gpgme_new (&context));
	auto release = i2p::modern::ScopeExit ([context] { gpgme_release (context); });
	Check (!gpgme_set_protocol (context, GPGME_PROTOCOL_OpenPGP));
	Check (!gpgme_ctx_set_engine_info (context, GPGME_PROTOCOL_OpenPGP, nullptr, home.c_str ()));
	auto engine = gpgme_ctx_get_engine_info (context);
	while (engine && engine->protocol != GPGME_PROTOCOL_OpenPGP) engine = engine->next;
	Check (engine && engine->home_dir && home == engine->home_dir && engine->file_name && engine->file_name[0] == '/');
	gpgme_set_offline (context, 1);
	Check (gpgme_get_offline (context) != 0);
	Check (!gpgme_set_pinentry_mode (context, GPGME_PINENTRY_MODE_ERROR));
	Check (gpgme_get_pinentry_mode (context) == GPGME_PINENTRY_MODE_ERROR);
	Check (!gpgme_set_ctx_flag (context, "auto-key-locate", "clear,local"));
	Check (!gpgme_set_ctx_flag (context, "auto-key-import", "0"));
	Check (!gpgme_set_ctx_flag (context, "auto-key-retrieve", "0"));
	constexpr unsigned flags = GPGME_CREATE_NOPASSWD | GPGME_CREATE_NOEXPIRE;
	Check (!gpgme_op_createkey (context, "Synthetic Mail <Fixture@mail.i2p>", "ed25519",
		0, 0, nullptr, flags | GPGME_CREATE_SIGN | GPGME_CREATE_CERT));
	const auto result = gpgme_op_genkey_result (context);
	Check (result && result->primary && result->fpr && Fingerprint (result->fpr));
	std::string fingerprint (result->fpr);
	gpgme_key_t key = nullptr;
	Check (!gpgme_get_key (context, fingerprint.c_str (), &key, 1) && key);
	auto unref = i2p::modern::ScopeExit ([key] { gpgme_key_unref (key); });
	Check (!gpgme_op_createsubkey (context, key, "cv25519", 0, 0, flags | GPGME_CREATE_ENCR));
	return fingerprint;
}

void Exercise (ProviderWorker & worker, const std::string & home)
{
	const Binding self { "Fixture", CreateIdentity (home) };
	const Outgoing message { "Fixture", { }, { }, "Example", "Test", { { "data.bin", std::string ("a\0b", 3) } } };
	auto provider = worker.For (self.account, { });
	const auto matches = provider->Keys (self.account);
	Check (matches.size () == 1 && matches.front ().fingerprint == self.fingerprint
		&& matches.front ().Usable (true) && matches.front ().Usable (false));
	Check (provider->Keys ("other").empty ());
	Check (provider->Keys ("fixture").empty ());
	const auto armor = provider->Export (self.fingerprint);
	Check (PublicArmor (armor) && provider->Inspect (armor).fingerprint == self.fingerprint);

	for (auto mode : { Mode::Sign, Mode::Encrypt, Mode::SignEncrypt })
	{
		Plan plan;
		plan.mode = mode;
		if (Signs (mode)) plan.signer = self;
		if (Encrypts (mode)) plan.recipients.push_back (self);
		auto prepared = Protect (*provider, self.account, message, plan);
		auto outer = Message::Parse (prepared.data);
		Check (outer && outer->protectedMime == prepared.data);
		auto opened = pgp::Open (*provider, outer->protectedMime);
		auto clear = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (opened.entity.data (), opened.entity.size ()); });
		outer->ClearContent ();
		Check (Signs (mode) ? opened.signature.fingerprint == self.fingerprint && opened.signature.trusted
			: opened.signature.fingerprint.empty () && !opened.signature.trusted);
		auto content = Message::Parse (opened.entity, Message::Context::ProtectedEntity);
		Check (content && content->body == message.body && content->attachments.size () == 1
			&& content->attachments.front ().data == message.attachments.front ().data);
		content->ClearContent ();
		Check (content->body.empty () && content->attachments.empty ());
		if (mode == Mode::Sign)
		{
			const auto offset = prepared.data.find ("text/plain");
			Check (offset != std::string::npos);
			prepared.data[offset] = 'T';
			Refused ([&] { (void)pgp::Open (*provider, prepared.data); });
		}
	}
	auto wrong = message;
	wrong.to = "other";
	const Plan mismatch { Mode::Encrypt, { }, { { "other", self.fingerprint } } };
	Refused ([&] { (void)Protect (*provider, self.account, wrong, mismatch); });
	provider.reset ();

	// Each account has a distinct provider home. Importing the public
	// certificate cannot confer trust or supply a signing secret.
	auto other = worker.For ("other", { });
	Check (other->Keys ({ }).empty ());
	Refused ([&] { other->Import (armor, std::string (40, '0')); });
	Check (other->Keys ({ }).empty ());
#if defined(I2PD_HAVE_GPGME_IMPORT)
	other->Import (armor, self.fingerprint);
	// Repeating the same public certificate reports unchanged.
	// Neither import authorizes trust or secret-key operations.
	other->Import (armor, self.fingerprint);
	const auto imported = other->Keys (self.account);
	Check (imported.size () == 1 && imported.front ().fingerprint == self.fingerprint
		&& !imported.front ().sign && !imported.front ().trusted
		&& !imported.front ().Usable (false));
	Check (other->Keys ({ }).size () == 1);
	Refused ([&] { (void)Protect (*other, "other", message, Plan { Mode::Encrypt, { }, { self } }); });
#else
	Refused ([&] { other->Import (armor, self.fingerprint); });
	Check (other->Keys ({ }).empty ());
#endif
	other.reset ();
	auto absent = worker.For ("absent", { });
	Refused ([&] { (void)absent->Keys ({ }); });
}
}

int main ()
{
	if (!::geteuid () || !::getegid ()) return 77;
	try
	{
		Check (::getuid () == ::geteuid () && ::getgid () == ::getegid ());
		rlimit disabled { 0, 0 };
		Check (::setrlimit (RLIMIT_CORE, &disabled) == 0 && std::signal (SIGPIPE, SIG_IGN) != SIG_ERR);
		::umask (0077);
		char pattern[] = "/tmp/openi2pd-pgp-XXXXXX";
		Check (::mkdtemp (pattern) != nullptr);
		std::error_code cleanupError;
		{
			auto cleanup = i2p::modern::ScopeExit ([&] { std::filesystem::remove_all (pattern, cleanupError); });
			const std::string root (pattern), home = root + "/Fixture";
			Check (::mkdir (home.c_str (), 0700) == 0 && ::mkdir ((root + "/other").c_str (), 0700) == 0);
			// The parent provisions the expendable identity. Do
			// not honor debug logs or a desktop agent override.
			for (const auto * name : { "GPGME_DEBUG", "GPG_AGENT_INFO", "GPG_TTY", "DISPLAY" })
				Check (!::unsetenv (name));
			Check (!::setenv ("GNUPGHOME", home.c_str (), 1) && !::setenv ("HOME", root.c_str (), 1)
				&& !::setenv ("XDG_RUNTIME_DIR", root.c_str (), 1));
			ProviderWorker worker (root);
#ifdef __linux__
			Check (i2p::privsep::ApplyLinuxSupervisorSandbox ().has_value ());
#endif
			Exercise (worker, home);
			Check (!std::filesystem::exists (root + "/absent"));
		}
		Check (!cleanupError);
		return 0;
	}
	catch (...)
	{
		std::fputs ("Offline mail protection fixture failed.\n", stderr);
		return 1;
	}
}
