/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TrustInventory.
 */

#ifndef I2PD_TRUST_INVENTORY_H
#define I2PD_TRUST_INVENTORY_H

#include <array>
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
			entry.current = i2p::crypto::X509TimeWindow (start, end, now);
			constexpr std::time_t warning = 30 * 24 * 3600;
			entry.expiresSoon = entry.current
				&& (now > (std::numeric_limits<std::time_t>::max) () - warning
					|| !i2p::crypto::X509TimeWindow (start, end, now + warning));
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

		void Add (const TrustEntry & entry)
		{
			++loaded;
			if (!entry.current || entry.expiresSoon || entry.fingerprint.empty ()) ++warnings;
			if (entries.size () < 512) entries.push_back (entry);
		}
	};
}

#endif
