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
 * replies.
 *
 */

#include <cassert>
#include <chrono>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <memory>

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
		defaultDestination = std::make_shared<StreamingDestination> (owner);
		portDestination = std::make_shared<StreamingDestination> (owner, 5555);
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
	syn = Packet {};
	syn.len = 24 + size + signature;
	assert (syn.len <= sizeof (syn.buf));
	std::memset (syn.buf, 0, syn.len);
	htobe32buf (syn.buf + 4, receiveStreamID);
	htobe16buf (syn.buf + 18, PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_FROM_INCLUDED
		| PACKET_FLAG_DELAY_REQUESTED | PACKET_FLAG_SIGNATURE_INCLUDED);
	htobe16buf (syn.buf + 20, static_cast<uint16_t> (syn.len - 22));
	assert (id->ToBuffer (syn.buf + 24, size) == size);
	assert (keys.SignVerified ({ syn.buf, syn.len }, { syn.buf + 24 + size, signature }));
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
	destination.SetAdmissionPredicate ([&charged] (const auto &, uint16_t)
		{
			++charged;
			return StreamAdmission::eAllow;
		}, true);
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
			"HTTP/1.1 200 OK\\r\\nX: " + std::string (MAX_HTTP_REJECTION_RESPONSE_SIZE, 'a') + "\\r\\n\\r\\n",
			decoded, error));
		HTTPRejectionConfig config;
		config.kind = HTTPRejectionConfig::Kind::eCustom;
		config.custom = expectedDecoded;
		auto customDestination = std::make_shared<StreamingDestination> (fixture.owner, 7002);
		auto custom = customDestination->BuildHTTPRejectionForTesting (second, 80, allow, config);
		assert (custom && ResponseText (custom) == expectedDecoded);
		config.custom = "HTTP/1.1 200 OK\r\n\r\n";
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
		assert (resetDestination->AdmitSynForTesting (rejectedID)
			== StreamingDestination::SynAdmission::eRecentlyClosed);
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
		for (int i = 0; i < 8; ++i)
			assert (!totalOnly->RecordThrottleRejectionForTesting (peer, 60, 1000 + i));
	}

	assert (!destination.GetNumStreams ());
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
	return 0;
}
