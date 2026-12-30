/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test log diagnostic sink.
 *
 * Pins the contract that tests/log-support.cpp relies on: a
 * synchronous sink observes every record on the calling thread,
 * receives the same sanitized and size-bounded copy as the
 * administrative ring, does not replace the ring, and can be removed.
 * A failure here would make every other test's CI diagnostics silently
 * empty.
 *
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Log.h"
#include "LogText.h"

namespace
{
struct BrokenField
{
	bool throws;
};

std::ostream & operator<< (std::ostream & stream, BrokenField field)
{
	stream << "partial-field";
	if (field.throws) throw std::runtime_error ("synthetic formatting failure");
	stream.exceptions (std::ios::goodbit);
	stream.setstate (std::ios::failbit);
	return stream;
}

void TestFatalCallback ()
{
	auto previous = i2p::log::GetThrowFunction ();
	std::vector<std::string> messages;
	i2p::log::SetThrowFunction ([&] (const std::string & text)
		{
			messages.push_back (text);
			throw std::runtime_error ("synthetic callback failure");
		});
	ThrowFatal ("failure\npsk=synthetic");
	ThrowFatal (BrokenField { true });
	const std::string exact (i2p::log::LOG_QUEUE_MAX_TEXT, 'x');
	ThrowFatal (exact);
	ThrowFatal (exact, std::string (exact.size (), 'y'));
	ThrowFatal ("password=", exact, "suffix");
	i2p::log::SetThrowFunction (std::move (previous));
	assert (messages.size () == 4);
	assert (messages.front () == "failure psk=<redacted>");
	assert (messages[1] == exact);
	assert (messages[2].size () == exact.size () && messages[2].ends_with (i2p::log::text::Truncated));
	assert (messages[3] == "password=<redacted>...[truncated]");
}
}

int main ()
{
	i2p::log::Log & logger = i2p::log::Logger ();
	// The common test initializer can set a different threshold and
	// publish its own diagnostics before main.
	logger.SetLogLevel ("INFO");
	assert (logger.GetLogLevel () == eLogInfo);
	const auto startup = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	const auto cursor = startup.empty () ? 0 : startup.back ().sequence;

	std::vector<std::string> captured;
	std::vector<LogLevel> levels;
	logger.SetSynchronousSink (
		[&captured, &levels] (LogLevel level, std::time_t, std::string_view text)
		{
			levels.push_back (level);
			captured.emplace_back (text);
		});

	LogPrint (eLogWarning, "diagnostic ", 42, " text");
	assert (levels.size () == 1 && captured.size () == 1);
	assert (levels.front () == eLogWarning);
	assert (captured.front () == "diagnostic 42 text");

	// The sink sees the sanitized copy: C0 controls other than TAB are
	// flattened, and the record is capped like the ring copy.
	LogPrint (eLogError, "line\r\nnext");
	assert (captured.size () == 2);
	assert (captured.back () == "line  next");

	const std::string oversize (4000, 'x');
	LogPrint (eLogInfo, oversize);
	assert (captured.size () == 3);
	assert (captured.back ().size () == i2p::log::LOG_RECENT_TEXT_LIMIT);
	assert (captured.back () == std::string (i2p::log::LOG_RECENT_TEXT_LIMIT, 'x'));
	LogPrint (eLogWarning, R"(bad {"token": "first\" second", "id": 1})");
	assert (captured.back () == R"(bad {"token": <redacted>, "id": 1})");
	LogPrint (eLogWarning, "Proxy-Authorization: Basic synthetic");
	assert (captured.back () == "Proxy-Authorization: <redacted>");
	LogPrint (eLogWarning, R"({"auth_token": "synthetic", "id": 2})");
	assert (captured.back () == R"({"auth_token": <redacted>, "id": 2})");
	LogPrint (eLogWarning, "token=\xE2\x80\xA8 synthetic");
	assert (captured.back () == "token=  <redacted>");
	LogPrint (eLogWarning, "passwd=\xFF synthetic");
	assert (captured.back () == "passwd=? <redacted>");
	LogPrint (eLogWarning, "peer ", boost::asio::ip::tcp::endpoint (boost::asio::ip::address_v4::loopback (), 8080));
	assert (captured.back () == "peer 127.0.0.1:8080");
	logger.SetLogLevel ("synthetic-value");
	assert (logger.GetLogLevel () == eLogInfo && captured.back () == "Log: Unknown log level");
	LogPrint (eLogWarning, "tab\t", "\x1b\x7f\xc2\x9b\xe2\x80\xae");
	assert (captured.back () == "tab\t    ");
	const std::string prefix (i2p::log::LOG_RECENT_TEXT_LIMIT - 1, 'x');
	LogPrint (eLogWarning, prefix, "\xc3\xa9");
	assert (captured.back () == prefix);

	// A partial insertion cannot be published, including when a formatter
	// only sets failbit. The next complete diagnostic still works.
	const auto displayed = captured.size ();
	const auto drops = logger.GetDroppedCount ();
	LogPrint (eLogError, BrokenField { true });
	LogPrint (eLogError, BrokenField { false });
	assert (logger.GetDroppedCount () == drops + 2 && captured.size () == displayed);
	TestFatalCallback ();

	// Synchronous delivery does not replace the administrative ring.
	auto recent = logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY);
	assert (!recent.empty () && recent.back ().text == prefix);
	assert (recent.size () == captured.size ());
	for (const auto & record : recent)
	{
		assert (record.text.find ("synthetic") == std::string::npos);
		assert (record.text.find ("second") == std::string::npos);
	}
	size_t ringMatches = 0;
	for (const auto & record : recent)
		if (record.text == "diagnostic 42 text" && record.level == eLogWarning) ++ringMatches;
	assert (ringMatches == 1);

	// A temporary level admits fixed events only in the selected component.
	using Clock = i2p::log::Log::Clock;
	const auto now = Clock::time_point (std::chrono::seconds (100));
	assert (!logger.SetOverride (8, eLogDebug, 1, now));
	assert (logger.SetOverride (7, eLogInfo, 1, now));
	assert (logger.Override (7, now).first == eLogInfo);
	assert (!logger.SetOverride (1, eLogNone, 1, now));
	assert (!logger.SetOverride (1, eLogDebug, 901, now));
	assert (logger.SetOverride (1, eLogDebug, 1, now));
	assert (logger.Override (1, now + std::chrono::milliseconds (999)).second == 1);
	assert (!logger.Override (1, now + std::chrono::seconds (1)).second);
	logger.SetLogLevel ("info");
	assert (logger.SetOverride (1, eLogDebug, 300));
	const size_t previous = captured.size ();
	ComponentEvent (DiagnosticComponent::SSU2, eLogDebug, "selected");
	ComponentEvent (DiagnosticComponent::NetDb, eLogDebug, "unrelated");
	assert (captured.size () == previous + 1 && captured.back () == "selected");
	assert (logger.SetOverride (1, eLogDebug, 0));
	assert (!logger.Override (1).second);

	// An empty function removes the sink; later records must not reach a
	// callback that no longer exists.
	logger.SetSynchronousSink ({ });
	const size_t before = captured.size ();
	LogPrint (eLogCritical, "after removal");
	assert (captured.size () == before);
	// ... but they are still recorded in the ring.
	auto after = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	bool found = false;
	for (const auto & record : after)
		if (record.text == "after removal" && record.level == eLogCritical) found = true;
	assert (found);

	return 0;
}
