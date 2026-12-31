/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Reseed.
 *
 * Implements network bootstrap from SU3-signed ZIP bundles, either
 * local files or HTTPS/Yggdrasil reseed servers with optional HTTP or
 * SOCKS proxies and redirects. SU3 headers, content and ZIP entries are
 * length-bounded, DSA-SHA1, RSA, ECDSA and Ed25519/RedDSA signatures are
 * checked against loaded certificates (verification defaults to enabled),
 * and accepted RouterInfos are imported with duplicate and expiry
 * filtering.
 *
 */

#include <array>
#include <string.h>
#include <chrono>
#include <charconv>
#include <algorithm>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <fstream>
#include <memory>
#include <sstream>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <boost/asio.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/algorithm/string.hpp>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/objects.h>
#include <openssl/x509.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ec.h>
#include <openssl/dsa.h>
#include <zlib.h>

#include "Crypto.h"
#if I2PD_HAVE_EVP_PKEY_BN_PARAM && !defined(LIBRESSL_VERSION_NUMBER)
#include <openssl/core_names.h>
#endif
#include "I2PEndian.h"
#include "Reseed.h"
#include "Modern.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include "FS.h"
#include "Log.h"
#include "Identity.h"
#include "NetDb.hpp"
#include "HTTP.h"
#include "util.h"
#include "Config.h"
#include "Socks5.h"

namespace i2p
{
namespace data
{
	const uint64_t MAX_RESEED_CONTENT_LENGTH = 8 * 1024 * 1024; // 8 MB signed SU3 content
	const uint32_t MAX_RESEED_FILE_SIZE = 1 * 1024 * 1024; // 1 MB per ZIP entry
	const uint64_t MAX_RESEED_UNCOMPRESSED_TOTAL = 32 * 1024 * 1024; // 32 MB total inflated data
	// HTTP headers, chunk framing and redirect bodies are small compared
	// with the signed payload. Refuse to buffer more than the SU3 cap plus
	// a small allowance so a malicious or broken reseed server cannot grow
	// the response string without bound.
	const size_t MAX_RESEED_HTTP_RESPONSE_SIZE = static_cast<size_t> (MAX_RESEED_CONTENT_LENGTH) + 1024 * 1024;

	namespace
	{
		// Administrative reasons are fixed tokens. Nothing that can carry a
		// credential (URL, proxy userinfo, configuration value) is ever
		// stored or logged as a reason.
		void SetReseedReason (std::string & target, std::string_view reason)
		{
			if (reason.size () > RESEED_MAX_ERROR_LENGTH) reason = reason.substr (0, RESEED_MAX_ERROR_LENGTH);
			target.assign (reason);
		}

		std::string AsciiLower (std::string_view value)
		{
			std::string result (value);
			for (char & ch : result)
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
			return result;
		}

		bool StartsWithIgnoreCase (std::string_view value, std::string_view prefix)
		{
			if (value.size () < prefix.size ()) return false;
			for (size_t i = 0; i < prefix.size (); ++i)
			{
				char a = value[i];
				char b = prefix[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a - 'A' + 'a');
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b - 'A' + 'a');
				if (a != b) return false;
			}
			return true;
		}

		std::string_view TrimAscii (std::string_view value)
		{
			size_t start = 0;
			while (start < value.size () && static_cast<unsigned char> (value[start]) <= 0x20) ++start;
			size_t end = value.size ();
			while (end > start && static_cast<unsigned char> (value[end - 1]) <= 0x20) --end;
			return value.substr (start, end - start);
		}

		bool HasUrlControlByte (std::string_view value)
		{
			for (unsigned char byte : value)
				if (byte <= 0x20 || byte >= 0x7f) return true;
			return false;
		}

		struct SimpleReseedUrl
		{
			std::string scheme, authority, path, query;
			bool hasQuery = false;
		};

		// Parse a full absolute URL without relying on the generic URL
		// splitter's host-only query edge. User information is either
		// rejected or removed, never retained in an authority.
		bool ParseSimpleReseedUrl (std::string_view text, SimpleReseedUrl & out, bool stripUserInfo)
		{
			out = { };
			if (text.empty () || HasUrlControlByte (text)) return false;
			const auto schemeEnd = text.find ("://");
			if (schemeEnd == std::string_view::npos || !schemeEnd) return false;
			const auto scheme = text.substr (0, schemeEnd);
			for (char ch : scheme)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (!((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')
						|| ch == '+' || ch == '-' || ch == '.'))
					return false;
			}
			out.scheme = AsciiLower (scheme);
			const auto authorityStart = schemeEnd + 3;
			auto authorityEnd = text.find_first_of ("/?#", authorityStart);
			if (authorityEnd == std::string_view::npos) authorityEnd = text.size ();
			auto authority = text.substr (authorityStart, authorityEnd - authorityStart);
			if (authority.empty ()) return false;
			const auto at = authority.rfind ('@');
			if (at != std::string_view::npos)
			{
				if (!stripUserInfo) return false;
				authority.remove_prefix (at + 1);
				if (authority.empty ()) return false;
			}
			out.authority.assign (authority);
			std::string_view remainder = text.substr (authorityEnd);
			const auto fragment = remainder.find ('#');
			if (fragment != std::string_view::npos) remainder = remainder.substr (0, fragment);
			const auto query = remainder.find ('?');
			if (query != std::string_view::npos)
			{
				out.hasQuery = true;
				out.path.assign (remainder.substr (0, query));
				out.query.assign (remainder.substr (query + 1));
			}
			else
				out.path.assign (remainder);
			if (out.path.empty ()) out.path = "/";
			return true;
		}

		std::string AuthorityHostLower (std::string_view authority)
		{
			const auto at = authority.rfind ('@');
			if (at != std::string_view::npos) authority.remove_prefix (at + 1);
			std::string_view host = authority;
			if (!host.empty () && host.front () == '[')
			{
				const auto close = host.find (']');
				host = close == std::string_view::npos ? host : host.substr (1, close - 1);
			}
			else
			{
				const auto colon = host.find (':');
				if (colon != std::string_view::npos) host = host.substr (0, colon);
			}
			return AsciiLower (host);
		}

		std::string NormalizeReseedSource (std::string_view source)
		{
			source = TrimAscii (source);
			if (source.empty () || HasUrlControlByte (source) || source.find ('#') != std::string_view::npos
				|| source.find ('?') != std::string_view::npos)
				return { };
			std::string result (source);
			if (result.back () != '/') result.push_back ('/');
			return result;
		}

		std::string BuildReseedRequestTarget (const SimpleReseedUrl & url)
		{
			std::string target = url.path.empty () ? "/" : url.path;
			if (url.hasQuery)
			{
				target.push_back ('?');
				target.append (url.query);
			}
			return target;
		}

		// A `netid` query parameter is a match only when its name is
		// complete: "?netid=2", "&netid=2" or a bare "netid" token. A raw
		// substring match rejects a URL whose other parameter or value merely
		// mentions it.
		bool HasReseedNetIdParameter (std::string_view url)
		{
			const auto query = url.find ('?');
			if (query == std::string_view::npos) return false;
			std::size_t pos = query + 1;
			while (pos <= url.size ())
			{
				auto end = url.find ('&', pos);
				if (end == std::string_view::npos) end = url.size ();
				const auto param = url.substr (pos, end - pos);
				const auto equals = param.find ('=');
				if ((equals == std::string_view::npos ? param : param.substr (0, equals)) == "netid") return true;
				if (end >= url.size ()) break;
				pos = end + 1;
			}
			return false;
		}

		// Sleeps for `delay` unless the stop token is signalled first. The
		// stop-aware wait prevents cancellation from waiting out the
		// historical 30-second retry interval.
		bool SleepUnlessStopped (std::chrono::milliseconds delay, const std::stop_token & token)
		{
			if (token.stop_requested ()) return false;
			std::mutex mutex;
			std::condition_variable_any cv;
			std::unique_lock<std::mutex> lock (mutex);
			// The stop-aware wait registers cancellation atomically with its
			// sleep. A separate notify callback can lose the stop notification
			// between checking the predicate and parking the thread.
			cv.wait_for (lock, token, delay, [] { return false; });
			return !token.stop_requested ();
		}

		// Runs one asynchronous operation with a hard deadline and
		// cooperative cancellation. `start` posts the operation and `cancel`
		// aborts it. Returns true only when the operation completed; on
		// timeout or stop the operation is aborted and every handler is
		// drained before the operands go out of scope, so the stream must
		// then be discarded.
		template <typename Start, typename Cancel>
		bool RunWithDeadline (boost::asio::io_context & service, std::chrono::milliseconds timeout,
			const std::stop_token & token, Start && start, Cancel && cancel)
		{
			if (token.stop_requested () || timeout <= std::chrono::milliseconds::zero ()) return false;
			boost::asio::steady_timer timer (service);
			bool expired = false;
			timer.expires_after (timeout);
			timer.async_wait (
				[&expired, &cancel] (const boost::system::error_code & ec)
				{
					if (ec) return; // cancelled by the completion path
					expired = true;
					cancel ();
				});
			std::stop_callback onStop (token,
				[&service, cancel]
				{
					// Cancel on the I/O thread: a socket is not a shared object,
					// so a stop request from the admin thread posts the abort.
					boost::asio::post (service, [cancel] { cancel (); });
				});
			start ();
			service.restart ();
			service.run ();
			// Drain the aborted timer handler before the timer is destroyed: it
			// captures locals of this frame.
			timer.cancel ();
			service.restart ();
			service.run ();
			return !expired && !token.stop_requested ();
		}

		// The published date follows the variable-length RouterIdentity. The
		// netDb applies its own store-validity policy; this check exists only
		// to count entries that the bundle carries already far too old, which
		// Java's reseeder skips instead of deleting cached peers.
		bool GetRouterInfoPublishedDate (const uint8_t * buf, int len, uint64_t & published)
		{
			if (!buf || len <= 0) return false;
			IdentityEx identity;
			if (!identity.FromBuffer (buf, len)) return false;
			const size_t offset = identity.GetFullLen ();
			if (offset + 8 > static_cast<size_t> (len)) return false;
			published = bufbe64toh (buf + offset);
			return true;
		}
	} // namespace

	bool IsReseedEnabled ()
	{
		bool disabled = false;
		if (!i2p::config::GetOption ("reseed.disable", disabled)) disabled = false;
		bool noReseed = false;
		if (!i2p::config::GetOption ("i2p.noReseed", noReseed)) noReseed = false;
		return !disabled && !noReseed;
	}

	std::string AppendReseedNetId (std::string url, int netId)
	{
		// The fragment is never sent to the server; appending after it would
		// put the parameter outside the query.
		const auto fragment = url.find ('#');
		if (fragment != std::string::npos) url.erase (fragment);
		if (HasReseedNetIdParameter (url)) return url;
		const bool separatorPresent = !url.empty () && (url.back () == '?' || url.back () == '&');
		if (!separatorPresent) url += url.find ('?') == std::string::npos ? '?' : '&';
		url += "netid=";
		url += std::to_string (netId);
		return url;
	}

	std::string RedactReseedProxyForLog (const std::string & proxy)
	{
		if (proxy.empty ()) return "";
		i2p::http::URL url;
		if (!url.parse (proxy) || url.host.empty ()) return "invalid";
		std::string out;
		if (!url.schema.empty ())
		{
			out = url.schema;
			out += "://";
		}
		out += url.ipv6 ? "[" + url.host + "]" : url.host;
		if (url.port) out += ":" + std::to_string (url.port);
		return out;
	}

	std::string ResolveReseedRedirect (std::string_view base, std::string_view location, bool & isHttps)
	{
		isHttps = false;
		auto reference = TrimAscii (location);
		if (reference.empty () || HasUrlControlByte (reference)) return { };
		if (const auto fragment = reference.find ('#'); fragment != std::string_view::npos)
			reference = reference.substr (0, fragment);
		if (reference.empty ()) return { };
		auto compose = [&] (const SimpleReseedUrl & target)
		{
			if (target.scheme != "http" && target.scheme != "https") return std::string { };
			const auto host = AuthorityHostLower (target.authority);
			if (host.empty ()) return std::string { };
			std::string result = target.scheme + "://" + target.authority + target.path;
			if (target.hasQuery)
			{
				result.push_back ('?');
				result.append (target.query);
			}
			isHttps = target.scheme == "https";
			return result;
		};
		if (reference.find ("://") != std::string_view::npos)
		{
			SimpleReseedUrl target;
			if (!ParseSimpleReseedUrl (reference, target, false)) return { };
			return compose (target);
		}
		SimpleReseedUrl parsedBase;
		if (!ParseSimpleReseedUrl (base, parsedBase, true)) return { };
		if (parsedBase.scheme != "http" && parsedBase.scheme != "https") return { };
		if (reference.starts_with ("//"))
		{
			SimpleReseedUrl target;
			const std::string combined = parsedBase.scheme + ":" + std::string (reference);
			if (!ParseSimpleReseedUrl (combined, target, false)) return { };
			return compose (target);
		}
		std::string targetPath;
		if (reference.starts_with ('/'))
			targetPath.assign (reference);
		else if (reference.starts_with ('?'))
			targetPath = parsedBase.path + std::string (reference);
		else
		{
			const auto slash = parsedBase.path.rfind ('/');
			const std::string_view directory = slash == std::string::npos
				? std::string_view ("/")
				: std::string_view (parsedBase.path).substr (0, slash + 1);
			targetPath.assign (directory);
			targetPath.append (reference);
		}
		SimpleReseedUrl target = parsedBase;
		const auto query = targetPath.find ('?');
		if (query != std::string::npos)
		{
			target.hasQuery = true;
			target.path.assign (targetPath.substr (0, query));
			target.query.assign (targetPath.substr (query + 1));
		}
		else
		{
			target.hasQuery = false;
			target.query.clear ();
			target.path = std::move (targetPath);
		}
		if (target.path.empty ()) target.path = "/";
		return compose (target);
	}

	Reseeder::Reseeder (std::shared_ptr<ReseedVerifier> verifier)
		: m_Verifier (std::move (verifier))
	{
	}

	std::optional<ReseedBatch> Reseeder::ExtractSigned (
		std::string signer, std::string_view publicKey, std::string bytes, bool fresh)
	{
		if (signer.empty () || signer.size () > 255 || publicKey.empty () || publicKey.size () > 1024 || bytes.empty ()
			|| bytes.size () > MAX_SIGNED_RESEED_BYTES)
			return { };
		const auto * cursor = reinterpret_cast<const unsigned char *> (publicKey.data ());
		const auto * end = cursor + publicKey.size ();
		std::shared_ptr<EVP_PKEY> key (
			d2i_PUBKEY (nullptr, &cursor, static_cast<long> (publicKey.size ())), EVP_PKEY_free);
		if (!key || cursor != end) return { };
		Reseeder worker;
		worker.m_Extraction.emplace ();
		worker.m_SigningKeys.emplace (std::move (signer), Anchor { { }, std::move (key) });
		std::istringstream input (std::move (bytes));
		auto result = worker.ProcessSU3Stream (input, { }, fresh);
		if (!result.error.empty ()) return { };
		return std::move (worker.m_Extraction);
	}

	Reseeder::~Reseeder () { }

	void Reseeder::SetFetchHookForTesting (
		std::function<std::string (const std::string & url, const std::stop_token & token)> hook)
	{
		m_FetchHook = std::move (hook);
	}

	void Reseeder::SetClockForTesting (std::function<uint64_t ()> nowMs)
	{
		m_ClockHook = std::move (nowMs);
	}

	void Reseeder::SetSourcesForTesting (std::vector<std::string> sources)
	{
		m_SourceOverride = std::move (sources);
		m_HasSourceOverride = true;
	}

	void Reseeder::SetNetDbForTesting (NetDb * database)
	{
		m_NetDbOverride = database;
	}

	uint64_t Reseeder::NowMilliseconds () const
	{
		return m_ClockHook ? m_ClockHook () : i2p::util::GetMillisecondsSinceEpoch ();
	}

	std::chrono::milliseconds Reseeder::PhaseBudget (std::chrono::steady_clock::time_point hostDeadline) const
	{
		const auto now = std::chrono::steady_clock::now ();
		if (now >= hostDeadline) return std::chrono::milliseconds::zero ();
		const auto left = std::chrono::duration_cast<std::chrono::milliseconds> (hostDeadline - now);
		const auto phase = std::chrono::duration_cast<std::chrono::milliseconds> (RESEED_PHASE_TIMEOUT);
		return left < phase ? left : phase;
	}

	NetDb & Reseeder::TargetNetDb () const
	{
		return m_NetDbOverride ? *m_NetDbOverride : i2p::data::netdb;
	}

	/*
	 @brief tries to bootstrap into I2P network (from local files and servers, with respect of options)
	 */
	ReseedResult Reseeder::Bootstrap (const std::stop_token & token)
	{
		ReseedResult result;
		if (!IsReseedEnabled ())
		{
			SetReseedReason (result.error, "disabled");
			LogPrint (eLogWarning, "Reseed: Reseed is disabled by configuration");
			return result;
		}

		std::string su3FileName;
		i2p::config::GetOption ("reseed.file", su3FileName);
		std::string zipFileName;
		i2p::config::GetOption ("reseed.zipfile", zipFileName);

		if (su3FileName.length () > 0) // bootstrap from SU3 file or URL
		{
			if (StartsWithIgnoreCase (su3FileName, "https://"))
			{
				// Proposal 147 network-ID cross-check for a single SU3 URL.
				result = ReseedFromSU3Url (AppendReseedNetId (su3FileName, i2p::context.GetNetID ()), true, token);
			}
			else
				result = ReadSU3File (su3FileName.c_str ());
			if (result.imported <= 0) LogPrint (eLogWarning, "Reseed: Configured SU3 import failed");
			return result;
		}
		if (zipFileName.length () > 0) // bootstrap from ZIP file
		{
			result = ReadZIPFile (zipFileName.c_str ());
			if (result.imported <= 0) LogPrint (eLogWarning, "Reseed: Configured archive import failed");
			return result;
		}

		// Bootstrap retry budget: each pass draws a bounded number of servers
		// (ReseedFromServers), and the outer loop repeats only while a retry
		// can still help. It stops on success, on an explicit stop request,
		// when no server is configured, or when RESEED_GIVEUP_TIMEOUT of
		// monotonic time has elapsed. The budget is monotonic, so a
		// wall-clock jump cannot stretch it, and every wait goes through
		// SleepUnlessStopped() so a cancellation never waits out the
		// interval. bootstrap from reseed servers
		const auto start = i2p::util::GetMonotonicSeconds ();
		for (;;)
		{
			if (token.stop_requested ())
			{
				result.cancelled = true;
				SetReseedReason (result.error, "cancelled");
				return result;
			}
			auto pass = ReseedFromServers (token);
			result.imported += pass.imported;
			result.skippedStale += pass.skippedStale;
			result.servers += pass.servers;
			if (pass.imported > 0)
			{
				result.cancelled = false;
				result.error.clear ();
				break;
			}
			result.cancelled = pass.cancelled;
			SetReseedReason (result.error, pass.error.empty () ? "no server" : pass.error);
			if (pass.cancelled || pass.noServers) break; // a retry cannot help
			if (i2p::util::GetMonotonicSeconds () >= start + RESEED_GIVEUP_TIMEOUT) break; // give up
			LogPrint (eLogWarning, "Reseed: Failed to reseed from servers. Waiting for ", RESEED_WAITING_INTERVAL,
				" seconds");
			if (!SleepUnlessStopped (std::chrono::seconds (RESEED_WAITING_INTERVAL), token))
			{
				result.cancelled = true;
				SetReseedReason (result.error, "cancelled");
				break;
			}
		}
		if (result.imported <= 0) LogPrint (eLogWarning, "Reseed: Failed to reseed from servers. Give up");
		return result;
	}

	/*
	 * @brief Download and verify one round of SU3 bundles from randomly
	 *        chosen reseed servers.
	 * @param token stop token; honoured before every download and before
	 *              any further store.
	 * @return imported and skipped-stale RouterInfo counts, the
	 *         number of servers that contributed at least one entry, and a
	 *         non-secret reason token when the round failed or was
	 *         cancelled. Credentials and URLs are never placed in that
	 *         reason.
	 *
	 * At most MAX_NUM_RESEED_ATTEMPTS servers are tried per round and each
	 * list entry is removed after its attempt, so a retry never
	 * re-downloads the same bundle. The round returns as soon as
	 * MIN_RESEED_ROUTER_INFOS descriptors were accepted from
	 * MIN_RESEED_SERVERS independent hosts (Java's threshold); otherwise
	 * it keeps trying until the attempts are exhausted and still reports
	 * whatever was imported.
	 */
	ReseedResult Reseeder::ReseedFromServers (const std::stop_token & token)
	{
		ReseedResult result;
		std::vector<std::string> httpsReseedHostList;
		std::vector<std::string> yggReseedHostList;
		if (m_HasSourceOverride)
		{
			httpsReseedHostList = m_SourceOverride;
		}
		else
		{
			bool ipv6;
			i2p::config::GetOption ("ipv6", ipv6);
			bool ipv4;
			i2p::config::GetOption ("ipv4", ipv4);
			bool yggdrasil;
			i2p::config::GetOption ("meshnets.yggdrasil", yggdrasil);

			if (ipv4 || ipv6)
			{
				std::string reseedURLs;
				i2p::config::GetOption ("reseed.urls", reseedURLs);
				if (!reseedURLs.empty ())
					boost::split (httpsReseedHostList, reseedURLs, boost::is_any_of (","), boost::token_compress_on);
			}

			if (yggdrasil && !i2p::util::net::GetYggdrasilAddress ().is_unspecified ())
			{
				LogPrint (eLogInfo, "Reseed: Yggdrasil is supported");
				std::string yggReseedURLs;
				i2p::config::GetOption ("reseed.yggurls", yggReseedURLs);
				if (!yggReseedURLs.empty ())
					boost::split (yggReseedHostList, yggReseedURLs, boost::is_any_of (","), boost::token_compress_on);
			}
		}

		const auto normalizeSources = [] (std::vector<std::string> & list)
		{
			std::vector<std::string> normalized;
			normalized.reserve (list.size ());
			for (const auto & candidate : list)
			{
				auto source = NormalizeReseedSource (candidate);
				if (!source.empty () && std::find (normalized.begin (), normalized.end (), source) == normalized.end ())
					normalized.push_back (std::move (source));
			}
			list.swap (normalized);
		};
		normalizeSources (httpsReseedHostList);
		normalizeSources (yggReseedHostList);

		if (httpsReseedHostList.empty () && yggReseedHostList.empty ())
		{
			LogPrint (eLogWarning, "Reseed: No reseed servers specified");
			result.noServers = true;
			SetReseedReason (result.error, "no server");
			return result;
		}

		int numReseeds = static_cast<int> (httpsReseedHostList.size () + yggReseedHostList.size ());
		int reseedAttempts = std::min (numReseeds, MAX_NUM_RESEED_ATTEMPTS);
		if (reseedAttempts)
		{
			std::mt19937 rng (i2p::util::GetRngSeed ());
			for (int i = 0; i < reseedAttempts; i++)
			{
				if (token.stop_requested ())
				{
					result.cancelled = true;
					SetReseedReason (result.error, "cancelled");
					return result;
				}
				if (!numReseeds) break;
				auto ind = rng () % numReseeds;
				bool isHttps = ind < httpsReseedHostList.size ();
				std::string reseedBase
					= isHttps ? httpsReseedHostList[ind] : yggReseedHostList[ind - httpsReseedHostList.size ()];
				std::string reseedUrl = reseedBase + "i2pseeds.su3";
				// Proposal 147: tell the reseed server which network we serve.
				reseedUrl = AppendReseedNetId (reseedUrl, i2p::context.GetNetID ());
				auto pass = ReseedFromSU3Url (reseedUrl, isHttps, token);
				result.imported += pass.imported;
				result.skippedStale += pass.skippedStale;
				bool removed = false;
				if (pass.imported > 0)
				{
					// Java keeps downloading until it has enough router infos
					// from at least two independent servers. Treat alternate
					// URLs on the same host as one server and drop them after a
					// success so a mirror alias cannot satisfy the threshold.
					result.servers++;
					SimpleReseedUrl parsedBase;
					const std::string host = ParseSimpleReseedUrl (reseedBase, parsedBase, true)
						? AuthorityHostLower (parsedBase.authority)
						: std::string { };
					if (!host.empty ())
					{
						const auto removeHost = [&host] (std::vector<std::string> & list)
						{
							std::erase_if (list,
								[&host] (const std::string & candidate)
								{
									SimpleReseedUrl parsed;
									return ParseSimpleReseedUrl (candidate, parsed, true)
										&& AuthorityHostLower (parsed.authority) == host;
								});
						};
						removeHost (httpsReseedHostList);
						removeHost (yggReseedHostList);
						numReseeds = static_cast<int> (httpsReseedHostList.size () + yggReseedHostList.size ());
						removed = true;
					}
					if (result.imported >= MIN_RESEED_ROUTER_INFOS && result.servers >= MIN_RESEED_SERVERS)
					{
						LogPrint (
							eLogInfo, "Reseed: ", result.imported, " router infos from ", result.servers, " servers");
						return result;
					}
				}
				else if (!pass.error.empty ())
					SetReseedReason (result.error, pass.error);
				if (pass.cancelled)
				{
					result.cancelled = true;
					SetReseedReason (result.error, "cancelled");
					return result;
				}

				if (!removed)
				{
					if (isHttps)
						httpsReseedHostList.erase (httpsReseedHostList.begin () + ind);
					else
						yggReseedHostList.erase (yggReseedHostList.begin () + (ind - httpsReseedHostList.size ()));
					numReseeds--;
				}
				if (!numReseeds) break;
			}
		}
		if (result.imported > 0)
		{
			LogPrint (eLogInfo, "Reseed: ", result.imported, " router infos from ", result.servers, " servers");
			return result;
		}
		LogPrint (
			eLogWarning, "Reseed: Failed to reseed from ", numReseeds, " servers after ", reseedAttempts, " attempts");
		if (result.error.empty ()) SetReseedReason (result.error, "no server");
		return result;
	}

	/*
	 * @brief bootstrap from HTTPS URL with SU3 file
	 * @param url absolute SU3 or directory URL, with the Proposal 147
	 * `netid` query parameter already appended by the caller; it is
	 * passed to the configured fetch hook or to the matching transport.
	 * @param isHttps selects the HTTPS transport; false uses the
	 * Yggdrasil-internal request path for the same URL.
	 * @param token stop token honoured during the download and import,
	 * which reports a cancelled result rather than a transport error.
	 * @return imported and skipped entry counts
	 */
	ReseedResult Reseeder::ReseedFromSU3Url (const std::string & url, bool isHttps, const std::stop_token & token)
	{
		ReseedResult result;
		LogPrint (eLogInfo, "Reseed: Downloading SU3 bundle");
		std::string su3;
		if (m_FetchHook)
			su3 = m_FetchHook (url, token);
		else
			su3 = isHttps ? HttpsRequest (url, 0, token) : YggdrasilRequest (url, 0, token);
		if (su3.empty ())
		{
			if (token.stop_requested ())
			{
				result.cancelled = true;
				SetReseedReason (result.error, "cancelled");
			}
			else
				SetReseedReason (result.error, m_LastTransportError.empty () ? "download" : m_LastTransportError);
			LogPrint (eLogWarning, "Reseed: SU3 download failed");
			return result;
		}
		std::stringstream s (su3);
		return ProcessSU3Stream (s, token, true);
	}

	int Reseeder::ProcessSU3File (const char * filename)
	{
		return ReadSU3File (filename).imported;
	}

	int Reseeder::ProcessZIPFile (const char * filename)
	{
		return ReadZIPFile (filename).imported;
	}

	// The operator owns the data directory. Open one fixed leaf,
	// verify the opened object, and retain no file across imports.
	static bool ReadReseedLeaf (const std::filesystem::path & path, std::string & bytes, size_t limit,
		std::chrono::steady_clock::time_point deadline, const std::stop_token & token, bool * tooLarge = nullptr)
	{
		if (tooLarge) *tooLarge = false;
#ifdef _WIN32
		const auto handle = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (handle == INVALID_HANDLE_VALUE) return false;
		auto closeFile = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
		BY_HANDLE_FILE_INFORMATION info { };
		if (GetFileType (handle) != FILE_TYPE_DISK || !GetFileInformationByHandle (handle, &info)
			|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			|| info.nNumberOfLinks != 1)
			return false;
		if (info.nFileSizeHigh || info.nFileSizeLow > limit)
		{
			if (tooLarge) *tooLarge = true;
			return false;
		}
		if (!info.nFileSizeLow) return false;
		bytes.resize (info.nFileSizeLow);
#else
		int flags = O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW;
#ifdef O_NOCTTY
		flags |= O_NOCTTY;
#endif
		const int fd = open (path.c_str (), flags);
		if (fd < 0) return false;
		auto closeFile = i2p::modern::ScopeExit ([fd] { close (fd); });
		struct stat info { };
		if (fstat (fd, &info) || !S_ISREG (info.st_mode) || info.st_nlink != 1) return false;
		if (info.st_size <= 0) return false;
		if (static_cast<uint64_t> (info.st_size) > limit)
		{
			if (tooLarge) *tooLarge = true;
			return false;
		}
		bytes.resize (static_cast<size_t> (info.st_size));
#endif
		for (size_t pos = 0; pos < bytes.size ();)
		{
			if (token.stop_requested () || std::chrono::steady_clock::now () >= deadline) return false;
			const auto size = (std::min<size_t>)(16384, bytes.size () - pos);
#ifdef _WIN32
			DWORD count = 0;
			if (!ReadFile (handle, bytes.data () + pos, static_cast<DWORD> (size), &count, nullptr) || !count)
				return false;
#else
			const auto count = read (fd, bytes.data () + pos, size);
			if (count <= 0) return false;
#endif
			pos += static_cast<size_t> (count);
		}
		return std::chrono::steady_clock::now () < deadline;
	}

	ReseedResult Reseeder::ImportLocal (ReseedSource source, std::string bytes, const std::stop_token & token)
	{
		ReseedResult result;
		if (token.stop_requested ())
		{
			result.cancelled = true;
			result.error = "cancelled";
			return result;
		}
		if (source == ReseedSource::Inbox && bytes.empty ())
		{
			const auto path = std::filesystem::path (i2p::fs::GetDataDir ()) / "i2preseed.su3";
			if (!ReadReseedLeaf (path, bytes, MAX_LOCAL_RESEED_BYTES,
					std::chrono::steady_clock::now () + std::chrono::seconds (20), token))
			{
				result.cancelled = token.stop_requested ();
				result.error = result.cancelled ? "cancelled" : "file";
				return result;
			}
		}
		else if (source != ReseedSource::Document || bytes.empty () || bytes.size () > MAX_LOCAL_RESEED_BYTES)
		{
			result.error = "bounds";
			return result;
		}
		std::istringstream input (std::move (bytes));
		return ProcessSU3Stream (input, token, true);
	}

	ReseedResult Reseeder::ReadSU3File (const char * filename)
	{
		ReseedResult result;
		if (!filename || !*filename)
		{
			SetReseedReason (result.error, "file");
			return result;
		}
		// Header parsing, authentication and ZIP extraction must all
		// observe the same snapshot even if a local file changes. Open
		// one fixed regular leaf rather than reopening a pathname.
		std::string bytes;
		bool tooLarge = false;
		if (!ReadReseedLeaf (std::filesystem::path (filename), bytes, MAX_SIGNED_RESEED_BYTES,
				std::chrono::steady_clock::now () + std::chrono::seconds (20), std::stop_token { }, &tooLarge))
		{
			if (tooLarge)
				SetReseedReason (result.error, "bounds");
			else
			{
				LogPrint (eLogCritical, "Reseed: Can't read SU3 file");
				SetReseedReason (result.error, "file");
			}
			return result;
		}
		std::istringstream snapshot (std::move (bytes));
		return ProcessSU3Stream (snapshot, std::stop_token { });
	}

	ReseedResult Reseeder::ReadZIPFile (const char * filename)
	{
		ReseedResult result;
		if (m_Verifier)
		{
			result.error = "signature";
			return result;
		}
		std::ifstream s (filename, std::ifstream::binary);
		if (s.is_open ())
		{
			s.seekg (0, std::ios::end);
			auto len = s.tellg ();
			s.seekg (0, std::ios::beg);
			if (len < 0)
			{
				SetReseedReason (result.error, "file");
				return result;
			}
			return ProcessZIPStream (s, static_cast<uint64_t> (len), std::stop_token { });
		}
		LogPrint (eLogCritical, "Reseed: Can't open archive file");
		SetReseedReason (result.error, "file");
		return result;
	}

	const char SU3_MAGIC_NUMBER[] = "I2Psu3";

	namespace
	{
		size_t GetSU3SignatureLength (SigningKeyType type)
		{
			switch (type)
			{
			case SIGNING_KEY_TYPE_DSA_SHA1: return 40;
			case SIGNING_KEY_TYPE_ECDSA_SHA256_P256: return 64;
			case SIGNING_KEY_TYPE_ECDSA_SHA384_P384: return 96;
			case SIGNING_KEY_TYPE_ECDSA_SHA512_P521: return 132;
			case SIGNING_KEY_TYPE_RSA_SHA256_2048: return 256;
			case SIGNING_KEY_TYPE_RSA_SHA384_3072: return 384;
			case SIGNING_KEY_TYPE_RSA_SHA512_4096: return 512;
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph:
			case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519: return 64;
			case SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256: return 64;
			case SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512: return 128;
			default: return 0;
			}
		}

		// SU3File hashes the header and content, then verifies the signature
		// over that digest. DSA uses SHA-1 and raw r||s (NONEwithDSA in Java),
		// RSA uses raw PKCS#1 v1.5 (NONEwithRSA in Java), and EdDSA verifies
		// the digest bytes directly.
		const EVP_MD * GetSU3Digest (SigningKeyType type)
		{
			switch (type)
			{
			case SIGNING_KEY_TYPE_DSA_SHA1: return EVP_sha1 ();
			case SIGNING_KEY_TYPE_ECDSA_SHA256_P256:
			case SIGNING_KEY_TYPE_RSA_SHA256_2048: return EVP_sha256 ();
			case SIGNING_KEY_TYPE_ECDSA_SHA384_P384:
			case SIGNING_KEY_TYPE_RSA_SHA384_3072: return EVP_sha384 ();
			case SIGNING_KEY_TYPE_ECDSA_SHA512_P521:
			case SIGNING_KEY_TYPE_RSA_SHA512_4096:
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph:
			case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519: return EVP_sha512 ();
			default: return nullptr;
			}
		}

		int SU3Curve (SigningKeyType type)
		{
			switch (type)
			{
			case SIGNING_KEY_TYPE_ECDSA_SHA256_P256: return NID_X9_62_prime256v1;
			case SIGNING_KEY_TYPE_ECDSA_SHA384_P384: return NID_secp384r1;
			case SIGNING_KEY_TYPE_ECDSA_SHA512_P521: return NID_secp521r1;
			default: return NID_undef;
			}
		}

		// Java signs the precomputed digest. Convert fixed-width r||s
		// to DER without rehashing or accepting a different curve.
		bool VerifySU3EC (EVP_PKEY * key, int curve, const EVP_MD * md, const uint8_t * signature, int width,
			const uint8_t * digest, unsigned int length)
		{
			if (EVP_PKEY_base_id (key) != EVP_PKEY_EC) return false;
#ifdef LIBRESSL_VERSION_NUMBER
			const auto ec = EVP_PKEY_get0_EC_KEY (key);
			const auto group = ec ? EC_KEY_get0_group (ec) : nullptr;
			if (!group || EC_GROUP_get_curve_name (group) != curve) return false;
#else
			char group[80] { };
			if (EVP_PKEY_get_group_name (key, group, sizeof (group), nullptr) != 1 || OBJ_txt2nid (group) != curve)
				return false;
#endif
			std::unique_ptr<ECDSA_SIG, decltype (&ECDSA_SIG_free)> pair (ECDSA_SIG_new (), ECDSA_SIG_free);
			std::unique_ptr<BIGNUM, decltype (&BN_free)> r (BN_bin2bn (signature, width, nullptr), BN_free);
			std::unique_ptr<BIGNUM, decltype (&BN_free)> s (BN_bin2bn (signature + width, width, nullptr), BN_free);
			if (!pair || !r || !s || ECDSA_SIG_set0 (pair.get (), r.get (), s.get ()) != 1) return false;
			r.release ();
			s.release ();
			const int size = i2d_ECDSA_SIG (pair.get (), nullptr);
			if (size <= 0) return false;
			std::vector<uint8_t> der (static_cast<size_t> (size));
			auto out = der.data ();
			if (i2d_ECDSA_SIG (pair.get (), &out) != size) return false;
			std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> ctx (
				EVP_PKEY_CTX_new (key, nullptr), EVP_PKEY_CTX_free);
			return ctx && EVP_PKEY_verify_init (ctx.get ()) == 1 && EVP_PKEY_CTX_set_signature_md (ctx.get (), md) > 0
				&& EVP_PKEY_verify (ctx.get (), der.data (), der.size (), digest, length) == 1;
		}

		bool IsSU3DSAType (SigningKeyType type)
		{
			return type == SIGNING_KEY_TYPE_DSA_SHA1;
		}

		// Java signs the precomputed SHA-1 digest with NONEwithDSA and stores
		// fixed-width r||s. Convert that big-endian pair to canonical DER and
		// verify only the supplied digest with the certificate's DSA key. If
		// the provider cannot perform DSA/SHA-1 verification, this returns
		// false and the SU3 is rejected.
		bool VerifySU3DSA (EVP_PKEY * key, const EVP_MD * md, const uint8_t * signature, int width,
			const uint8_t * digest, unsigned int length)
		{
			if (!key || !signature || !md || !digest || width != static_cast<int> (i2p::crypto::DSA_SIGNATURE_LENGTH / 2)
				|| length != 20 || EVP_PKEY_base_id (key) != EVP_PKEY_DSA)
				return false;
			std::unique_ptr<DSA_SIG, decltype (&DSA_SIG_free)> pair (DSA_SIG_new (), DSA_SIG_free);
			std::unique_ptr<BIGNUM, decltype (&BN_free)> r (BN_bin2bn (signature, width, nullptr), BN_free);
			std::unique_ptr<BIGNUM, decltype (&BN_free)> s (BN_bin2bn (signature + width, width, nullptr), BN_free);
			if (!pair || !r || !s || DSA_SIG_set0 (pair.get (), r.get (), s.get ()) != 1) return false;
			r.release ();
			s.release ();
			const int size = i2d_DSA_SIG (pair.get (), nullptr);
			if (size <= 0) return false;
			std::vector<uint8_t> der (static_cast<size_t> (size));
			auto out = der.data ();
			if (i2d_DSA_SIG (pair.get (), &out) != size) return false;
			std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> ctx (
				EVP_PKEY_CTX_new (key, nullptr), EVP_PKEY_CTX_free);
			return ctx && EVP_PKEY_verify_init (ctx.get ()) == 1 && EVP_PKEY_CTX_set_signature_md (ctx.get (), md) > 0
				&& EVP_PKEY_verify (ctx.get (), der.data (), der.size (), digest, length) == 1;
		}

		bool IsSU3EdDSAType (SigningKeyType type)
		{
			return type == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 || type == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph
				|| type == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		}

		bool IsSU3RSAType (SigningKeyType type)
		{
			return type == SIGNING_KEY_TYPE_RSA_SHA256_2048 || type == SIGNING_KEY_TYPE_RSA_SHA384_3072
				|| type == SIGNING_KEY_TYPE_RSA_SHA512_4096;
		}

	} // namespace

	ReseedResult Reseeder::ProcessSU3Stream (std::istream & s, const std::stop_token & token, bool requireFresh)
	{
		auto failure = [] (std::string_view reason)
		{
			ReseedResult result;
			SetReseedReason (result.error, reason);
			return result;
		};
		auto readExact = [&s] (void * buffer, size_t size) -> bool
		{
			s.read (static_cast<char *> (buffer), static_cast<std::streamsize> (size));
			return s.good () && static_cast<size_t> (s.gcount ()) == size;
		};
		auto skip = [&s] (std::streamoff size) -> bool
		{
			s.seekg (size, std::ios::cur);
			return s.good ();
		};

		if (token.stop_requested ()) return failure ("cancelled");

		// SU3File.java: six-byte magic, one unused byte, then the file
		// version.
		constexpr size_t SU3_MAGIC_LENGTH = 6;
		char magicNumber[SU3_MAGIC_LENGTH];
		if (!readExact (magicNumber, sizeof (magicNumber))
			|| memcmp (magicNumber, SU3_MAGIC_NUMBER, sizeof (magicNumber)) != 0)
		{
			LogPrint (eLogError, "Reseed: Unexpected or truncated SU3 header");
			return failure ("protocol");
		}
		if (!skip (1)) return failure ("protocol"); // unused
		uint8_t fileVersion = 0;
		if (!readExact (&fileVersion, sizeof (fileVersion)) || fileVersion != 0)
		{
			LogPrint (eLogError, "Reseed: Unsupported SU3 file version ", (int)fileVersion);
			return failure ("protocol");
		}
		uint16_t signatureTypeRaw = 0, signatureLengthRaw = 0;
		if (!readExact (&signatureTypeRaw, sizeof (signatureTypeRaw))
			|| !readExact (&signatureLengthRaw, sizeof (signatureLengthRaw)))
			return failure ("protocol");
		SigningKeyType signatureType = static_cast<SigningKeyType> (be16toh (signatureTypeRaw));
		uint16_t signatureLength = be16toh (signatureLengthRaw);
		const size_t expectedSignatureLength = GetSU3SignatureLength (signatureType);
		if (!expectedSignatureLength || signatureLength != expectedSignatureLength)
		{
			LogPrint (
				eLogError, "Reseed: Invalid SU3 signature type/length ", (int)signatureType, "/", signatureLength);
			return failure ("protocol");
		}
		if (!skip (1)) return failure ("protocol"); // unused
		uint8_t versionLength = 0;
		if (!readExact (&versionLength, sizeof (versionLength))) return failure ("protocol");
		if (versionLength < 16)
		{
			LogPrint (eLogError, "Reseed: SU3 version field too short: ", (int)versionLength);
			return failure ("protocol");
		}
		if (!skip (1)) return failure ("protocol"); // unused
		uint8_t signerIDLength = 0;
		if (!readExact (&signerIDLength, sizeof (signerIDLength))) return failure ("protocol");
		if (!signerIDLength)
		{
			LogPrint (eLogError, "Reseed: SU3 signer ID is empty");
			return failure ("protocol");
		}
		uint64_t contentLengthRaw = 0;
		if (!readExact (&contentLengthRaw, sizeof (contentLengthRaw))) return failure ("protocol");
		uint64_t contentLength = be64toh (contentLengthRaw);
		if (!contentLength)
		{
			LogPrint (eLogError, "Reseed: SU3 content is empty");
			return failure ("protocol");
		}
		if (contentLength > MAX_RESEED_CONTENT_LENGTH)
		{
			LogPrint (eLogError, "Reseed: SU3 content length too large: ", contentLength);
			return failure ("bounds");
		}
		if (!skip (1)) return failure ("protocol"); // unused
		uint8_t fileType = 0;
		if (!readExact (&fileType, sizeof (fileType))) return failure ("protocol");
		if (fileType != 0x00) // zip file
		{
			LogPrint (eLogError, "Reseed: Can't handle file type ", (int)fileType);
			return failure ("protocol");
		}
		if (!skip (1)) return failure ("protocol"); // unused
		uint8_t contentType = 0;
		if (!readExact (&contentType, sizeof (contentType))) return failure ("protocol");
		if (contentType != 0x03) // reseed data
		{
			LogPrint (eLogError, "Reseed: Unexpected content type ", (int)contentType);
			return failure ("protocol");
		}
		if (!skip (12)) return failure ("protocol"); // unused

		std::array<char, 256> version { };
		if (static_cast<size_t> (versionLength) >= version.size ()) return failure ("protocol");
		if (!readExact (version.data (), versionLength)) return failure ("protocol");
		version[versionLength] = 0;
		if (requireFresh)
		{
			// Freshness check for a downloaded bundle. The version field is the
			// bundle's publication time in epoch seconds, so a mirror cannot
			// replay an old but validly signed bundle: the value must be a plain
			// decimal number, at least 1400000000 (2014) and no older than
			// MAX_FILE_AGE (30 days). A local file named by reseed.file is read
			// with requireFresh=false because the operator supplied it
			// deliberately and its age is that operator's decision.
			const auto * first = version.data ();
			const auto * last = first + versionLength;
			const auto * padding = std::find (first, last, '\0');
			uint64_t epoch = 0;
			const auto [tail, error] = std::from_chars (first, padding, epoch);
			const auto now = NowMilliseconds () / 1000;
			constexpr uint64_t MAX_FILE_AGE = 30ULL * 24 * 60 * 60;
			if (error != std::errc { } || tail != padding
				|| !std::all_of (padding, last, [] (char byte) { return !byte; }) || epoch < 1400000000ULL
				|| epoch > now + 300 || (epoch < now && now - epoch > MAX_FILE_AGE))
			{
				LogPrint (eLogError, "Reseed: Stale or invalid SU3 version");
				return failure ("stale bundle");
			}
		}
		std::array<char, 256> signerID { };
		if (static_cast<size_t> (signerIDLength) >= signerID.size ()) return failure ("protocol");
		if (!readExact (signerID.data (), signerIDLength)) return failure ("protocol");
		signerID[signerIDLength] = 0;

		// Readers outside daemon startup enforce the same policy.
		bool verified = false;
		std::string authenticated;
		{
			auto it = m_SigningKeys.find (std::string (signerID.data (), signerIDLength));
			if (it != m_SigningKeys.end ())
			{
				const EVP_MD * digestAlgorithm = GetSU3Digest (signatureType);
				const bool eddsa = IsSU3EdDSAType (signatureType);
				const bool dsa = IsSU3DSAType (signatureType);
				auto key = it->second.key.get ();
				// Recheck the anchor window at use so a long-lived
				// trust snapshot cannot outlive a certificate valid
				// at load.
				if (!key
					|| (it->second.certificate
						&& !i2p::crypto::X509TimeWindow (X509_get0_notBefore (it->second.certificate.get ()),
							X509_get0_notAfter (it->second.certificate.get ()))))
				{
					LogPrint (eLogWarning, "Reseed: SU3 signing certificate is not valid now");
					return failure ("signature");
				}
				for (const auto & list : m_Revocations)
					if (!i2p::crypto::X509TimeWindow (
							X509_CRL_get0_lastUpdate (list.get ()), X509_CRL_get0_nextUpdate (list.get ())))
						return failure ("signature");
				if ((eddsa && EVP_PKEY_base_id (key) != EVP_PKEY_ED25519)
					|| (dsa
						&& (EVP_PKEY_base_id (key) != EVP_PKEY_DSA
							|| EVP_PKEY_bits (key) != static_cast<int> (i2p::crypto::DSA_PUBLIC_KEY_LENGTH) * 8))
					|| (IsSU3RSAType (signatureType)
						&& (EVP_PKEY_base_id (key) != EVP_PKEY_RSA
							|| EVP_PKEY_bits (key) != static_cast<int> (signatureLength) * 8)))
					return failure ("signature");
				const auto curve = SU3Curve (signatureType);
				if (!digestAlgorithm || (!eddsa && !dsa && curve == NID_undef && !IsSU3RSAType (signatureType)))
					// Fail closed for signer types this build cannot check.
					LogPrint (eLogWarning, "Reseed: Signature type ", signatureType, " is not supported");
				else
				{
					auto pos = s.tellg ();
					if (pos < 0) return failure ("protocol");
					const size_t headerLen = static_cast<size_t> (pos);
					if (contentLength > MAX_RESEED_CONTENT_LENGTH
						|| headerLen > MAX_RESEED_CONTENT_LENGTH - contentLength)
						return failure ("bounds");
					const size_t tbsLen = headerLen + static_cast<size_t> (contentLength);
					std::string tbs (tbsLen, '\0');
					std::vector<uint8_t> signature (signatureLength);
					s.seekg (0, std::ios::beg);
					if (!readExact (tbs.data (), tbs.size ()) || !readExact (signature.data (), signature.size ()))
						return failure ("protocol");
					if (s.peek () != std::char_traits<char>::eof ())
					{
						LogPrint (eLogError, "Reseed: SU3 has data after the signature");
						return failure ("protocol");
					}

					std::array<uint8_t, EVP_MAX_MD_SIZE> digest { };
					unsigned int digestLength = 0;
					if (EVP_Digest (tbs.data (), tbsLen, digest.data (), &digestLength, digestAlgorithm, nullptr) != 1
						|| !digestLength)
					{
						LogPrint (eLogError, "Reseed: Can't calculate SU3 digest");
						return failure ("signature");
					}

					if (curve != NID_undef)
						verified = VerifySU3EC (key, curve, digestAlgorithm, signature.data (), signatureLength / 2,
							digest.data (), digestLength);
					else if (dsa)
						verified = VerifySU3DSA (key, digestAlgorithm, signature.data (), signatureLength / 2,
							digest.data (), digestLength);
					else if (eddsa)
					{
						std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> ctx (
							EVP_MD_CTX_new (), EVP_MD_CTX_free);
						verified = ctx && EVP_DigestVerifyInit (ctx.get (), nullptr, nullptr, nullptr, key) == 1
							&& EVP_DigestVerify (
								   ctx.get (), signature.data (), signature.size (), digest.data (), digestLength)
								== 1;
					}
					else
					{
						// Java NONEwithRSA signs the digest without DigestInfo.
						// Leave the EVP signature digest unset for raw PKCS#1.
						std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> ctx (
							EVP_PKEY_CTX_new (key, nullptr), EVP_PKEY_CTX_free);
						verified = ctx && EVP_PKEY_verify_init (ctx.get ()) == 1
							&& EVP_PKEY_CTX_set_rsa_padding (ctx.get (), RSA_PKCS1_PADDING) > 0
							&& EVP_PKEY_verify (
								   ctx.get (), signature.data (), signature.size (), digest.data (), digestLength)
								== 1;
					}
					if (verified)
					{
						if (m_Verifier)
						{
							// Bind this batch to the exact key and bytes just
							// verified. Never reopen the file or re-fetch a URL.
							std::array<uint8_t, 1024> der { };
							const int length = i2d_PUBKEY (key, nullptr);
							if (length <= 0 || static_cast<size_t> (length) > der.size ()) return failure ("signature");
							auto * output = der.data ();
							if (i2d_PUBKEY (key, &output) != length) return failure ("signature");
							auto batch
								= m_Verifier->Extract (it->first, std::span (der).first (static_cast<size_t> (length)),
									tbs, signature, requireFresh, token);
							if (!batch) return failure (token.stop_requested () ? "cancelled" : "verifier");
							return Publish (*batch, token);
						}
						tbs.erase (0, headerLen);
						authenticated = std::move (tbs);
					}
				}
			}
			else
				LogPrint (eLogWarning, "Reseed: Unknown SU3 signer");
		}

		if (!verified)
		{
			LogPrint (eLogCritical, "Reseed: SU3 verification failed");
			return failure ("signature");
		}

		// ZIP seeks, header reads and descriptor scans must all see
		// EOF at the end of the signed content, before the signature.
		std::istringstream archive (std::move (authenticated));
		return ProcessZIPStream (archive, contentLength, token, true);
	}

	const uint32_t ZIP_HEADER_SIGNATURE = 0x04034B50;
	const uint32_t ZIP_CENTRAL_DIRECTORY_HEADER_SIGNATURE = 0x02014B50;
	const uint16_t ZIP_BIT_FLAG_DATA_DESCRIPTOR = 0x0008;
	ReseedResult Reseeder::ProcessZIPStream (
		std::istream & s, uint64_t contentLength, const std::stop_token & token, bool authenticated)
	{
		ReseedResult result;
		// Hold bounded candidate records until extraction has succeeded.
		// NetDb independently verifies each identity and signature.
		std::vector<std::vector<uint8_t>> candidates;
		size_t processedEntries = 0;
		uint64_t totalUncompressed = 0;
		auto stopWith = [&result] (std::string_view reason)
		{
			SetReseedReason (result.error, reason);
			return result;
		};
		// Imported entries are bounded by the verified payload, and an
		// outdated entry is only skipped and counted. Nothing here deletes a
		// cached peer.
		auto addRouterInfo = [&] (const uint8_t * data, size_t size)
		{
			if (data && size && size <= MAX_RI_BUFFER_SIZE) candidates.emplace_back (data, data + size);
		};

		auto contentPosition = s.tellg ();
		if (contentPosition < 0) return stopWith ("protocol");
		size_t contentPos = static_cast<size_t> (contentPosition);
		// not !eof: seekg clears eofbit, so a stream broken in the middle of
		// a header stays not-eof forever and the loop never ends
		while (s.good ())
		{
			if (token.stop_requested ())
			{
				result.cancelled = true;
				return stopWith ("cancelled");
			}
			uint32_t signature = 0;
			s.read ((char *)&signature, sizeof (signature));
			if (s.gcount () != static_cast<std::streamsize> (sizeof (signature))) return stopWith ("protocol");
			signature = le32toh (signature);
			if (signature == ZIP_HEADER_SIGNATURE)
			{
				if (++processedEntries > MAX_RESEED_ENTRIES) return stopWith ("bounds");
				// next local file
				s.seekg (2, std::ios::cur); // version
				uint16_t bitFlag = 0;
				s.read ((char *)&bitFlag, 2);
				bitFlag = le16toh (bitFlag);
				uint16_t compressionMethod = 0;
				s.read ((char *)&compressionMethod, 2);
				compressionMethod = le16toh (compressionMethod);
				s.seekg (4, std::ios::cur); // skip fields we don't care about
				uint32_t compressedSize = 0, uncompressedSize = 0;
				uint32_t crc_32 = 0;
				s.read ((char *)&crc_32, 4);
				crc_32 = le32toh (crc_32);
				s.read ((char *)&compressedSize, 4);
				compressedSize = le32toh (compressedSize);
				s.read ((char *)&uncompressedSize, 4);
				uncompressedSize = le32toh (uncompressedSize);
				uint16_t fileNameLength = 0, extraFieldLength = 0;
				s.read ((char *)&fileNameLength, 2);
				fileNameLength = le16toh (fileNameLength);
				s.read ((char *)&extraFieldLength, 2);
				extraFieldLength = le16toh (extraFieldLength);
				if (!s.good ())
				{
					LogPrint (eLogError, "Reseed: Truncated zip local file header");
					return stopWith ("protocol");
				}
				if (fileNameLength >= 255)
				{
					// too big
					LogPrint (eLogError, "Reseed: SU3 fileNameLength too large: ", fileNameLength);
					return stopWith ("bounds");
				}
				char localFileName[255] { };
				s.read (localFileName, fileNameLength);
				if (!s || s.gcount () != static_cast<std::streamsize> (fileNameLength))
				{
					LogPrint (eLogError, "Reseed: Truncated zip file name");
					return stopWith ("protocol");
				}
				localFileName[fileNameLength] = 0;
				s.seekg (extraFieldLength, std::ios::cur);
				// take care about data descriptor if presented
				if (bitFlag & ZIP_BIT_FLAG_DATA_DESCRIPTOR)
				{
					auto pos = s.tellg ();
					if (!FindZipDataDescriptor (s, token))
					{
						if (token.stop_requested ())
						{
							result.cancelled = true;
							return stopWith ("cancelled");
						}
						LogPrint (eLogError, "Reseed: SU3 archive data descriptor not found");
						return stopWith ("protocol");
					}
					s.read ((char *)&crc_32, 4);
					crc_32 = le32toh (crc_32);
					s.read ((char *)&compressedSize, 4);
					compressedSize = le32toh (compressedSize);
					// The data-descriptor signature is consumed as part of the
					// compressed data. Reject values that would wrap uint32_t
					// before the size cap below.
					if (compressedSize > MAX_RESEED_FILE_SIZE - 4)
					{
						LogPrint (eLogError, "Reseed: SU3 compressed size too large: ", compressedSize);
						return stopWith ("bounds");
					}
					compressedSize += 4;
					s.read ((char *)&uncompressedSize, 4);
					uncompressedSize = le32toh (uncompressedSize);

					if (!s || pos < 0 || s.tellg () - pos != std::streamoff (compressedSize + 12))
						return stopWith ("protocol");
					// now we know compressed and uncompressed size
					s.seekg (pos, std::ios::beg); // back to compressed data
				}

				if (compressionMethod != 0 && compressionMethod != 8) return stopWith ("protocol");
				if (!compressedSize)
				{
					if (authenticated) return stopWith ("protocol");
					LogPrint (eLogWarning, "Reseed: Unexpected size 0. Skipped");
					continue;
				}
				const uint64_t entryUncompressed = compressionMethod ? uncompressedSize : compressedSize;
				if (compressedSize > MAX_RESEED_FILE_SIZE || uncompressedSize > MAX_RESEED_FILE_SIZE
					|| entryUncompressed > MAX_RESEED_UNCOMPRESSED_TOTAL - totalUncompressed)
				{
					LogPrint (eLogError, "Reseed: SU3 file size too large, compressed=", compressedSize,
						" uncompressed=", uncompressedSize);
					return stopWith ("bounds");
				}
				totalUncompressed += entryUncompressed;

				// Both sizes were validated against MAX_RESEED_FILE_SIZE above.
				// The buffers are owned by the vectors so every early return
				// (truncated stream, zlib error, CRC failure) releases them.
				std::vector<uint8_t> compressed (compressedSize);
				s.read ((char *)compressed.data (), compressedSize);
				if (!s.good ())
				{
					LogPrint (eLogError, "Reseed: Truncated zip file data");
					return stopWith ("protocol");
				}
				if (bitFlag & ZIP_BIT_FLAG_DATA_DESCRIPTOR) compressed.resize (compressed.size () - 4);
				if (compressionMethod == 8)
				{
					// Allocate before touching zlib state so an allocation
					// failure cannot leave an initialised stream behind.
					std::vector<uint8_t> uncompressed (uncompressedSize);
					z_stream inflator;
					memset (&inflator, 0, sizeof (inflator));
					if (inflateInit2 (&inflator, -MAX_WBITS) != Z_OK) return stopWith ("deflate");
					inflator.next_in = compressed.data ();
					inflator.avail_in = static_cast<uInt> (compressed.size ());
					inflator.next_out = uncompressed.data ();
					inflator.avail_out = uncompressedSize;
					int err;
					// Require the complete deflate stream. Z_OK only means that
					// more input or output is needed, so accepting it could let
					// a truncated file reach CRC32/AddRouterInfo.
					err = inflate (&inflator, Z_SYNC_FLUSH);
					const size_t produced = uncompressedSize - inflator.avail_out;
					// Release the zlib state before CRC/netDb work so a later
					// exception cannot leak it.
					inflateEnd (&inflator);
					if (err == Z_STREAM_END && produced == uncompressedSize && !inflator.avail_in)
					{
						uncompressed.resize (produced);
						// produced is bounded by MAX_RESEED_FILE_SIZE.
						if (crc32 (0, uncompressed.data (), static_cast<uInt> (uncompressed.size ())) == crc_32)
							addRouterInfo (uncompressed.data (), uncompressed.size ());
						else
						{
							LogPrint (eLogError, "Reseed: CRC32 verification failed");
							SetReseedReason (result.error, "crc");
						}
					}
					else
					{
						LogPrint (eLogError, "Reseed: SU3 decompression error ", err);
						SetReseedReason (result.error, "deflate");
					}
				}
				else
				{
					if (authenticated
						&& (uncompressedSize != compressed.size ()
							|| crc32 (0, compressed.data (), static_cast<uInt> (compressed.size ())) != crc_32))
						return stopWith ("crc");
					addRouterInfo (compressed.data (), compressed.size ());
				}
				if (bitFlag & ZIP_BIT_FLAG_DATA_DESCRIPTOR)
					s.seekg (12, std::ios::cur); // skip data descriptor section if presented (12 = 16 - 4)
			}
			else
			{
				if (signature != ZIP_CENTRAL_DIRECTORY_HEADER_SIGNATURE) return stopWith ("protocol");
				break; // no more files
			}
			const auto end = s.tellg ();
			if (end < 0 || static_cast<size_t> (end) - contentPos > contentLength) return stopWith ("protocol");
			if (static_cast<size_t> (end) - contentPos == contentLength)
			{
				if (authenticated) return stopWith ("protocol");
				break;
			}
		}
		if (!result.error.empty ()) return result;
		if (m_Extraction)
		{
			*m_Extraction = std::move (candidates);
			return result;
		}
		return Publish (candidates, token);
	}

	ReseedResult Reseeder::Publish (const ReseedBatch & candidates, const std::stop_token & token)
	{
		ReseedResult result;
		if (candidates.size () > MAX_RESEED_ENTRIES
			|| std::any_of (candidates.begin (), candidates.end (),
				[] (const auto & record) { return record.empty () || record.size () > MAX_RI_BUFFER_SIZE; }))
		{
			result.error = "bounds";
			return result;
		}
		const auto now = NowMilliseconds ();
		// Revocation and shutdown compete with one admission before
		// the first insert. Individual store-policy refusals still
		// apply, but cancellation cannot split this extracted batch.
		auto & database = TargetNetDb ();
		std::lock_guard delivery (database.m_ReseedDeliveryMutex);
		if (token.stop_requested () || !database.m_AcceptUpdates.load ()
			|| (m_OwnedJob && !database.AdmitReseedDelivery ()))
		{
			result.cancelled = true;
			result.error = "cancelled";
			return result;
		}
		for (const auto & candidate : candidates)
		{
			uint64_t published = 0;
			if (GetRouterInfoPublishedDate (candidate.data (), static_cast<int> (candidate.size ()), published)
				&& now > published && now - published > RESEED_STALE_ROUTER_TIMEOUT)
			{
				++result.skippedStale;
				continue;
			}
			if (database.ImportReseedRouter (candidate.data (), static_cast<int> (candidate.size ())))
				++result.imported;
		}
		// A downloaded bundle can add or skip RouterInfos, but it never
		// deletes a cached peer: an ordinary slow or partially stale mirror
		// must not erase a working peer set.
		if (result.imported == 0 && result.error.empty ())
		{
			if (result.skippedStale > 0)
				SetReseedReason (result.error, "stale bundle");
			else if (!candidates.empty ())
				// Every entry reached the netDb and its store policy refused it.
				SetReseedReason (result.error, "rejected");
		}
		return result;
	}

	const uint8_t ZIP_DATA_DESCRIPTOR_SIGNATURE[] = { 0x50, 0x4B, 0x07, 0x08 };
	bool Reseeder::FindZipDataDescriptor (std::istream & s, const std::stop_token & token)
	{
		size_t nextInd = 0;
		size_t scanned = 0;
		while (s.good ()) // a broken stream never reaches eof, see ProcessZIPStream
		{
			if ((scanned++ & 4095U) == 0 && token.stop_requested ()) return false;
			uint8_t nextByte;
			if (!s.read ((char *)&nextByte, 1)) return false;
			if (nextByte == ZIP_DATA_DESCRIPTOR_SIGNATURE[nextInd])
			{
				nextInd++;
				if (nextInd >= sizeof (ZIP_DATA_DESCRIPTOR_SIGNATURE)) return true;
			}
			else
				nextInd = 0;
		}
		return false;
	}

	void Reseeder::LoadCertificate (const std::string & pem, SigningKeys & keys)
	{
		using BioPtr = std::unique_ptr<BIO, decltype (&BIO_free)>;
		BioPtr bio (BIO_new_mem_buf (pem.data (), static_cast<int> (pem.size ())), BIO_free);
		if (!bio) return;
		std::shared_ptr<X509> cert (PEM_read_bio_X509 (bio.get (), nullptr, nullptr, nullptr), X509_free);
		if (!cert) return;
		const auto subject = X509_get_subject_name (cert.get ());
		char name[257] { };
		const int len
			= i2p::crypto::GetX509NameTextByNID (subject, NID_commonName, name, static_cast<int> (sizeof (name)));
		if (len < 1 || len > 255 || std::memchr (name, 0, static_cast<size_t> (len))) return;
		const int first = X509_NAME_get_index_by_NID (subject, NID_commonName, -1);
		if (X509_NAME_get_index_by_NID (subject, NID_commonName, first) >= 0) return;
		std::shared_ptr<EVP_PKEY> key (X509_get_pubkey (cert.get ()), EVP_PKEY_free);
		if (!key) return;
		const int family = EVP_PKEY_base_id (key.get ());
		if (family != EVP_PKEY_ED25519 && family != EVP_PKEY_RSA && family != EVP_PKEY_EC && family != EVP_PKEY_DSA)
			return;
		// Record snapshot-time validity for inventory diagnostics
		// and later filtering; ProcessSU3Stream checks the live window
		// again.
		const bool timeValid
			= i2p::crypto::X509TimeWindow (X509_get0_notBefore (cert.get ()), X509_get0_notAfter (cert.get ()));
		// A conflict retires the subject for the entire snapshot.
		auto [pos, inserted] = keys.try_emplace (name, Anchor { cert, key, timeValid });
		if (!inserted && pos->second.certificate && X509_cmp (pos->second.certificate.get (), cert.get ()) != 0)
			pos->second = { };
	}

	size_t Reseeder::LoadCertificates ()
	{
		return LoadJobCertificates ({ });
	}

	size_t Reseeder::LoadJobCertificates (const std::stop_token & token)
	{
		m_SigningKeys.clear ();
		m_Trust = { };
		m_Trust.attempted = true;
		m_Revocations.clear ();
		SigningKeys loaded;
		const auto root = std::filesystem::path (i2p::fs::GetCertsDir ());
		// Java reads signer certificates from certificates/reseed and
		// revocation lists from certificates/revocations. Keep legacy CRLs
		// in certificates/reseed accepted as well; no legacy or new file
		// becomes trusted outside the manifest snapshot.
		const auto certRoot = root / "reseed";
		const auto revocationRoot = root / "revocations";
		// Compare complete manifests before publishing. Retain only
		// parsed objects and digests, never a directory of raw PEM.
		using Manifest = std::map<std::filesystem::path, std::array<unsigned char, 32>>;
		Manifest first, second;
		decltype (m_Revocations) lists;
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (20);
		const auto collect = [&] (Manifest & manifest, bool parse)
		{
			size_t count = 0;
			const auto scan = [&] (const std::filesystem::path & directory, const char * prefix, bool allowCrt,
								  bool allowCrl, bool required)
			{
				std::error_code ec;
				if (!required)
				{
					const bool exists = std::filesystem::exists (directory, ec);
					if (ec) return false;
					if (!exists) return true;
					if (!std::filesystem::is_directory (directory, ec) || ec) return false;
				}
				std::filesystem::directory_iterator dir (directory, ec), end;
				for (; !ec && dir != end; dir.increment (ec))
				{
					if (token.stop_requested () || ++count > 512 || std::chrono::steady_clock::now () >= deadline)
						return false;
					const auto & path = dir->path ();
					const auto ext = path.extension ();
					if ((ext != ".crt" || !allowCrt) && (ext != ".crl" || !allowCrl)) continue;
					std::string pem;
					if (!ReadReseedLeaf (path, pem, 256 * 1024, deadline, token)) return false;
					auto [entry, inserted] = manifest.try_emplace (std::filesystem::path (prefix) / path.filename ());
					unsigned int length = 0;
					if (!inserted
						|| EVP_Digest (pem.data (), pem.size (), entry->second.data (), &length, EVP_sha256 (), nullptr)
							!= 1
						|| length != entry->second.size ())
						return false;
					if (!parse) continue;
					if (ext == ".crt")
					{
						++m_Trust.rejected;
						LoadCertificate (pem, loaded);
						continue;
					}
					// Operator-provisioned CRLs can only remove trust. The
					// validity window and issuer/serial match are enforced
					// here, but CRL signatures are not verified; malformed,
					// unreadable or out-of-window CRLs fail closed below.
					std::unique_ptr<BIO, decltype (&BIO_free)> bio (
						BIO_new_mem_buf (pem.data (), static_cast<int> (pem.size ())), BIO_free);
					if (!bio) return false;
					std::shared_ptr<X509_CRL> list (
						PEM_read_bio_X509_CRL (bio.get (), nullptr, nullptr, nullptr), X509_CRL_free);
					if (!list
						|| !i2p::crypto::X509TimeWindow (
							X509_CRL_get0_lastUpdate (list.get ()), X509_CRL_get0_nextUpdate (list.get ())))
						return false;
					lists.push_back (std::move (list));
				}
				return !ec && !token.stop_requested () && std::chrono::steady_clock::now () < deadline;
			};
			return scan (certRoot, "reseed", true, true, true)
				&& scan (revocationRoot, "revocations", false, true, false);
		};
		if (!collect (first, true) || !collect (second, false) || first != second) return 0;
		m_Revocations.swap (lists);
		std::erase_if (loaded,
			[this] (const auto & pair)
			{
				const auto cert = pair.second.certificate.get ();
				if (!cert) return true;
				for (const auto & list : m_Revocations)
				{
					X509_REVOKED * entry = nullptr;
					if (X509_NAME_cmp (X509_CRL_get_issuer (list.get ()), X509_get_issuer_name (cert)) == 0
						&& X509_CRL_get0_by_serial (list.get (), &entry, X509_get_serialNumber (cert)) != 0)
					{
						++m_Trust.revoked;
						return true;
					}
				}
				return false;
			});
		// Observe every CRL-filtered certificate, including anchors
		// outside their validity window, so TrustInventory can warn
		// about them. Observation is never authorization; only current
		// anchors below become usable signing keys.
		for (const auto & item : loaded) m_Trust.Add (TrustEntry::Observe (item.second.certificate.get ()));
		m_Trust.rejected -= loaded.size ();
		const auto observed = loaded.size ();
		std::erase_if (loaded,
			[] (const auto & pair)
			{
				const auto cert = pair.second.certificate.get ();
				if (!cert || !pair.second.timeValid) return true;
				return !i2p::crypto::X509TimeWindow (X509_get0_notBefore (cert), X509_get0_notAfter (cert));
			});
		if (observed > loaded.size ())
			LogPrint (
				eLogWarning, "Reseed: ", observed - loaded.size (), " signing certificates outside validity window");
		m_Trust.complete = true;
		m_SigningKeys.swap (loaded);
		LogPrint (eLogInfo, "Reseed: ", m_SigningKeys.size (), " signing identities loaded");
		return m_SigningKeys.size ();
	}

	std::string Reseeder::HttpsRequest (const std::string & address, int redirects, const std::stop_token & token)
	{
		m_LastTransportError.clear ();
		if (token.stop_requested ())
		{
			SetReseedReason (m_LastTransportError, "cancelled");
			return "";
		}

		i2p::http::URL proxyUrl;
		std::string proxy;
		i2p::config::GetOption ("reseed.proxy", proxy);
		// check for proxy url
		if (proxy.size ())
		{
			// parse
			if (proxyUrl.parse (proxy))
			{
				if (proxyUrl.schema == "http" && !proxyUrl.port)
				{
					proxyUrl.port = 80;
				}
				else if (proxyUrl.schema == "socks" && !proxyUrl.port)
				{
					proxyUrl.port = 1080;
				}
				// check for valid proxy url schema
				if (proxyUrl.schema != "http" && proxyUrl.schema != "socks")
				{
					// The configured value may carry userinfo; only the endpoint
					// is ever logged.
					LogPrint (eLogCritical, "Reseed: Bad proxy url: ", RedactReseedProxyForLog (proxy));
					SetReseedReason (m_LastTransportError, "proxy");
					return "";
				}
			}
			else
			{
				LogPrint (eLogCritical, "Reseed: Bad proxy url: ", RedactReseedProxyForLog (proxy));
				SetReseedReason (m_LastTransportError, "proxy");
				return "";
			}
		}
		i2p::http::URL url;
		if (!url.parse (address))
		{
			LogPrint (eLogCritical, "Reseed: Invalid source URL");
			SetReseedReason (m_LastTransportError, "url");
			return "";
		}
		url.schema = "https";
		if (!url.port) url.port = 443;

		boost::asio::io_context service;
		boost::system::error_code ecode;
		// Every phase below is bounded by this deadline and by the stop
		// token, so a stalled mirror cannot hold the reseed worker for
		// minutes.
		const auto hostDeadline = std::chrono::steady_clock::now () + RESEED_HOST_TIMEOUT;

		boost::asio::ssl::context ctx (boost::asio::ssl::context::tls_client);
		ctx.set_options (boost::asio::ssl::context::default_workarounds | boost::asio::ssl::context::no_sslv2
			| boost::asio::ssl::context::no_sslv3 | boost::asio::ssl::context::no_tlsv1
			| boost::asio::ssl::context::no_tlsv1_1);
		if (SSL_CTX_set_min_proto_version (ctx.native_handle (), TLS1_2_VERSION) != 1)
		{
			LogPrint (eLogError, "Reseed: Can't set the TLS 1.2 minimum version");
			SetReseedReason (m_LastTransportError, "tls");
			return "";
		}
		// Reseed transport must authenticate the server chain and hostname.
		// SU3 protects the bundle contents, but TLS prevents bootstrap
		// fingerprinting and stale/mirror substitution at the transport
		// layer.
		ctx.set_default_verify_paths (ecode);
		if (ecode)
		{
			LogPrint (eLogError, "Reseed: Can't load system trust store: ", ecode.message ());
			SetReseedReason (m_LastTransportError, "tls");
			return "";
		}
		ctx.set_verify_mode (boost::asio::ssl::context::verify_peer);
		boost::asio::ssl::stream<boost::asio::ip::tcp::socket> s (service, ctx);

		if (proxyUrl.schema.size ())
		{
			// proxy connection
			boost::asio::ip::tcp::resolver resolver (service);
			boost::asio::ip::tcp::resolver::results_type endpoints;
			boost::system::error_code resolveError;
			const bool resolved = RunWithDeadline (
				service, PhaseBudget (hostDeadline), token,
				[&]
				{
					resolver.async_resolve (proxyUrl.host, std::to_string (proxyUrl.port),
						[&] (const boost::system::error_code & ec, boost::asio::ip::tcp::resolver::results_type results)
						{
							resolveError = ec;
							endpoints = std::move (results);
						});
				},
				[&] { resolver.cancel (); });
			if (!resolved || resolveError)
			{
				SetReseedReason (
					m_LastTransportError, resolved ? "resolve" : (token.stop_requested () ? "cancelled" : "timeout"));
				LogPrint (eLogError,
					"Reseed: Can't resolve the proxy endpoint: ", resolved ? resolveError.message () : "no answer");
				return "";
			}
			bool connected = false;
			for (const auto & entry : endpoints)
			{
				boost::system::error_code connectError;
				const bool done = RunWithDeadline (
					service, PhaseBudget (hostDeadline), token,
					[&]
					{
						s.lowest_layer ().async_connect (
							entry.endpoint (), [&] (const boost::system::error_code & ec) { connectError = ec; });
					},
					[&] { s.lowest_layer ().cancel (); });
				if (!done)
				{
					SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
					break;
				}
				if (!connectError)
				{
					connected = true;
					break;
				}
			}
			if (!connected)
			{
				if (m_LastTransportError.empty ()) SetReseedReason (m_LastTransportError, "connect");
				LogPrint (eLogError, "Reseed: Failed to connect to the proxy");
				return "";
			}

			auto & sock = s.next_layer ();
			if (proxyUrl.schema == "http")
			{
				i2p::http::HTTPReq proxyReq;
				i2p::http::HTTPRes proxyRes;
				proxyReq.method = "CONNECT";
				proxyReq.version = "HTTP/1.1";
				const std::string connectAuthority
					= (url.ipv6 ? "[" + url.host + "]" : url.host) + ":" + std::to_string (url.port);
				proxyReq.uri = connectAuthority;
				proxyReq.AddHeader ("Host", connectAuthority);
				auto auth = i2p::http::CreateBasicAuthorizationString (proxyUrl.user, proxyUrl.pass);
				if (!auth.empty ()) proxyReq.AddHeader ("Proxy-Authorization", auth);

				const std::string connectRequest = proxyReq.to_string ();
				boost::system::error_code writeError;
				const bool written = RunWithDeadline (
					service, PhaseBudget (hostDeadline), token,
					[&]
					{
						boost::asio::async_write (sock, boost::asio::buffer (connectRequest),
							[&] (const boost::system::error_code & ec, std::size_t) { writeError = ec; });
					},
					[&] { sock.cancel (); });
				if (!written || writeError)
				{
					sock.close ();
					SetReseedReason (
						m_LastTransportError, written ? "proxy" : (token.stop_requested () ? "cancelled" : "timeout"));
					LogPrint (
						eLogError, "Reseed: HTTP CONNECT write error: ", written ? writeError.message () : "no answer");
					return "";
				}
				// Bound the CONNECT response header; a hostile proxy must not
				// grow an unbounded stream buffer before the delimiter arrives.
				constexpr size_t MAX_CONNECT_RESPONSE = 16 * 1024;
				std::string connectResponse;
				connectResponse.reserve (1024);
				std::array<char, 4096> responseChunk { };
				bool connectFailed = false;
				while (connectResponse.find ("\r\n\r\n") == std::string::npos)
				{
					if (connectResponse.size () >= MAX_CONNECT_RESPONSE)
					{
						connectFailed = true;
						break;
					}
					size_t length = 0;
					boost::system::error_code readError;
					const bool read = RunWithDeadline (
						service, PhaseBudget (hostDeadline), token,
						[&]
						{
							sock.async_read_some (boost::asio::buffer (responseChunk),
								[&] (const boost::system::error_code & ec, std::size_t count)
								{
									readError = ec;
									length = count;
								});
						},
						[&] { sock.cancel (); });
					if (!read)
					{
						sock.close ();
						SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
						LogPrint (eLogError, "Reseed: HTTP CONNECT read timed out");
						return "";
					}
					if (!length)
					{
						sock.close ();
						SetReseedReason (m_LastTransportError, "proxy");
						LogPrint (eLogError,
							"Reseed: HTTP CONNECT read error: ", readError ? readError.message () : "no answer");
						return "";
					}
					if (length > MAX_CONNECT_RESPONSE - connectResponse.size ())
					{
						connectFailed = true;
						break;
					}
					connectResponse.append (responseChunk.data (), length);
					if (readError) break;
				}
				if (connectFailed)
				{
					sock.close ();
					LogPrint (eLogError, "Reseed: HTTP CONNECT response exceeds limit");
					SetReseedReason (m_LastTransportError, "bounds");
					return "";
				}
				const auto headerEnd = connectResponse.find ("\r\n\r\n");
				if (headerEnd == std::string::npos)
				{
					sock.close ();
					LogPrint (eLogError, "Reseed: HTTP CONNECT malformed reply");
					SetReseedReason (m_LastTransportError, "proxy");
					return "";
				}
				if (proxyRes.parse (std::string_view (connectResponse).substr (0, headerEnd + 4)) <= 0)
				{
					sock.close ();
					LogPrint (eLogError, "Reseed: HTTP CONNECT malformed reply");
					SetReseedReason (m_LastTransportError, "proxy");
					return "";
				}
				if (proxyRes.code != 200)
				{
					sock.close ();
					LogPrint (eLogError, "Reseed: HTTP CONNECT got bad status: ", proxyRes.code);
					SetReseedReason (m_LastTransportError, "proxy");
					return "";
				}
			}
			else
			{
				// assume socks if not http, is checked before this for other types;
				// Socks5Handshake offers only the no-authentication method
				bool success = false;
				boost::system::error_code socksError;
				boost::asio::steady_timer timer (service);
				timer.expires_after (PhaseBudget (hostDeadline));
				timer.async_wait (
					[&] (const boost::system::error_code & ec)
					{
						if (ec) return;
						sock.close ();
					});
				std::stop_callback onStop (token,
					[&service, &sock]
					{
						// Close on the I/O thread; the request frame owns the
						// socket for the whole handshake.
						boost::asio::post (service, [&sock] { sock.close (); });
					});
				i2p::transport::Socks5Handshake (sock, std::make_pair (url.host, url.port),
					[&] (const boost::system::error_code & ec)
					{
						timer.cancel ();
						if (!ec)
							success = true;
						else
							socksError = ec;
					});
				service.restart ();
				service.run (); // execute all async operations
				timer.cancel ();
				service.restart ();
				service.run (); // drain the aborted timer handler
				if (!success)
				{
					sock.close ();
					if (socksError && socksError != boost::asio::error::operation_aborted)
						LogPrint (eLogError, "Reseed: SOCKS handshake failed: ", socksError.message ());
					else
						LogPrint (eLogError, "Reseed: SOCKS handshake did not complete");
					SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
					return "";
				}
			}
		}
		else
		{
			// direct connection
			boost::asio::ip::tcp::resolver resolver (service);
			boost::asio::ip::tcp::resolver::results_type endpoints;
			boost::system::error_code resolveError;
			const bool resolved = RunWithDeadline (
				service, PhaseBudget (hostDeadline), token,
				[&]
				{
					resolver.async_resolve (url.host, std::to_string (url.port),
						[&] (const boost::system::error_code & ec, boost::asio::ip::tcp::resolver::results_type results)
						{
							resolveError = ec;
							endpoints = std::move (results);
						});
				},
				[&] { resolver.cancel (); });
			if (!resolved || resolveError)
			{
				SetReseedReason (
					m_LastTransportError, resolved ? "resolve" : (token.stop_requested () ? "cancelled" : "timeout"));
				LogPrint (eLogError, "Reseed: Failed to connect to ", url.host);
				return "";
			}
			bool connected = false;
			for (const auto & entry : endpoints)
			{
				boost::asio::ip::tcp::endpoint ep = entry.endpoint ();
				bool supported = false;
				if (!ep.address ().is_unspecified ())
				{
					if (ep.address ().is_v4 ())
						supported = i2p::context.SupportsV4 ();
					else if (ep.address ().is_v6 ())
						supported = i2p::util::net::IsYggdrasilAddress (ep.address ()) ? i2p::context.SupportsMesh ()
																					   : i2p::context.SupportsV6 ();
				}
				if (!supported) continue;
				boost::system::error_code connectError;
				const bool done = RunWithDeadline (
					service, PhaseBudget (hostDeadline), token,
					[&]
					{
						s.lowest_layer ().async_connect (
							ep, [&] (const boost::system::error_code & ec) { connectError = ec; });
					},
					[&] { s.lowest_layer ().cancel (); });
				if (!done)
				{
					SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
					break;
				}
				if (!connectError)
				{
					LogPrint (eLogDebug, "Reseed: Connected to ", i2p::util::net::FormatAddress (ep.address ()));
					connected = true;
					break;
				}
			}
			if (!connected)
			{
				if (m_LastTransportError.empty ()) SetReseedReason (m_LastTransportError, "connect");
				LogPrint (eLogError, "Reseed: Failed to connect to ", url.host);
				return "";
			}
		}

		if (SSL_set_tlsext_host_name (s.native_handle (), url.host.c_str ()) != 1)
		{
			LogPrint (eLogError, "Reseed: Failed to set SNI for ", url.host);
			SetReseedReason (m_LastTransportError, "tls");
			return "";
		}
#if I2PD_HAVE_SSL_SET1_DNSNAME
		if (SSL_set1_dnsname (s.native_handle (), url.host.c_str ()) != 1)
#elif I2PD_HAVE_SSL_SET1_HOST
		if (SSL_set1_host (s.native_handle (), url.host.c_str ()) != 1)
#else
#error "No TLS hostname verification API is available"
#endif
		{
			LogPrint (eLogError, "Reseed: Failed to install hostname verification for ", url.host);
			SetReseedReason (m_LastTransportError, "tls");
			return "";
		}
		boost::system::error_code handshakeError;
		const bool handshaked = RunWithDeadline (
			service, PhaseBudget (hostDeadline), token,
			[&]
			{
				s.async_handshake (boost::asio::ssl::stream_base::client,
					[&] (const boost::system::error_code & ec) { handshakeError = ec; });
			},
			[&] { s.lowest_layer ().cancel (); });
		if (!handshaked)
		{
			LogPrint (eLogError, "Reseed: SSL handshake timed out for ", url.host);
			SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
			return "";
		}
		if (handshakeError)
		{
			LogPrint (eLogError, "Reseed: SSL handshake failed: ", handshakeError.message ());
			SetReseedReason (m_LastTransportError, "tls");
			return "";
		}
		LogPrint (eLogDebug, "Reseed: Connected to ", url.host, ":", url.port);
		return ReseedRequest (s, service, url.to_string (), redirects, token, hostDeadline);
	}

	template <typename Stream>
	std::string Reseeder::ReseedRequest (Stream & s, boost::asio::io_context & service, const std::string & uri,
		int redirects, const std::stop_token & token, std::chrono::steady_clock::time_point hostDeadline)
	{
		m_LastTransportError.clear ();
		SimpleReseedUrl parsed;
		if (!ParseSimpleReseedUrl (uri, parsed, true) || parsed.authority.empty ())
		{
			LogPrint (eLogError, "Reseed: Invalid request URL");
			SetReseedReason (m_LastTransportError, "url");
			return "";
		}
		const std::string endpoint = parsed.scheme + "://" + parsed.authority;
		bool follow;
		i2p::config::GetOption ("reseed.followredirect", follow);
		i2p::http::HTTPReq req;
		i2p::http::HTTPRes res;

		// Send origin-form (path and query) with an explicit Host header.
		// The configured URL may carry user information; it is neither sent
		// nor logged.
		req.uri = BuildReseedRequestTarget (parsed);
		req.AddHeader ("Host", parsed.authority);
		req.AddHeader ("User-Agent", "Wget/1.11.4");
		req.AddHeader ("Connection", "close");

		const std::string request = req.to_string ();
		boost::system::error_code writeError;
		const bool written = RunWithDeadline (
			service, PhaseBudget (hostDeadline), token,
			[&]
			{
				boost::asio::async_write (s, boost::asio::buffer (request),
					[&] (const boost::system::error_code & ec, std::size_t) { writeError = ec; });
			},
			[&] { s.lowest_layer ().cancel (); });
		if (!written)
		{
			LogPrint (eLogWarning, "Reseed: Request to ", endpoint, " timed out");
			SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
			return "";
		}
		if (writeError)
		{
			LogPrint (eLogWarning, "Reseed: Request write to ", endpoint, " failed: ", writeError.message ());
			SetReseedReason (m_LastTransportError, "connect");
			return "";
		}

		// read response
		std::string data;
		data.reserve (4096);
		char recv_buf[1024];
		size_t received = 0;
		bool haveFraming = false;
		int headerLength = 0;
		long expectedBody = -1;
		for (;;)
		{
			if (token.stop_requested ())
			{
				SetReseedReason (m_LastTransportError, "cancelled");
				return "";
			}
			size_t l = 0;
			boost::system::error_code readError;
			const bool read = RunWithDeadline (
				service, PhaseBudget (hostDeadline), token,
				[&]
				{
					s.async_read_some (boost::asio::buffer (recv_buf, sizeof (recv_buf)),
						[&] (const boost::system::error_code & ec, std::size_t n)
						{
							readError = ec;
							l = n;
						});
				},
				[&] { s.lowest_layer ().cancel (); });
			if (!read)
			{
				LogPrint (eLogWarning, "Reseed: Response from ", endpoint, " timed out");
				SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
				return "";
			}
			if (!l) break;
			if (l > MAX_RESEED_HTTP_RESPONSE_SIZE - received)
			{
				LogPrint (eLogError, "Reseed: Response from ", endpoint, " exceeds size limit");
				SetReseedReason (m_LastTransportError, "bounds");
				return "";
			}
			received += l;
			data.append (recv_buf, l);
			if (!haveFraming)
			{
				const auto headerEnd = data.find ("\r\n\r\n");
				if (headerEnd != std::string::npos)
				{
					i2p::http::HTTPRes header;
					const int parsedHeader = header.parse (data);
					if (parsedHeader < 0)
					{
						LogPrint (eLogWarning, "Reseed: Malformed response header from ", endpoint);
						SetReseedReason (m_LastTransportError, "http");
						return "";
					}
					if (parsedHeader > 0)
					{
						haveFraming = true;
						headerLength = parsedHeader;
						// A Content-Length body ends before a server that ignores
						// Connection: close; chunked and close-delimited responses
						// still need EOF or the chunk terminator.
						if (!header.is_chunked ()) expectedBody = header.content_length ();
					}
				}
			}
			if (haveFraming && expectedBody >= 0
				&& data.size () >= static_cast<size_t> (headerLength) + static_cast<size_t> (expectedBody))
				break;
			if (readError) break; // parse what arrived; the HTTP parser decides
		}

		// process response
		int len = res.parse (data);
		if (len <= 0)
		{
			LogPrint (eLogWarning, "Reseed: Incomplete/broken response from ", endpoint);
			SetReseedReason (m_LastTransportError, "http");
			return "";
		}
		if (haveFraming && expectedBody >= 0 && len == headerLength
			&& data.size () < static_cast<size_t> (headerLength) + static_cast<size_t> (expectedBody))
		{
			LogPrint (eLogWarning, "Reseed: Truncated response body from ", endpoint);
			SetReseedReason (m_LastTransportError, "http");
			return "";
		}

		if ((res.code == 301 || res.code == 302 || res.code == 303 || res.code == 307 || res.code == 308) && follow)
		{
			LogPrint (eLogDebug, "Reseed: Received redirect from ", endpoint);

			const std::string location = res.get_header ("Location");
			if (location.empty ())
			{
				LogPrint (eLogWarning, "Reseed: Broken redirect from ", endpoint);
				SetReseedReason (m_LastTransportError, "http");
				return "";
			}
			if (redirects >= MAX_RESEED_REDIRECTS)
			{
				LogPrint (eLogWarning, "Reseed: Too many redirects from ", endpoint);
				SetReseedReason (m_LastTransportError, "http");
				return "";
			}
			bool isHttps = false;
			const auto target = ResolveReseedRedirect (uri, location, isHttps);
			if (target.empty ())
			{
				LogPrint (eLogWarning, "Reseed: Rejected redirect from ", endpoint);
				SetReseedReason (m_LastTransportError, "http");
				return "";
			}
			return (isHttps ? HttpsRequest (target, redirects + 1, token)
							: YggdrasilRequest (target, redirects + 1, token));
		}

		if (res.code != 200)
		{
			LogPrint (eLogError, "Reseed: Failed to reseed from ", endpoint, ", http code ", res.code);
			SetReseedReason (m_LastTransportError, "http");
			return "";
		}

		data.erase (0, len); /* drop http headers from response */
		if (expectedBody >= 0 && data.size () > static_cast<size_t> (expectedBody))
			data.resize (static_cast<size_t> (expectedBody));
		LogPrint (eLogDebug, "Reseed: Got ", data.length (), " bytes of data from ", endpoint);
		if (res.is_chunked ())
		{
			std::stringstream in (data), out;
			if (!i2p::http::MergeChunkedResponse (in, out))
			{
				LogPrint (eLogWarning, "Reseed: Failed to merge chunked response from ", endpoint);
				SetReseedReason (m_LastTransportError, "http");
				return "";
			}
			LogPrint (eLogDebug, "Reseed: Got ", data.length (), "(", out.tellg (), ") bytes of data from ", endpoint);
			data = out.str ();
		}
		return data;
	}

	std::string Reseeder::YggdrasilRequest (const std::string & address, int redirects, const std::stop_token & token)
	{
		m_LastTransportError.clear ();
		i2p::http::URL url;
		if (!url.parse (address))
		{
			LogPrint (eLogError, "Reseed: Invalid source URL");
			SetReseedReason (m_LastTransportError, "url");
			return "";
		}
		url.schema = "http";
		if (!url.port) url.port = 80;

		boost::asio::io_context service;
		const auto hostDeadline = std::chrono::steady_clock::now () + RESEED_HOST_TIMEOUT;
		boost::asio::ip::tcp::socket s (service, boost::asio::ip::tcp::v6 ());

		boost::asio::ip::tcp::resolver resolver (service);
		boost::asio::ip::tcp::resolver::results_type endpoints;
		boost::system::error_code resolveError;
		const bool resolved = RunWithDeadline (
			service, PhaseBudget (hostDeadline), token,
			[&]
			{
				resolver.async_resolve (url.host, std::to_string (url.port),
					[&] (const boost::system::error_code & ec, boost::asio::ip::tcp::resolver::results_type results)
					{
						resolveError = ec;
						endpoints = std::move (results);
					});
			},
			[&] { resolver.cancel (); });
		if (!resolved || resolveError)
		{
			LogPrint (eLogError, "Reseed: Yggdrasil: Couldn't resolve ", url.host, ": ",
				resolved ? resolveError.message () : "no answer");
			SetReseedReason (
				m_LastTransportError, resolved ? "resolve" : (token.stop_requested () ? "cancelled" : "timeout"));
			return "";
		}
		bool connected = false;
		for (const auto & entry : endpoints)
		{
			boost::asio::ip::tcp::endpoint ep = entry.endpoint ();
			if (!i2p::util::net::IsYggdrasilAddress (ep.address ()) || !i2p::context.SupportsMesh ()) continue;
			LogPrint (eLogDebug, "Reseed: Yggdrasil: Resolved to ", i2p::util::net::FormatAddress (ep.address ()));
			boost::system::error_code connectError;
			const bool done = RunWithDeadline (
				service, PhaseBudget (hostDeadline), token,
				[&] { s.async_connect (ep, [&] (const boost::system::error_code & ec) { connectError = ec; }); },
				[&] { s.cancel (); });
			if (!done)
			{
				SetReseedReason (m_LastTransportError, token.stop_requested () ? "cancelled" : "timeout");
				break;
			}
			if (!connectError)
			{
				connected = true;
				break;
			}
		}
		if (!connected)
		{
			if (m_LastTransportError.empty ()) SetReseedReason (m_LastTransportError, "connect");
			LogPrint (eLogError, "Reseed: Yggdrasil: Failed to connect to ", url.host);
			return "";
		}

		LogPrint (eLogDebug, "Reseed: Yggdrasil: Connected to ", url.host, ":", url.port);
		return ReseedRequest (s, service, url.to_string (), redirects, token, hostDeadline);
	}

}
}
