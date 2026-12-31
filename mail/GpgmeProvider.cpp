/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded offline GPGME operations in the desktop mail worker.
 */

#include "OpenPgp.h"
#include "StoreAttachments.h"
#include "../applications/PrivateStorage.h"
#include <gpgme.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <ctime>
#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#endif
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace i2p::mail::pgp
{
namespace
{
	void Check (bool allowed) { Require (allowed, Reason::Protection); }

#ifdef _WIN32
	bool AsciiEqualIgnoreCase (std::string_view left, std::string_view right) noexcept
	{
		if (left.size () != right.size ()) return false;
		for (std::size_t i = 0; i < left.size (); ++i)
		{
			auto a = static_cast<unsigned char> (left[i]);
			auto b = static_cast<unsigned char> (right[i]);
			if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char> (a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char> (b - 'A' + 'a');
			if (a != b) return false;
		}
		return true;
	}
#endif

	void Success (gpgme_error_t error)
	{
		// Native diagnostics can contain names, user IDs and paths.
		Check (!error);
	}

	template <typename Pointer, auto Release>
	using Handle = std::unique_ptr<std::remove_pointer_t<Pointer>, decltype (Release)>;

	using Context = Handle<gpgme_ctx_t, &gpgme_release>;
	using Data = Handle<gpgme_data_t, &gpgme_data_release>;
	using PublicKey = Handle<gpgme_key_t, &gpgme_key_unref>;

	// The operation owns the input string for the entire synchronous call.
	Data Input (std::string_view bytes)
	{
		Require (!bytes.empty () && bytes.size () <= MaxMessage, Reason::TooLarge);
		gpgme_data_t data = nullptr;
		Success (gpgme_data_new_from_mem (&data, bytes.data (), bytes.size (), 0));
		Data owned (data, &gpgme_data_release);
		Success (gpgme_data_set_flag (data, "sensitive", "1"));
		return owned;
	}

	// Bound expansion at the provider sink, before any untrusted output
	// can enter a growing container. A failed operation exposes no prefix.
	class Output final
	{
#ifdef _WIN32
		using Size = gpgme_ssize_t;
#else
		using Size = ssize_t;
#endif
		static Size Write (void * handle, const void * buffer, size_t count) noexcept
		{
			auto & self = *static_cast<Output *> (handle);
			if (self.m_Failed || count > self.m_Limit - self.m_Bytes.size ())
			{
				self.m_Failed = true;
				errno = EFBIG;
				return static_cast<Size> (-1);
			}
			if (!count) return 0;
			try
			{
				self.m_Bytes.append (static_cast<const char *> (buffer), count);
				return static_cast<Size> (count);
			}
			catch (...)
			{
				self.m_Failed = true;
				errno = ENOMEM;
				return static_cast<Size> (-1);
			}
		}

		size_t m_Limit;
		bool m_Failed = false;
		std::string m_Bytes;
		gpgme_data_cbs m_Callbacks { nullptr, Write, nullptr, nullptr };
		Data m_Data { nullptr, &gpgme_data_release };

	public:
		explicit Output (size_t limit = MaxMessage) : m_Limit (limit)
		{
			m_Bytes.reserve (limit);
			gpgme_data_t data = nullptr;
			Success (gpgme_data_new_from_cbs (&data, &m_Callbacks, this));
			m_Data.reset (data);
			Success (gpgme_data_set_flag (data, "sensitive", "1"));
		}
		Output (const Output &) = delete;
		Output & operator= (const Output &) = delete;

		~Output ()
		{
			m_Data.reset ();
			if (!m_Bytes.empty ()) OPENSSL_cleanse (m_Bytes.data (), m_Bytes.size ());
		}

		gpgme_data_t Get () const noexcept { return m_Data.get (); }
		std::string Take ()
		{
			m_Data.reset ();
			Require (!m_Failed, Reason::TooLarge);
			Check (!m_Bytes.empty ());
			return std::move (m_Bytes);
		}
	};

	std::string Digest (gpgme_hash_algo_t algorithm)
	{
		switch (algorithm)
		{
		case GPGME_MD_SHA256: return "pgp-sha256";
		case GPGME_MD_SHA384: return "pgp-sha384";
		case GPGME_MD_SHA512: return "pgp-sha512";
		default: throw Failure { Reason::Protection };
		}
	}

	bool Trusted (gpgme_validity_t validity)
	{
		return validity == GPGME_VALIDITY_FULL || validity == GPGME_VALIDITY_ULTIMATE;
	}

	bool Active (gpgme_subkey_t key)
	{
		return key && key->fpr && Fingerprint (key->fpr)
			&& !key->invalid && !key->revoked && !key->expired && !key->disabled;
	}

	void ConfirmSigningKey (gpgme_key_t key, const char * fingerprint)
	{
		Check (key && key->protocol == GPGME_PROTOCOL_OpenPGP && !key->revoked && !key->invalid
			&& !key->expired && !key->disabled && Active (key->subkeys) && fingerprint && Fingerprint (fingerprint));
		for (auto part = key->subkeys; part; part = part->next)
			if (Active (part) && part->can_sign && !std::strcmp (part->fpr, fingerprint)) return;
		throw Failure { Reason::Protection };
	}

	// Key validity and mailbox trust are independent. Never accept a
	// display name, comment, substring or key ID as an account binding.
	std::optional<Key> Describe (gpgme_key_t key, std::string_view account)
	{
		Check (key && key->protocol == GPGME_PROTOCOL_OpenPGP && key->subkeys
			&& key->subkeys->fpr && Fingerprint (key->subkeys->fpr));
		Key summary;
		summary.fingerprint = key->subkeys->fpr;
		summary.revoked = key->revoked || key->subkeys->revoked;
		summary.expired = key->expired || key->subkeys->expired;
		summary.disabled = key->disabled || key->subkeys->disabled;
		summary.invalid = key->invalid || key->subkeys->invalid;
		if (account.empty ()) return summary;
		bool matches = false;
		for (auto uid = key->uids; uid; uid = uid->next)
		{
			if (!uid->uid || !uid->address || !MatchesMailbox (account, uid->uid, uid->address)) continue;
			matches = true;
			if (!uid->revoked && !uid->invalid && Trusted (uid->validity)) summary.trusted = true;
		}
		if (!matches) return { };
		if (summary.revoked || summary.expired || summary.disabled || summary.invalid)
			summary.trusted = false;
		if (!summary.trusted) return summary;
		for (auto part = key->subkeys; part; part = part->next)
		{
			if (!Active (part)) continue;
			if (part->can_encrypt && key->can_encrypt) summary.encrypt = true;
			if (part->can_sign && key->can_sign && part->secret) summary.sign = true;
		}
		return summary;
	}

	// The engine follows paths when it starts a new operation. Refuse
	// writable ancestors, aliases and account-local engine overrides.
	// An unrelated application running as the same user remains trusted.
	class Home final
	{
		workspace::PrivateDirectory m_Root, m_Directory;
#ifdef _WIN32
		std::string m_Account;
		std::stop_token m_Stop;
#endif
		std::string m_Path;

	public:
		Home (std::string_view root, std::string_view account, std::stop_token stop)
#ifdef _WIN32
			: m_Account (account), m_Stop (stop)
#endif
		{
			Check (Account (account) && root.size () <= 4096 - account.size () - 1);
			m_Root.Open (root, stop);
#ifdef _WIN32
			Check (i2p::app::IsAbsoluteLocalPath (root));
			m_Path = std::string (root) + "\\" + std::string (account);
			m_Directory.Open (m_Path, stop);
			// Use the validated normalised spelling (fixes mixed separators)
			// in the path handed to the provider engine.
			m_Path = m_Directory.Native ().Path ();
			auto containsAccount = [&]
			{
				std::vector<std::string> entries;
				Check (m_Root.Native ().List (entries) == i2p::app::StorageStatus::Ok);
				for (const auto & entry : entries)
					if (AsciiEqualIgnoreCase (entry, account)) return true;
				return false;
			};
			Check (containsAccount ());
#else
			m_Path = std::string (root) + "/" + std::string (account);
			m_Directory.Open (m_Path, stop);
			const int directory = ::openat (m_Root.Get (), ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
			Check (directory >= 0);
			auto entries = ::fdopendir (directory);
			if (!entries)
			{
				::close (directory);
				throw Failure { Reason::Protection };
			}
			auto close = i2p::modern::ScopeExit ([entries] { ::closedir (entries); });
			bool found = false;
			while (const auto * entry = ::readdir (entries))
			{
				Check (!stop.stop_requested ());
				if (entry->d_name == account)
				{
					found = true;
					break;
				}
			}
			Check (found);
#endif
			Validate ();
		}

		void Validate () const
		{
#ifndef _WIN32
			struct stat opened { }, current { };
			Check (::fstat (m_Directory.Get (), &opened) == 0 && ::lstat (m_Path.c_str (), &current) == 0
				&& workspace::AttachmentPolicy::Same (opened, current)
				&& workspace::AttachmentPolicy::Owned (current, ::geteuid ()));
			for (const auto * name : { "gpg.conf", "options", "common.conf", "gpg-agent.conf", "dirmngr.conf" })
				Check (::fstatat (m_Directory.Get (), name, &current, AT_SYMLINK_NOFOLLOW) == -1 && errno == ENOENT);
#else
			Check (!m_Stop.stop_requested () && m_Root.Native ().Recheck (m_Stop) == i2p::app::StorageStatus::Ok
				&& m_Directory.Native ().Recheck (m_Stop) == i2p::app::StorageStatus::Ok);
			std::vector<std::string> rootEntries;
			Check (m_Root.Native ().List (rootEntries) == i2p::app::StorageStatus::Ok
				&& std::ranges::any_of (rootEntries, [&] (const auto & entry)
					{ return AsciiEqualIgnoreCase (entry, m_Account); }));
			for (const auto * name : { "gpg.conf", "options", "common.conf", "gpg-agent.conf", "dirmngr.conf" })
			{
				bool exists = false;
				Check (m_Directory.Native ().Exists (name, exists) == i2p::app::StorageStatus::Ok && !exists);
			}
#endif
		}

		const char * Path () const noexcept { return m_Path.c_str (); }
	};

	// An older engine can ignore the offline flag. GnuPG 2.2 and
	// later 2.x have the dirmngr isolation used by this provider.
	bool SupportsOffline (const char * version)
	{
		if (!version || !std::string_view (version).starts_with ("2.")) return false;
		const auto end = version + std::strlen (version);
		unsigned minor = 0;
		const auto [ptr, error] = std::from_chars (version + 2, end, minor);
		return error == std::errc { } && ptr != end && *ptr == '.' && minor >= 2;
	}

	Context Initialize (const Home & home)
	{
		// Backports can retain the upstream version. Package recipes
		// must check the vendor revision before enabling that build.
#if defined(I2PD_GPGME_BACKPORT)
		constexpr auto minimum = "1.18.0";
		constexpr auto series = "1.";
#else
		constexpr auto minimum = "2.3.1";
		constexpr auto series = "2.";
#endif
		const auto version = gpgme_check_version (minimum);
		Check (version && std::string_view (version).starts_with (series));
		gpgme_ctx_t ctx = nullptr;
		Success (gpgme_new (&ctx));
		Context result (ctx, &gpgme_release);
		Success (gpgme_set_protocol (ctx, GPGME_PROTOCOL_OpenPGP));
		Success (gpgme_ctx_set_engine_info (ctx, GPGME_PROTOCOL_OpenPGP, nullptr, home.Path ()));
		auto engine = gpgme_ctx_get_engine_info (ctx);
		while (engine && engine->protocol != GPGME_PROTOCOL_OpenPGP) engine = engine->next;
#ifdef _WIN32
		const bool absoluteEngine = engine && engine->file_name && i2p::app::IsAbsoluteLocalPath (engine->file_name);
		const bool sameHome = engine && engine->home_dir && AsciiEqualIgnoreCase (engine->home_dir, home.Path ());
#else
		const bool absoluteEngine = engine && engine->file_name && engine->file_name[0] == '/';
		const bool sameHome = engine && engine->home_dir && !std::strcmp (engine->home_dir, home.Path ());
#endif
		Check (absoluteEngine && sameHome && SupportsOffline (engine->version));
		gpgme_set_offline (ctx, 1);
		gpgme_set_armor (ctx, 1);
		// Use a previously unlocked local key or fail. Never prompt
		// for a key passphrase on the TUI or a background terminal.
		Success (gpgme_set_pinentry_mode (ctx, GPGME_PINENTRY_MODE_ERROR));
		Success (gpgme_set_ctx_flag (ctx, "auto-key-locate", "clear,local"));
		Success (gpgme_set_ctx_flag (ctx, "auto-key-import", "0"));
		Success (gpgme_set_ctx_flag (ctx, "auto-key-retrieve", "0"));
		Success (gpgme_set_ctx_flag (ctx, "no-symkey-cache", "1"));
		Success (gpgme_set_keylist_mode (ctx, GPGME_KEYLIST_MODE_LOCAL));
		Check (gpgme_get_offline (ctx) && gpgme_get_armor (ctx)
			&& gpgme_get_pinentry_mode (ctx) == GPGME_PINENTRY_MODE_ERROR);
		return result;
	}

	struct Cancel
	{
		gpgme_ctx_t context;
		void operator() () const noexcept { (void)gpgme_cancel_async (context); }
	};

	class Local final : public Provider
	{
		Home m_Home;
		std::string m_Account;
#if defined(I2PD_HAVE_GPGME_IMPORT) && GPGME_VERSION_NUMBER >= 0x011800
		// The callback target outlives even a canceled engine.
		ImportPreview m_Preview;
#endif
		Context m_Context;
		std::stop_token m_Stop;
		std::stop_callback<Cancel> m_Cancel;

		gpgme_ctx_t Ready () const
		{
			Check (!m_Stop.stop_requested ());
			m_Home.Validate ();
			return m_Context.get ();
		}

		// The list summary expires at the next operation. Each key
		// has its own reference, including on early rejection.
		std::vector<PublicKey> List (const char * exact = nullptr, gpgme_data_t source = nullptr)
		{
			auto ctx = Ready ();
			const auto mode = GPGME_KEYLIST_MODE_LOCAL | (source ? 0u : GPGME_KEYLIST_MODE_WITH_SECRET);
			Success (gpgme_set_keylist_mode (ctx, mode));
			if (source)
				Success (gpgme_op_keylist_from_data_start (ctx, source, 0));
			else
				Success (gpgme_op_keylist_start (ctx, exact, 0));
			auto end = i2p::modern::ScopeExit ([ctx] { (void)gpgme_op_keylist_end (ctx); });
			std::vector<PublicKey> keys;
			for (;;)
			{
				Check (!m_Stop.stop_requested ());
				gpgme_key_t item = nullptr;
				const auto err = gpgme_op_keylist_next (ctx, &item);
				PublicKey held (item, &gpgme_key_unref);
				if (gpgme_err_code (err) == GPG_ERR_EOF) break;
				Success (err);
				Check (held && keys.size () < (source || exact ? 1u : MaxKeys));
				keys.emplace_back (std::move (held));
			}
			end.dismiss ();
			Success (gpgme_op_keylist_end (ctx));
			auto result = gpgme_op_keylist_result (ctx);
			Check (result && !result->truncated);
			return keys;
		}

		PublicKey Find (std::string_view fingerprint, bool primary = true)
		{
			Check (Fingerprint (fingerprint));
			const std::string pattern (fingerprint);
			auto keys = List (pattern.c_str ());
			Check (keys.size () == 1);
			auto key = std::move (keys.front ());
			Check (key->protocol == GPGME_PROTOCOL_OpenPGP && key->subkeys && key->subkeys->fpr
				&& Fingerprint (key->subkeys->fpr) && (!primary || fingerprint == key->subkeys->fpr));
			return key;
		}

		PublicKey Bound (const Binding & binding, bool signing)
		{
			Check (Account (binding.account) && (!signing || m_Account == binding.account));
			auto key = Find (binding.fingerprint);
			const auto summary = Describe (key.get (), binding.account);
			Check (summary && summary->Usable (signing));
			return key;
		}

		std::string CheckSigned (gpgme_key_t key, gpgme_sig_mode_t mode)
		{
			auto result = gpgme_op_sign_result (m_Context.get ());
			Check (result && !result->invalid_signers && result->signatures && !result->signatures->next
				&& result->signatures->type == mode);
			ConfirmSigningKey (key, result->signatures->fpr);
			return Digest (result->signatures->hash_algo);
		}

		Signature Verified (bool required)
		{
			auto result = gpgme_op_verify_result (m_Context.get ());
			Check (result != nullptr);
			const auto sig = result->signatures;
			if (!required && !sig) return { };
			// A valid signature can still have unknown owner trust.
			// Reject every adverse flag, ambiguous result and expired key.
			constexpr unsigned permitted = GPGME_SIGSUM_VALID | GPGME_SIGSUM_GREEN;
			Check (sig && !sig->next && !sig->status && !sig->wrong_key_usage && sig->fpr
				&& Fingerprint (sig->fpr) && sig->validity != GPGME_VALIDITY_NEVER
				&& !(static_cast<unsigned> (sig->summary) & ~permitted));
			const auto now = std::time (nullptr);
			Check (now > 0 && sig->timestamp && std::cmp_less_equal (sig->timestamp, now)
				&& (!sig->exp_timestamp || std::cmp_greater (sig->exp_timestamp, now)));
			// The next key listing invalidates all operation-result pointers.
			const std::string exact = sig->fpr;
			const auto digest = Digest (sig->hash_algo);
			const bool trusted = Trusted (sig->validity) && !sig->validity_reason
				&& (sig->summary & GPGME_SIGSUM_VALID);
			auto key = Find (exact, false);
			ConfirmSigningKey (key.get (), exact.c_str ());
			return { key->subkeys->fpr, digest, trusted };
		}

	public:
		Local (std::string_view root, std::string_view account, std::stop_token stop)
			: m_Home (root, account, stop), m_Account (account), m_Context (Initialize (m_Home)),
			  m_Stop (stop), m_Cancel (stop, Cancel { m_Context.get () })
		{
		}

		std::vector<Key> Keys (std::string_view account) override
		{
			Check (account.empty () || Account (account));
			std::vector<Key> result;
			for (const auto & key : List ())
			{
				auto summary = Describe (key.get (), account);
				if (!summary) continue;
				if (account != m_Account) summary->sign = false;
				result.emplace_back (std::move (*summary));
			}
			return result;
		}

		Key Inspect (std::string_view publicArmor) override
		{
			Check (PublicArmor (publicArmor));
			auto data = Input (publicArmor);
			const auto keys = List (nullptr, data.get ());
			Check (keys.size () == 1 && keys.front ()->uids && !keys.front ()->secret);
			auto key = keys.front ().get ();
			for (auto part = key->subkeys; part; part = part->next) Check (!part->secret);
			const auto result = Describe (key, { });
			Check (result && !result->invalid);
			return *result;
		}

		void Import (std::string_view publicArmor, std::string_view fingerprint) override
		{
#if defined(I2PD_HAVE_GPGME_IMPORT) && GPGME_VERSION_NUMBER >= 0x011800
			Check (Fingerprint (fingerprint));
			// A data listing uses import-show with --dry-run to
			// obtain IMPORT_RES. Require that summary before a
			// persistent write.
			{
				auto ctx = Ready ();
				m_Preview = { };
				Success (gpgme_set_ctx_flag (ctx, "full-status", "1"));
				gpgme_set_status_cb (ctx, [] (void * hook, const char * status, const char * args) noexcept
					-> gpgme_error_t
				{
					if (!status || !args) return gpgme_error (GPG_ERR_INV_VALUE);
					static_cast<ImportPreview *> (hook)->Observe (status, args);
					return 0;
				}, &m_Preview);
				const auto clear = i2p::modern::ScopeExit ([ctx]
				{
					gpgme_set_status_cb (ctx, nullptr, nullptr);
					(void)gpgme_set_ctx_flag (ctx, "full-status", "0");
				});
				Check (Inspect (publicArmor).fingerprint == fingerprint && m_Preview.Accepted ());
			}
			// GPGME 1.24 added import-options. The engine must
			// enforce only-pubkeys before it writes to the keyring.
			// Never retry without the filter on older engines.
			auto ctx = Ready ();
			Success (gpgme_set_ctx_flag (ctx, "import-options", "only-pubkeys,self-sigs-only"));
			auto data = Input (publicArmor);
			Success (gpgme_op_import (ctx, data.get ()));
			const auto result = gpgme_op_import_result (ctx);
			Check (result && result->considered == 1 && !result->no_user_id && !result->not_imported
				&& !result->skipped_new_keys && !result->skipped_v3_keys && !result->new_revocations && !result->secret_read
				&& !result->secret_imported && !result->secret_unchanged && result->imports
				&& !result->imports->next && !result->imports->result && !(result->imports->status & GPGME_IMPORT_SECRET)
				&& result->imports->fpr && fingerprint == result->imports->fpr);
			// A new key increments imported. Merging public updates
			// instead reports the individual changes. A repeat can
			// leave the certificate unchanged.
			const auto changes = (result->new_user_ids ? GPGME_IMPORT_UID : 0u)
				| (result->new_sub_keys ? GPGME_IMPORT_SUBKEY : 0u)
				| (result->new_signatures ? GPGME_IMPORT_SIG : 0u);
			const auto status = result->imports->status;
			if (status == GPGME_IMPORT_NEW)
				Check (result->imported == 1 && !result->unchanged && !changes);
			else
				Check (!result->imported && status == changes && result->unchanged == (changes ? 0 : 1));
#else
			(void)publicArmor;
			(void)fingerprint;
			throw Failure { Reason::Unsupported };
#endif
		}

		std::string Export (std::string_view fingerprint) override
		{
			auto key = Find (fingerprint);
			gpgme_key_t keys[] = { key.get (), nullptr };
			Output data (MaxKeyBytes);
			Success (gpgme_op_export_keys (Ready (), keys, GPGME_EXPORT_MODE_MINIMAL, data.Get ()));
			auto armor = data.Take ();
			Check (PublicArmor (armor) && Inspect (armor).fingerprint == fingerprint);
			return armor;
		}

		Detached Sign (std::string_view entity, const Binding & signer) override
		{
			auto key = Bound (signer, true);
			auto ctx = Ready ();
			gpgme_signers_clear (ctx);
			Success (gpgme_signers_add (ctx, key.get ()));
			auto clear = i2p::modern::ScopeExit ([ctx] { gpgme_signers_clear (ctx); });
			auto data = Input (entity);
			Output signature;
			Success (gpgme_op_sign (ctx, data.get (), signature.Get (), GPGME_SIG_MODE_DETACH));
			auto digest = CheckSigned (key.get (), GPGME_SIG_MODE_DETACH);
			return { signature.Take (), std::move (digest) };
		}

		std::string Encrypt (std::string_view entity, std::span<const Binding> recipients,
			const Binding * signer) override
		{
			Check (!recipients.empty () && recipients.size () <= MaxRecipients);
			std::vector<PublicKey> held;
			std::array<gpgme_key_t, MaxRecipients + 1> targets { };
			for (const auto & binding : recipients)
			{
				auto key = Bound (binding, false);
				// One primary key may carry several trusted mailbox UIDs.
				if (std::ranges::any_of (held, [&] (const auto & existing)
					{ return binding.fingerprint == existing->subkeys->fpr; })) continue;
				targets[held.size ()] = key.get ();
				held.emplace_back (std::move (key));
			}
			auto ctx = Ready ();
			auto data = Input (entity);
			Output ciphertext;
			// Suppress configured extra recipients, recipient IDs and
			// compression. Retain the engine's mandatory trust checks.
			constexpr auto flags = static_cast<gpgme_encrypt_flags_t> (GPGME_ENCRYPT_NO_ENCRYPT_TO
				| GPGME_ENCRYPT_THROW_KEYIDS | GPGME_ENCRYPT_NO_COMPRESS);
			gpgme_signers_clear (ctx);
			if (signer)
			{
				auto key = Bound (*signer, true);
				Success (gpgme_signers_add (ctx, key.get ()));
				auto clear = i2p::modern::ScopeExit ([ctx] { gpgme_signers_clear (ctx); });
				Success (gpgme_op_encrypt_sign (ctx, targets.data (), flags, data.get (), ciphertext.Get ()));
				(void)CheckSigned (key.get (), GPGME_SIG_MODE_NORMAL);
			}
			else
				Success (gpgme_op_encrypt (ctx, targets.data (), flags, data.get (), ciphertext.Get ()));
			const auto result = gpgme_op_encrypt_result (ctx);
			Check (result && !result->invalid_recipients);
			return ciphertext.Take ();
		}

		Signature Verify (std::string_view entity, std::string_view signature) override
		{
			auto data = Input (entity);
			auto detached = Input (signature);
			Success (gpgme_op_verify (Ready (), detached.get (), data.get (), nullptr));
			return Verified (true);
		}

		Opened Decrypt (std::string_view ciphertext) override
		{
			auto input = Input (ciphertext);
			Output plain;
			auto ctx = Ready ();
			Success (gpgme_op_decrypt_verify (ctx, input.get (), plain.Get ()));
			const auto result = gpgme_op_decrypt_result (ctx);
			Check (result && result->recipients && !result->wrong_key_usage
				&& !result->unsupported_algorithm && !result->legacy_cipher_nomdc);
			auto signature = Verified (false);
			return { plain.Take (), std::move (signature) };
		}
	};
}

std::unique_ptr<Provider> LocalProvider (std::string_view root, std::string_view account, std::stop_token stop)
{
	try
	{
		return std::make_unique<Local> (root, account, stop);
	}
	catch (...)
	{
		throw Failure { Reason::Protection };
	}
}
}
