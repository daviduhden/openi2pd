/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: streaming admission (limitAction / access filter)
 * regression.
 *
 * Installs the server-tunnel admission predicate on streaming
 * destinations and proves that a denied peer is decided before any
 * stream is offered to the acceptor: `drop` keeps the wire silent,
 * `reset` produces one signed RESET, and a predicate installed for one
 * port never affects another. Overload replies follow Java
 * ConnectionManager: full 429 Denied HTML with a reason-derived
 * Retry-After, an explicit local 503 extension, bounded custom bytes,
 * port 443 reset and DROP_OVER_LIMIT after three per-peer over-limit
 * replies. Per-destination access lists, blacklists, the router-wide
 * blacklist, filter denial responses and ping/echo policy are also
 * exercised without network access.
 *
 */

#include <cassert>
#include <chrono>
#include <cstring>
#include <string>
#include <string_view>
#include <stdexcept>
#include <vector>
#include <cstdint>
#include <memory>
#include <iterator>
#include <optional>

#include <boost/asio.hpp>

#include "Destination.h"
#include "I2PTunnelAccessFilter.h"
#include "Streaming.h"

namespace
{
using i2p::stream::HTTPRejectionConfig;
using i2p::stream::MAX_HTTP_REJECTION_RESPONSE_SIZE;
using i2p::stream::StreamAdmission;
using i2p::stream::StreamingDestination;

struct Fixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> owner;
	std::shared_ptr<StreamingDestination> defaultDestination;
	std::shared_ptr<StreamingDestination> portDestination;

	Fixture ()
		: Fixture (i2p::util::Mapping ())
	{
	}

	explicit Fixture (const i2p::util::Mapping & params)
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false, &params);
		defaultDestination = owner->CreateStreamingDestination (0);
		portDestination = owner->CreateStreamingDestination (5555);
	}
	~Fixture ()
	{
		// ClientDestination owns the registered streaming destinations and
		// each destination retains its owner; stop without an io thread to
		// break that cycle before LeakSanitizer checks the fixture.
		service.stop ();
		owner->Stop ();
	}
};

std::string ResponseText (const std::unique_ptr<i2p::stream::Packet> & response)
{
	const auto * payload = response->GetPayload ();
	const std::string_view text (
		reinterpret_cast<const char *> (payload), response->len - static_cast<size_t> (payload - response->buf));
	return std::string (text);
}

void BuildSignedSyn (Fixture & fixture, i2p::stream::Packet & syn, uint32_t receiveStreamID)
{
	using namespace i2p::stream;
	const auto & keys = fixture.owner->GetPrivateKeys ();
	const auto id = keys.GetPublic ();
	const auto signature = keys.GetSignatureLen ();
	const auto size = id->GetFullLen ();
	syn = Packet { };
	syn.len = 24 + size + signature;
	assert (syn.len <= sizeof (syn.buf));
	std::memset (syn.buf, 0, syn.len);
	htobe32buf (syn.buf + 4, receiveStreamID);
	htobe16buf (syn.buf + 18,
		PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_FROM_INCLUDED | PACKET_FLAG_DELAY_REQUESTED
			| PACKET_FLAG_SIGNATURE_INCLUDED);
	htobe16buf (syn.buf + 20, static_cast<uint16_t> (syn.len - 22));
	assert (id->ToBuffer (syn.buf + 24, size) == size);
	assert (keys.SignVerified ({ syn.buf, syn.len }, { syn.buf + 24 + size, signature }));
}

void BuildEcho (
	const i2p::data::PrivateKeys & keys, i2p::stream::Packet & echo, uint32_t sendStreamID, uint32_t receiveStreamID)
{
	using namespace i2p::stream;
	const auto id = keys.GetPublic ();
	const auto size = id->GetFullLen ();
	echo = Packet { };
	echo.len = 22 + size;
	assert (echo.len <= sizeof (echo.buf));
	std::memset (echo.buf, 0, echo.len);
	htobe32buf (echo.buf, sendStreamID);
	htobe32buf (echo.buf + 4, receiveStreamID);
	htobe16buf (echo.buf + 18, PACKET_FLAG_ECHO | PACKET_FLAG_NO_ACK | PACKET_FLAG_FROM_INCLUDED);
	htobe16buf (echo.buf + 20, static_cast<uint16_t> (size));
	assert (id->ToBuffer (echo.buf + 22, size) == size);
}

std::string UpperAscii (std::string text)
{
	for (char & ch : text)
		if (ch >= 'a' && ch <= 'z') ch = static_cast<char> (ch + ('A' - 'a'));
	return text;
}

void DispatchEcho (i2p::stream::StreamingDestination & destination, const i2p::stream::Packet & echo)
{
	auto * packet = destination.NewPacket ();
	*packet = echo;
	packet->from = nullptr;
	destination.HandleNextPacketForTesting (packet);
}

void TestHTTPResponse (Fixture & fixture)
{
	using namespace i2p::stream;
	HTTPRejectionBudget budget;
	const auto start = HTTPRejectionBudget::Clock::now ();
	i2p::data::IdentHash first, other;
	first.Fill (1);
	other.Fill (2);
	for (int i = 0; i < 8; ++i) assert (budget.Charge (start));
	assert (budget.AdmitReply (first) && budget.AdmitReply (first));
	assert (!budget.AdmitReply (first) && budget.AdmitReply (other));
	assert (!budget.Charge (start + std::chrono::seconds (59)));
	assert (budget.Charge (start + std::chrono::seconds (60)));
	assert (budget.AdmitReply (first));

	const auto & keys = fixture.owner->GetPrivateKeys ();
	const auto id = keys.GetPublic ();
	const auto signature = keys.GetSignatureLen ();
	Packet syn;
	BuildSignedSyn (fixture, syn, 321);
	assert (ExtractSynPeerIdentity (&syn) == id->GetIdentHash ());
	Packet second = syn;
	auto & destination = *fixture.defaultDestination;
	auto allow = [] (const auto &, uint16_t) { return true; };
	auto deny = [] (const auto &, uint16_t) { return false; };
	assert (!destination.BuildHTTPRejectionForTesting (syn, 443, allow));
	assert (!destination.BuildHTTPRejectionForTesting (syn, 22, allow));
	assert (!destination.BuildHTTPRejectionForTesting (syn, 80, deny));
	auto response = destination.BuildHTTPRejectionForTesting (syn, 80, allow);
	assert (response && response->IsSYN () && (response->GetFlags () & PACKET_FLAG_CLOSE));
	assert (response->GetSendStreamID () == 321 && response->GetReceiveStreamID ());
	assert (!response->GetSeqn () && !response->GetAckThrough ());
	const auto text = ResponseText (response);
	assert (text.starts_with ("HTTP/1.1 429 Denied\r\n"));
	assert (text.find ("Content-Type: text/html; charset=iso-8859-1\r\n") != text.npos);
	assert (text.find ("Cache-Control: no-cache\r\n") != text.npos);
	assert (text.find ("Connection: close\r\n") != text.npos);
	assert (text.find ("Retry-After: 60\r\n") != text.npos);
	assert (text.find ("<html><head><title>429 Denied</title></head>") != text.npos);
	assert (text.find ("<h3>429 Denied</h3>") != text.npos);
	assert (text.find ("Denied due to excessive requests. Please try again later.") != text.npos);
	// The signature covers the response payload and identity.
	auto * field = response->buf + 22 + id->GetFullLen ();
	assert (field + signature == response->GetPayload ());
	std::vector<uint8_t> saved (field, field + signature);
	std::memset (field, 0, signature);
	assert (id->Verify (response->buf, response->len, saved.data ()));

	unsigned charged = 0;
	destination.SetAdmissionPredicate (
		[&charged] (const auto &, uint16_t)
		{
			++charged;
			return StreamAdmission::eAllow;
		},
		true);
	assert (destination.EvaluateIncomingForTesting (syn) == StreamAdmission::eAllow);
	syn.buf[syn.len - 1] ^= 1;
	assert (destination.EvaluateIncomingForTesting (syn) == StreamAdmission::eDrop);
	assert (charged == 1);
	destination.ResetAdmissionPredicate ();
	assert (!destination.BuildHTTPRejectionForTesting (syn, 80, allow));
	auto unavailable = destination.BuildHTTPRejectionForTesting (second, 80, allow, true);
	assert (unavailable);
	const auto unavailableText = ResponseText (unavailable);
	assert (unavailableText.starts_with ("HTTP/1.1 503 Service Unavailable\r\n"));
	assert (unavailableText.find ("Retry-After: 60\r\n") != unavailableText.npos);
	assert (unavailableText.find ("503 Service Unavailable</h3>") != unavailableText.npos);

	// A fresh destination has its own per-port budget.
	{
		auto retryDestination = std::make_shared<StreamingDestination> (fixture.owner, 7001);
		auto retry = retryDestination->BuildHTTPRejectionForTesting (second, 80, allow, false, 120);
		assert (retry);
		const auto retryText = ResponseText (retry);
		assert (retryText.find ("Retry-After: 120\r\n") != retryText.npos);
		auto noRetry = retryDestination->BuildHTTPRejectionForTesting (second, 80, allow, false, 0);
		assert (noRetry);
		const auto noRetryText = ResponseText (noRetry);
		assert (noRetryText.starts_with ("HTTP/1.1 429 Denied\r\n"));
		assert (noRetryText.find ("Retry-After:") == noRetryText.npos);
		assert (noRetryText.find ("\r\n\r\n<html>") != noRetryText.npos);
	}

	// Custom responses are decoded and bounded; invalid values fail closed.
	{
		std::string decoded, error;
		assert (DecodeHTTPRejectionResponse (
			"HTTP/1.1 418 Teapot\\r\\nContent-Length: 0\\r\\nConnection: close\\r\\n\\r\\n", decoded, error));
		assert (decoded == "HTTP/1.1 418 Teapot\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
		const auto expectedDecoded = decoded;
		assert (!DecodeHTTPRejectionResponse ("", decoded, error));
		assert (!DecodeHTTPRejectionResponse ("NOT HTTP\\r\\n\\r\\n", decoded, error));
		assert (!DecodeHTTPRejectionResponse ("HTTP/1.1 200 OK\\r\\n", decoded, error));
		assert (!DecodeHTTPRejectionResponse ("HTTP/1.1 200 OK\\r\\n\\r\\n\\x", decoded, error));
		assert (!DecodeHTTPRejectionResponse ("HTTP/1.1 200 OK\r\n\r\n", decoded, error));
		assert (!DecodeHTTPRejectionResponse (std::string (MAX_HTTP_REJECTION_RESPONSE_SIZE + 1, 'a'), decoded, error));
		assert (!DecodeHTTPRejectionResponse (
			"HTTP/1.1 200 OK\\r\\nX: " + std::string (MAX_HTTP_REJECTION_RESPONSE_SIZE, 'a') + "\\r\\n\\r\\n", decoded,
			error));
		HTTPRejectionConfig config;
		config.kind = HTTPRejectionConfig::Kind::eCustom;
		config.custom = expectedDecoded;
		auto customDestination = std::make_shared<StreamingDestination> (fixture.owner, 7002);
		auto custom = customDestination->BuildHTTPRejectionForTesting (second, 80, allow, config);
		assert (custom && ResponseText (custom) == expectedDecoded);
		config.custom = "NOT HTTP\r\n\r\n";
		auto rejected = customDestination->BuildHTTPRejectionForTesting (second, 80, allow, config);
		assert (!rejected);
	}

	// Port 443 uses the reset path even with HTTP rejection configured.
	{
		auto resetDestination = std::make_shared<StreamingDestination> (fixture.owner, 7003);
		resetDestination->SetHTTPRejectionPredicate (allow, HTTPRejectionConfig { });
		resetDestination->SetLastPortsForTesting (5555, 443);
		const uint32_t rejectedID = 0x0BAD9999;
		resetDestination->RejectSynForTesting (second, rejectedID, 120);
		assert (resetDestination->GetNumRejectionResetsForTesting () == 1);
		assert (
			resetDestination->AdmitSynForTesting (rejectedID) == StreamingDestination::SynAdmission::eRecentlyClosed);
	}

	// DROP_OVER_LIMIT suppresses the response before any action/reply.
	{
		auto dropDestination = std::make_shared<StreamingDestination> (fixture.owner, 7004);
		dropDestination->SetRejectionAction (StreamAdmission::eReset);
		const uint32_t rejectedID = 0x0BADAAAA;
		dropDestination->RejectSynForTesting (second, rejectedID, 60, true);
		assert (dropDestination->GetNumRejectionResetsForTesting () == 0);
		assert (dropDestination->AdmitSynForTesting (rejectedID) == StreamingDestination::SynAdmission::eAccept);
	}

	// Java DROP_OVER_LIMIT: three per-peer over-limit replies, fourth
	// drops. Total-only limits never trigger the per-peer drop.
	{
		i2p::util::Mapping params;
		params.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, "1");
		Fixture limited (params);
		auto throttleDestination = std::make_shared<StreamingDestination> (limited.owner, 7005);
		i2p::data::Tag<32> peer { };
		peer ()[0] = 7;
		assert (!throttleDestination->RecordThrottleRejectionForTesting (peer, 60, 1000));
		assert (!throttleDestination->RecordThrottleRejectionForTesting (peer, 60, 1001));
		assert (!throttleDestination->RecordThrottleRejectionForTesting (peer, 60, 1002));
		assert (throttleDestination->RecordThrottleRejectionForTesting (peer, 60, 1003));
		assert (!throttleDestination->RecordThrottleRejectionForTesting (peer, 60, 1061));
		auto totalOnly = std::make_shared<StreamingDestination> (fixture.owner, 7006);
		for (int i = 0; i < 8; ++i) assert (!totalOnly->RecordThrottleRejectionForTesting (peer, 60, 1000 + i));
	}

	assert (!destination.GetNumStreams ());
}

void TestPeerListParsing ()
{
	using namespace i2p::stream;
	const auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto hash = keys.GetPublic ()->GetIdentHash ();
	const std::string b32 = hash.ToBase32 ();
	const std::string b64 = hash.ToBase64 ();
	const std::string destination = keys.GetPublic ()->ToBase64 ();
	auto same = [&hash] (const std::optional<i2p::data::IdentHash> & value) { return value && *value == hash; };
	assert (same (ParseStreamingPeerToken (b64)));
	assert (same (ParseStreamingPeerToken (b32)));
	assert (same (ParseStreamingPeerToken (b32 + ".b32.i2p")));
	assert (same (ParseStreamingPeerToken (UpperAscii (b32) + ".B32.I2P")));
	assert (same (ParseStreamingPeerToken (destination)));
	assert (same (ParseStreamingPeerToken (destination + ".i2p")));
	assert (same (ParseStreamingPeerToken (b64 + ".i2p")));
	assert (same (ParseStreamingPeerToken ("http://" + b32 + ".b32.i2p/")));
	assert (same (ParseStreamingPeerToken (b32 + ".b32.i2p.alt")));
	assert (!ParseStreamingPeerToken (""));
	assert (!ParseStreamingPeerToken ("not-a-hash"));
	assert (!ParseStreamingPeerToken (std::string (52, '1')));
	assert (!ParseStreamingPeerToken (b32 + "x"));
	assert (!ParseStreamingPeerToken (destination.substr (0, destination.size () - 2)));
	assert (!ParseStreamingPeerToken ("127.0.0.1"));
	assert (!ParseStreamingPeerToken ("example.com"));

	int resolved = 0;
	const StreamingPeerResolver resolver = [&] (std::string_view host) -> std::optional<i2p::data::IdentHash>
	{
		if (host != "example.i2p") return std::nullopt;
		++resolved;
		return hash;
	};
	assert (same (ParseStreamingPeerToken ("Example.I2P", resolver)));
	assert (resolved == 1);
	assert (!ParseStreamingPeerToken ("unknown.i2p", resolver));
	assert (!ParseStreamingPeerToken ("example.com", resolver));
	assert (resolved == 1);
	assert (!ParseStreamingPeerToken ("example.i2p"));

	const auto otherKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto other = otherKeys.GetPublic ()->GetIdentHash ();
	const std::string list = b32 + ", " + other.ToBase64 () + ";" + b32 + "\tbad\n" + other.ToBase32 () + ".b32.i2p";
	const auto parsed = ParseStreamingPeerList (list);
	assert (parsed.peers.size () == 2 && parsed.invalidEntries == 1 && !parsed.oversized);
	assert (parsed.peers.contains (hash) && parsed.peers.contains (other));
	const auto separators = ParseStreamingPeerList (" ,;\t\r\n");
	assert (separators.peers.empty () && separators.invalidEntries == 0);
	const auto canonical = CanonicalizeStreamingPeerList ("Example.i2p;" + b64, resolver);
	assert (canonical == b32 + " " + b32);
	std::string many;
	for (size_t i = 0; i <= MAX_STREAMING_PEER_LIST_ENTRIES; ++i) many += "x ";
	assert (ParseStreamingPeerList (many).oversized);
	assert (ParseStreamingPeerList (std::string (MAX_STREAMING_PEER_LIST_BYTES + 1, 'x')).oversized);
}

void TestAccessPolicySemantics ()
{
	using namespace i2p::stream;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto hash = keys.GetPublic ()->GetIdentHash ();
	i2p::data::IdentHash other;
	other.Fill (0x33);
	const std::string token = hash.ToBase32 ();

	auto access = ParseStreamingAccessPolicy (true, false, token);
	assert (access.IsActive ());
	assert (access.Check (hash) == StreamRejectionReason::eNone);
	assert (access.Check (other) == StreamRejectionReason::eAccessListDenied);
	assert (ParseStreamingAccessPolicy (true, false, "").Check (hash) == StreamRejectionReason::eAccessListDenied);
	assert (ParseStreamingAccessPolicy (false, true, "").Check (hash) == StreamRejectionReason::eNone);
	auto blacklist = ParseStreamingAccessPolicy (false, true, token);
	assert (blacklist.Check (hash) == StreamRejectionReason::eBlackListDenied);
	assert (blacklist.Check (other) == StreamRejectionReason::eNone);
	auto both = ParseStreamingAccessPolicy (true, true, token);
	assert (both.Check (hash) == StreamRejectionReason::eAccessListDenied);
	assert (both.Check (other) == StreamRejectionReason::eAccessListDenied);
	assert (!ParseStreamingAccessPolicy (false, false, token).IsActive ());
	const auto invalidAccess = ParseStreamingAccessPolicy (true, false, "not-a-peer");
	assert (
		invalidAccess.invalidEntries == 1 && invalidAccess.Check (hash) == StreamRejectionReason::eAccessListDenied);
	const auto invalidBlack = ParseStreamingAccessPolicy (false, true, "not-a-peer");
	assert (invalidBlack.invalidEntries == 1 && invalidBlack.Check (hash) == StreamRejectionReason::eNone);
	std::string many;
	for (size_t i = 0; i <= MAX_STREAMING_PEER_LIST_ENTRIES; ++i) many += "x ";
	const auto oversized = ParseStreamingAccessPolicy (false, true, many);
	assert (oversized.oversized && oversized.Check (hash) == StreamRejectionReason::eBlackListDenied);

	assert (ParseStreamingPeerToken (token));
	StreamingRejectionPolicy policy;
	assert (ParseStreamingLimitAction ("drop", policy));
	assert (policy.action == StreamAdmission::eDrop && !policy.http && policy.actionConfigured);
	assert (ParseStreamingLimitAction ("reset", policy));
	assert (policy.action == StreamAdmission::eReset && !policy.http);
	assert (ParseStreamingLimitAction ("http", policy));
	assert (policy.http && policy.httpConfig.kind == HTTPRejectionConfig::Kind::e429);
	assert (ParseStreamingLimitAction ("http503", policy));
	assert (policy.http && policy.httpConfig.kind == HTTPRejectionConfig::Kind::e503);
	assert (ParseStreamingLimitAction ("HTTP/1.1 418 Teapot\\r\\nContent-Length: 0\\r\\n\\r\\n", policy));
	assert (policy.http && policy.httpConfig.kind == HTTPRejectionConfig::Kind::eCustom
		&& policy.httpConfig.custom.starts_with ("HTTP/1.1 418 Teapot\r\n"));
	assert (!ParseStreamingLimitAction ("bogus", policy));
	assert (policy.action == StreamAdmission::eReset && !policy.http && policy.actionConfigured);
	assert (!ParseStreamingLimitAction ("HTTP/1.1 200 OK\r\n\r\n", policy));
	assert (policy.action == StreamAdmission::eReset && !policy.http);
}

void TestPublicationPolicy ()
{
	using namespace i2p::client;
	using i2p::util::Mapping;
	i2p::data::AuthPublicKey key;
	key.Fill (0x15);
	const auto first = key.ToBase64 ();
	key.Fill (0x35);
	const auto second = key.ToBase64 ();
	const std::string group = I2CP_PARAM_LEASESET_CLIENT_PSK;
	const Mapping policy { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "2" },
		{ I2CP_PARAM_DONT_PUBLISH_LEASESET, "TrUe" }, { I2CP_PARAM_LEASESET_SECRET, "aGVsbG8=" },
		{ I2CP_PARAM_LEASESET_PRIV_KEY, second }, { group + ".0", "client:" + first }, { group + ".1", second } };
	Fixture fixture (policy);
	assert (!fixture.owner->IsPublic () && fixture.owner->IsEncryptedLeaseSet () && fixture.owner->IsPerClientAuth ());
	assert (fixture.owner->WasPublicationDisabled ());
	assert (fixture.owner->MatchesLeaseSetPolicy (policy));
	assert (fixture.owner->MatchesLeaseSetPolicy (Mapping { { group + ".0", first }, { group + ".1", second } }));
	assert (fixture.owner->MatchesLeaseSetPolicy (Mapping { }));
	for (const auto & bad : { Mapping { { I2CP_PARAM_LEASESET_TYPE, "3" } },
			 Mapping { { I2CP_PARAM_LEASESET_SECRET, "d29ybGQ=" } },
			 Mapping { { I2CP_PARAM_LEASESET_PRIV_KEY, first } }, Mapping { { I2CP_PARAM_LEASESET_AUTH_TYPE, "0" } },
			 Mapping { { group + ".1", second } }, Mapping { { group + ".0", first } },
			 Mapping { { group + ".0", first }, { group + ".1", first } },
			 Mapping { { group + ".00", first } }, Mapping { { group + ".32", second } },
			 Mapping { { group + ".0", first }, { group + ".1", "AQ==" } } })
	{
		Mapping update = bad;
		assert (update.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, "false"));
		assert (!fixture.owner->Reconfigure (update));
		assert (!fixture.owner->IsPublic () && fixture.owner->MatchesLeaseSetPolicy (policy));
	}
	for (const auto & bad : { Mapping { { I2CP_PARAM_LEASESET_TYPE, "7" } },
			 Mapping { { I2CP_PARAM_ENABLE_BLACKLIST, "false!" } },
			 Mapping { { I2CP_PARAM_LEASESET_AUTH_TYPE, "0" }, { group + ".0", first } },
			 Mapping { { I2CP_PARAM_LEASESET_AUTH_TYPE, "2" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "1" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "2" },
				 { group + ".0", first }, { group + ".2", second } } })
	{
		bool rejected = false;
		try
		{
			Fixture invalid (bad);
		}
		catch (const std::invalid_argument &)
		{
			rejected = true;
		}
		assert (rejected);
	}
}

void TestDestinationOptionsAndReconfigure ()
{
	using namespace i2p::stream;
	const auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto allowed = keys.GetPublic ()->GetIdentHash ();
	i2p::data::IdentHash other;
	other.Fill (0x44);
	i2p::util::Mapping params {
		{ i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "TRUE" },
		{ i2p::client::I2CP_PARAM_ACCESS_LIST, allowed.ToBase32 () },
		{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, "drop" },
	};
	Fixture fixture (params);
	auto & defaultDestination = *fixture.defaultDestination;
	assert (fixture.owner->MatchesLeaseSetPolicy (params));
	assert (fixture.owner->MatchesLeaseSetPolicy ({ { i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "1" } }));
	assert (!fixture.owner->MatchesLeaseSetPolicy ({ { i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "false" } }));
	assert (!fixture.owner->MatchesLeaseSetPolicy ({ { i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, "true" } }));
	assert (!fixture.owner->MatchesLeaseSetPolicy ({ { i2p::client::I2CP_PARAM_ACCESS_LIST, other.ToBase32 () } }));
	auto portDestination = fixture.owner->CreateStreamingDestination (6001);
	assert (portDestination);
	assert (defaultDestination.EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);
	assert (defaultDestination.EvaluateAccessForTesting (other) == StreamRejectionReason::eAccessListDenied);
	assert (portDestination->EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);
	assert (portDestination->EvaluateAccessForTesting (other) == StreamRejectionReason::eAccessListDenied);
	assert (defaultDestination.GetRejectionAction () == StreamAdmission::eDrop);
	assert (portDestination->GetRejectionAction () == StreamAdmission::eDrop);

	for (const auto * option : { i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST,
			 i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, i2p::client::I2CP_PARAM_DONT_PUBLISH_LEASESET })
	{
		const i2p::util::Mapping invalid { { option, "0suffix" }, { i2p::client::I2CP_PARAM_ACCESS_LIST, "" } };
		assert (!fixture.owner->Reconfigure (invalid) && !fixture.owner->IsPublic ());
		assert (defaultDestination.EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);
		assert (portDestination->EvaluateAccessForTesting (other) == StreamRejectionReason::eAccessListDenied);
	}

	i2p::util::Mapping independent {
		{ i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, "true" },
		{ i2p::client::I2CP_PARAM_ACCESS_LIST, other.ToBase32 () },
	};
	Fixture second (independent);
	assert (second.defaultDestination->EvaluateAccessForTesting (other) == StreamRejectionReason::eBlackListDenied);
	assert (second.defaultDestination->EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);
	assert (defaultDestination.EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);

	// Per-port override remains isolated, then reconfigure updates the
	// destination baseline and existing per-port destinations.
	portDestination->SetRejectionAction (StreamAdmission::eReset);
	assert (portDestination->GetRejectionAction () == StreamAdmission::eReset);
	assert (defaultDestination.GetRejectionAction () == StreamAdmission::eDrop);
	i2p::util::Mapping updated {
		{ i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "false" },
		{ i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, "true" },
		{ i2p::client::I2CP_PARAM_ACCESS_LIST, other.ToBase32 () },
		{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, "http" },
	};
	assert (fixture.owner->Reconfigure (updated));
	assert (defaultDestination.EvaluateAccessForTesting (other) == StreamRejectionReason::eBlackListDenied);
	assert (defaultDestination.EvaluateAccessForTesting (allowed) == StreamRejectionReason::eNone);
	assert (portDestination->EvaluateAccessForTesting (other) == StreamRejectionReason::eBlackListDenied);
	assert (defaultDestination.GetRejectionAction () == StreamAdmission::eReset);
	assert (portDestination->GetRejectionAction () == StreamAdmission::eReset);
	defaultDestination.SetLastPortsForTesting (5555, 80);
	portDestination->SetLastPortsForTesting (5555, 80);
	Packet syn;
	BuildSignedSyn (fixture, syn, 0x0BAD0001);
	const auto http = defaultDestination.RejectSynWithReasonForTesting (
		syn, 0x0BAD0001, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
	assert (http.http && http.payload.starts_with ("HTTP/1.1 429 Denied\r\n"));
	assert (http.payload.find ("Retry-After:") == http.payload.npos);
	const auto overridden = portDestination->RejectSynWithReasonForTesting (
		syn, 0x0BAD0002, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
	assert (!overridden.http && overridden.action == StreamAdmission::eReset);
	portDestination->ResetRejectionAction ();
	const auto restored = portDestination->RejectSynWithReasonForTesting (
		syn, 0x0BAD0003, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
	assert (restored.http && restored.payload.starts_with ("HTTP/1.1 429 Denied\r\n"));
	// A partial reconfigure keeps the existing access policy.
	assert (
		fixture.owner->Reconfigure (i2p::util::Mapping { { i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, "drop" } }));
	assert (defaultDestination.EvaluateAccessForTesting (other) == StreamRejectionReason::eBlackListDenied);
	assert (defaultDestination.GetRejectionAction () == StreamAdmission::eDrop);
}

void TestAccessDeniedBeforeCounters ()
{
	using namespace i2p::stream;
	i2p::data::IdentHash blocked, allowed;
	blocked.Fill (0x51);
	allowed.Fill (0x52);
	static const char * const actions[]
		= { "drop", "reset", "http", "HTTP/1.1 418 Teapot\\r\\nContent-Length: 0\\r\\nConnection: close\\r\\n\\r\\n" };
	for (const char * action : actions)
	{
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, "1" },
			{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, action },
			{ i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "true" },
			{ i2p::client::I2CP_PARAM_ACCESS_LIST, allowed.ToBase32 () },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		auto & throttle = *fixture.owner->GetStreamingConnectionThrottle ();
		const auto decision = destination.EvaluateSynAdmissionForTesting (0x0BAD1001, blocked, blocked);
		assert (decision.admission == StreamingDestination::SynAdmission::eAccessListDenied);
		assert (decision.reason == StreamRejectionReason::eAccessListDenied);
		assert (decision.retryAfter == 0);
		assert (throttle.GetNumPeers () == 0);
		Packet syn;
		BuildSignedSyn (fixture, syn, 0x0BAD1001);
		destination.SetLastPortsForTesting (5555, 443);
		const auto silent = destination.RejectSynWithReasonForTesting (
			syn, 0x0BAD1001, StreamRejectionReason::eAccessListDenied, 0, false);
		assert (!silent.http && silent.payload.empty () && silent.action == StreamAdmission::eDrop);
		assert (destination.GetNumRejectionResetsForTesting () == 0);
		// An allowed peer still gets the fresh throttle budget.
		const auto admitted = destination.EvaluateSynAdmissionForTesting (0x0BAD1002, allowed, allowed);
		assert (admitted.admission == StreamingDestination::SynAdmission::eAccept);
		assert (throttle.GetNumPeers () == 1);
		const auto throttled = destination.EvaluateSynAdmissionForTesting (0x0BAD1003, allowed, allowed);
		assert (throttled.admission == StreamingDestination::SynAdmission::eThrottled);
		assert (throttled.reason == StreamRejectionReason::eThrottled && throttled.retryAfter == 60);
	}
	{
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, "1" },
			{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, "http" },
			{ i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, "true" },
			{ i2p::client::I2CP_PARAM_ACCESS_LIST, blocked.ToBase32 () },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		auto & throttle = *fixture.owner->GetStreamingConnectionThrottle ();
		const auto decision = destination.EvaluateSynAdmissionForTesting (0x0BAD1004, blocked, blocked);
		assert (decision.admission == StreamingDestination::SynAdmission::eBlackListDenied);
		assert (decision.reason == StreamRejectionReason::eBlackListDenied);
		assert (throttle.GetNumPeers () == 0);
		Packet syn;
		BuildSignedSyn (fixture, syn, 0x0BAD1004);
		const auto silent = destination.RejectSynWithReasonForTesting (
			syn, 0x0BAD1004, StreamRejectionReason::eBlackListDenied, 0, false);
		assert (!silent.http && silent.payload.empty () && silent.action == StreamAdmission::eDrop);
		assert (destination.GetNumRejectionResetsForTesting () == 0);
	}
	// Router-wide blacklist is checked before destination throttle
	// counters.
	ResetStreamingGlobalBlacklistForTesting ();
	const auto stats = ConfigureStreamingGlobalBlacklist (blocked.ToBase32 () + " bad-token");
	assert (stats.entries == 1 && stats.invalidEntries == 1);
	{
		i2p::util::Mapping params { { i2p::client::I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, "1" } };
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		auto & throttle = *fixture.owner->GetStreamingConnectionThrottle ();
		const auto denied = destination.EvaluateSynAdmissionForTesting (0x0BAD1005, blocked, blocked);
		assert (denied.admission == StreamingDestination::SynAdmission::eBlackListDenied);
		assert (denied.reason == StreamRejectionReason::eBlackListDenied);
		assert (throttle.GetNumPeers () == 0);
		const auto admitted = destination.EvaluateSynAdmissionForTesting (0x0BAD1006, allowed, allowed);
		assert (admitted.admission == StreamingDestination::SynAdmission::eAccept);
		assert (throttle.GetNumPeers () == 1);
		const auto throttled = destination.EvaluateSynAdmissionForTesting (0x0BAD1007, allowed, allowed);
		assert (throttled.admission == StreamingDestination::SynAdmission::eThrottled);
	}
	ResetStreamingGlobalBlacklistForTesting ();
}

void TestFilterRejectionActions ()
{
	using namespace i2p::stream;
	const std::string custom = "HTTP/1.1 418 Teapot\\r\\nContent-Length: 0\\r\\nConnection: close\\r\\n\\r\\n";
	const std::string expectedCustom = "HTTP/1.1 418 Teapot\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	const std::string actions[] = { "drop", "reset", "http", "http503", custom };
	for (size_t index = 0; index < std::size (actions); ++index)
	{
		const auto & action = actions[index];
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, action },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		destination.SetAdmissionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return StreamAdmission::eDrop; });
		destination.SetLastPortsForTesting (5555, 80);
		Packet syn;
		const uint32_t id = 0x0BAD2001 + static_cast<uint32_t> (index * 2);
		BuildSignedSyn (fixture, syn, id);
		const auto decision = destination.EvaluateIncomingDecisionForTesting (syn);
		assert (decision.admission == StreamAdmission::eDrop);
		assert (decision.reason == StreamRejectionReason::eFilterDenied);
		assert (decision.retryAfter == 0);
		const auto outcome = destination.RejectSynWithReasonForTesting (
			syn, id, StreamRejectionReason::eFilterDenied, 0, false, decision.admission);
		if (action == "drop")
		{
			assert (!outcome.http && outcome.action == StreamAdmission::eDrop);
			assert (destination.GetNumRejectionResetsForTesting () == 0);
		}
		else if (action == "reset")
		{
			assert (!outcome.http && outcome.action == StreamAdmission::eReset);
			assert (destination.GetNumRejectionResetsForTesting () == 1);
		}
		else
		{
			assert (outcome.http && outcome.payload.find ("Retry-After:") == outcome.payload.npos);
			if (action == "http")
				assert (outcome.payload.starts_with ("HTTP/1.1 429 Denied\r\n"));
			else if (action == "http503")
				assert (outcome.payload.starts_with ("HTTP/1.1 503 Service Unavailable\r\n"));
			else
				assert (outcome.payload == expectedCustom);
		}
		// Port 443 forces the reset shape for non-drop actions.
		const auto resets = destination.GetNumRejectionResetsForTesting ();
		destination.SetLastPortsForTesting (5555, 443);
		const auto port443 = destination.RejectSynWithReasonForTesting (
			syn, id + 1, StreamRejectionReason::eFilterDenied, 0, false, decision.admission);
		if (action == "drop")
			assert (!port443.http && port443.action == StreamAdmission::eDrop
				&& destination.GetNumRejectionResetsForTesting () == resets);
		else
			assert (!port443.http && port443.action == StreamAdmission::eReset
				&& destination.GetNumRejectionResetsForTesting () == resets + 1);
	}
	// Explicit HTTP rejection config (server-tunnel HTTP path) also
	// replies to filter denials with 429 and no Retry-After.
	{
		Fixture fixture;
		auto & destination = *fixture.defaultDestination;
		destination.SetAdmissionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return StreamAdmission::eDrop; });
		destination.SetHTTPRejectionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return true; }, HTTPRejectionConfig { });
		destination.SetLastPortsForTesting (5555, 80);
		Packet syn;
		BuildSignedSyn (fixture, syn, 0x0BAD2101);
		const auto outcome = destination.RejectSynWithReasonForTesting (
			syn, 0x0BAD2101, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
		assert (outcome.http && outcome.payload.starts_with ("HTTP/1.1 429 Denied\r\n"));
		assert (outcome.payload.find ("Retry-After:") == outcome.payload.npos);
	}
	// Legacy filter denial without destination limitAction keeps the
	// predicate's drop action.
	{
		Fixture fixture;
		auto & destination = *fixture.defaultDestination;
		destination.SetAdmissionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return StreamAdmission::eDrop; });
		destination.SetLastPortsForTesting (5555, 80);
		Packet syn;
		BuildSignedSyn (fixture, syn, 0x0BAD2102);
		const auto outcome = destination.RejectSynWithReasonForTesting (
			syn, 0x0BAD2102, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
		assert (!outcome.http && outcome.action == StreamAdmission::eDrop);
	}
	// Invalid limitAction falls back to reset.
	{
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_STREAMING_LIMIT_ACTION, "bogus" },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		destination.SetAdmissionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return StreamAdmission::eDrop; });
		destination.SetLastPortsForTesting (5555, 80);
		Packet syn;
		BuildSignedSyn (fixture, syn, 0x0BAD2103);
		const auto outcome = destination.RejectSynWithReasonForTesting (
			syn, 0x0BAD2103, StreamRejectionReason::eFilterDenied, 0, false, StreamAdmission::eDrop);
		assert (!outcome.http && outcome.action == StreamAdmission::eReset);
	}
}

void TestPingAndEchoPolicy ()
{
	using namespace i2p::stream;
	const auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto hash = keys.GetPublic ()->GetIdentHash ();
	const std::string identity = keys.GetPublic ()->ToBase64 ();
	Packet echo;
	BuildEcho (keys, echo, 0x1234, 0x0BAD3001);
	Packet unsolicited;
	BuildEcho (keys, unsolicited, 0, 0x0BAD3002);
	auto dispatchUnsupported = [&] (StreamingDestination & destination, const Packet & packet)
	{
		int pongs = 0;
		destination.SetPongHandler ([&pongs] (const i2p::data::IdentHash *) { ++pongs; });
		DispatchEcho (destination, packet);
		return pongs;
	};
	// Allowed control without policy.
	{
		Fixture fixture;
		assert (dispatchUnsupported (*fixture.defaultDestination, unsolicited) == 1);
		assert (fixture.defaultDestination->IsEchoAllowedForTesting (echo));
	}
	// Destination access list denies ping and echo silently.
	{
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_ENABLE_ACCESS_LIST, "true" },
			{ i2p::client::I2CP_PARAM_ACCESS_LIST, std::string () },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		assert (!destination.IsEchoAllowedForTesting (echo));
		assert (dispatchUnsupported (destination, unsolicited) == 0);
		assert (destination.GetNumRejectionResetsForTesting () == 0);
	}
	// Destination blacklist and global blacklist deny ping and echo.
	{
		i2p::util::Mapping params {
			{ i2p::client::I2CP_PARAM_ENABLE_BLACKLIST, "true" },
			{ i2p::client::I2CP_PARAM_ACCESS_LIST, hash.ToBase32 () },
		};
		Fixture fixture (params);
		auto & destination = *fixture.defaultDestination;
		assert (!destination.IsEchoAllowedForTesting (echo));
		assert (dispatchUnsupported (destination, unsolicited) == 0);
	}
	{
		ResetStreamingGlobalBlacklistForTesting ();
		ConfigureStreamingGlobalBlacklist (identity);
		Fixture fixture;
		auto & destination = *fixture.defaultDestination;
		assert (!destination.IsEchoAllowedForTesting (echo));
		assert (dispatchUnsupported (destination, unsolicited) == 0);
		ResetStreamingGlobalBlacklistForTesting ();
	}
	// Server-tunnel filter denies unsolicited echo/ping silently.
	{
		Fixture fixture;
		auto & destination = *fixture.defaultDestination;
		destination.SetAdmissionPredicate (
			[] (const i2p::data::IdentHash &, uint16_t) { return StreamAdmission::eDrop; });
		assert (!destination.IsEchoAllowedForTesting (echo));
		assert (dispatchUnsupported (destination, unsolicited) == 0);
		assert (destination.GetNumRejectionResetsForTesting () == 0);
	}
}

} // namespace

int main ()
{
	Fixture fixture;
	TestHTTPResponse (fixture);
	auto & defaultDestination = *fixture.defaultDestination;
	auto & portDestination = *fixture.portDestination;
	assert (defaultDestination.GetLocalPort () == 0);
	assert (portDestination.GetLocalPort () == 5555);

	// Without a predicate every SYN is admitted and the historical RESET
	// action stays in place for the streaming limits.
	i2p::data::IdentHash peer;
	peer.Fill (0x42);
	assert (!defaultDestination.IsAdmissionPredicateSet ());
	assert (defaultDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);
	assert (defaultDestination.GetRejectionAction () == StreamAdmission::eReset);

	const auto denied = [] (const i2p::data::IdentHash & peer, uint16_t port) -> StreamAdmission
	{
		(void)peer;
		// Only the port-specific predicate refuses, so the same identity is
		// allowed on the default destination.
		return port == 5555 ? StreamAdmission::eDrop : StreamAdmission::eAllow;
	};
	portDestination.SetAdmissionPredicate (denied);
	assert (portDestination.IsAdmissionPredicateSet ());
	assert (!defaultDestination.IsAdmissionPredicateSet ());

	assert (portDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eDrop);
	assert (defaultDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);

	// Per-port isolation: a second predicate on another destination must
	// not change the first one.
	const auto resetAll
		= [] (const i2p::data::IdentHash &, uint16_t) -> StreamAdmission { return StreamAdmission::eReset; };
	auto otherDestination = std::make_shared<StreamingDestination> (fixture.owner, 6666);
	otherDestination->SetAdmissionPredicate (resetAll);
	assert (portDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eDrop);
	assert (otherDestination->EvaluateAdmissionForTesting (peer) == StreamAdmission::eReset);
	assert (defaultDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);

	// A dropped admission is silent: no RESET is built, the connection is
	// not remembered as recently closed and no stream reaches the acceptor
	// queue.
	{
		const uint32_t receiveStreamID = 0x0BADF00D;
		assert (portDestination.GetNumRejectionResetsForTesting () == 0);
		assert (portDestination.ApplyAdmissionForTesting (receiveStreamID, peer) == StreamAdmission::eDrop);
		assert (portDestination.GetNumRejectionResetsForTesting () == 0);
		assert (portDestination.GetNumPendingIncomingForTesting () == 0);
		assert (portDestination.GetNumStreams () == 0);
		// A retransmitted SYN is not remembered, so it is dropped again
		// rather than answered with a RESET.
		assert (portDestination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);
	}

	// A reset admission answers with exactly one signed RESET and
	// remembers the connection as closed so a retransmission cannot reopen
	// it.
	{
		const uint32_t receiveStreamID = 0x0BADBEEF;
		assert (otherDestination->GetNumRejectionResetsForTesting () == 0);
		assert (otherDestination->ApplyAdmissionForTesting (receiveStreamID, peer) == StreamAdmission::eReset);
		assert (otherDestination->GetNumRejectionResetsForTesting () == 1);
		assert (otherDestination->GetNumPendingIncomingForTesting () == 0);
		assert (otherDestination->GetNumStreams () == 0);
		assert (otherDestination->AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eRecentlyClosed);
	}

	// limitAction maps onto the rejection action used for streaming
	// limits:
	// `drop` is silent, the default resets.
	portDestination.SetRejectionAction (StreamAdmission::eDrop);
	assert (portDestination.GetRejectionAction () == StreamAdmission::eDrop);
	{
		const uint32_t receiveStreamID = 0x0BAD1234;
		assert (portDestination.ApplyRejectionActionForTesting (receiveStreamID) == StreamAdmission::eDrop);
		assert (portDestination.GetNumRejectionResetsForTesting () == 0);
		assert (portDestination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);
	}
	portDestination.SetRejectionAction (StreamAdmission::eReset);
	{
		const uint32_t receiveStreamID = 0x0BAD5678;
		assert (portDestination.ApplyRejectionActionForTesting (receiveStreamID) == StreamAdmission::eReset);
		assert (portDestination.GetNumRejectionResetsForTesting () == 1);
		assert (portDestination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eRecentlyClosed);
	}

	// Removing the predicate restores the allow-all behaviour.
	portDestination.ResetAdmissionPredicate ();
	assert (!portDestination.IsAdmissionPredicateSet ());
	assert (portDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);

	// An access-filter denial flows through the same seam: a deny-all
	// definition refuses the peer.
	{
		auto denyAll = std::make_shared<i2p::client::TunnelAccessFilter> (i2p::client::FilterDefinition::DenyAll ());
		defaultDestination.SetAdmissionPredicate (
			[denyAll] (const i2p::data::IdentHash & peer, uint16_t) -> StreamAdmission
			{ return denyAll->Evaluate (peer, 1000).allow ? StreamAdmission::eAllow : StreamAdmission::eDrop; });
		assert (defaultDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eDrop);
	}
	defaultDestination.ResetAdmissionPredicate ();

	// Teardown without an io thread releases the internal state.
	defaultDestination.StopForTesting ();
	otherDestination->StopForTesting ();
	TestPeerListParsing ();
	TestAccessPolicySemantics ();
	TestPublicationPolicy ();
	TestDestinationOptionsAndReconfigure ();
	TestAccessDeniedBeforeCounters ();
	TestFilterRejectionActions ();
	TestPingAndEchoPolicy ();
	return 0;
}
