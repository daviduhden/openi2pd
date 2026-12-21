/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TrustInventory.
 */

#ifndef I2PD_TRUST_INVENTORY_H
#define I2PD_TRUST_INVENTORY_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <cstddef>
#include <ctime>
#include <limits>
#include <string>
#include <vector>
#include <openssl/x509.h>
#include "Crypto.h"

namespace i2p::data
{
	/// Presentation data for a loaded anchor. Validity is advisory.
	/// No subject, file name, certificate or signing key escapes.
	struct TrustEntry
	{
		std::string fingerprint;
		bool current = false, expiresSoon = false;
		// Copy only public validity fields. Do not retain an X509
		// object, provider callback or key in an administrative row.
		std::shared_ptr<const ASN1_TIME> begins, ends;
		uint64_t expiryOrder = 0;

		void Refresh (std::time_t now) noexcept
		{
			current = i2p::crypto::X509TimeWindow (begins.get (), ends.get (), now);
			constexpr std::time_t warning = 30 * 24 * 3600;
			expiresSoon = current
				&& (now > (std::numeric_limits<std::time_t>::max) () - warning
					|| !i2p::crypto::X509TimeWindow (begins.get (), ends.get (), now + warning));
			expiryOrder = 0;
			if (!current) return;
			// X509TimeWindow has checked fixed-length UTC digits.
			const auto * digits = ASN1_STRING_get0_data (ends.get ());
			const bool shortYear = ASN1_STRING_type (ends.get ()) == V_ASN1_UTCTIME;
			if (shortYear) expiryOrder = digits[0] >= '5' ? 19 : 20;
			for (int i = 0; i < (shortYear ? 12 : 14); ++i)
				expiryOrder = expiryOrder * 10 + static_cast<unsigned> (digits[i] - '0');
		}

		static TrustEntry Observe (X509 * cert, std::time_t now = std::time (nullptr))
		{
			TrustEntry entry;
			if (!cert) return entry;
			std::array<unsigned char, EVP_MAX_MD_SIZE> digest {};
			unsigned int size = 0;
			if (X509_digest (cert, EVP_sha256 (), digest.data (), &size) == 1 && size == 32)
			{
				constexpr char hex[] = "0123456789abcdef";
				for (size_t i = 0; i < size; ++i)
				{
					entry.fingerprint += hex[digest[i] >> 4];
					entry.fingerprint += hex[digest[i] & 15];
				}
			}
			const auto * start = X509_get0_notBefore (cert);
			const auto * end = X509_get0_notAfter (cert);
			if (start) entry.begins.reset (ASN1_STRING_dup (start), ASN1_STRING_free);
			if (end) entry.ends.reset (ASN1_STRING_dup (end), ASN1_STRING_free);
			entry.Refresh (now);
			return entry;
		}
	};

	/// Summary of the last loader pass, never an authorization cache.
	/// Counts include retained family anchors beyond the detail cap.
	struct TrustInventory
	{
		bool attempted = false, complete = false;
		size_t loaded = 0, rejected = 0, revoked = 0, warnings = 0;
		std::vector<TrustEntry> entries;

		/// Refresh a detached copy without mutating loader state.
		void Refresh (std::time_t now = std::time (nullptr))
		{
			for (auto & entry : entries) entry.Refresh (now);
			warnings = static_cast<size_t> (std::count_if (entries.begin (), entries.end (), [] (const auto & item)
			{
				return !item.current || item.expiresSoon || item.fingerprint.empty ();
			}));
			std::sort (entries.begin (), entries.end (), [] (const auto & a, const auto & b)
			{
				if (a.expiryOrder != b.expiryOrder) return a.expiryOrder < b.expiryOrder;
				return a.fingerprint < b.fingerprint;
			});
		}

		void Add (const TrustEntry & entry)
		{
			++loaded;
			if (!entry.current || entry.expiresSoon || entry.fingerprint.empty ()) ++warnings;
			if (entries.size () < 512) entries.push_back (entry);
		}
	};
}

#endif
