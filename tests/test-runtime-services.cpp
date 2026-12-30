/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test runtime services.
 *
 * Exercises the closed ADMIN SERVICE-SET parser, the shared TUI service
 * status rows, and ClientContext's runtime SAM/BOB/I2CP lifecycle. All
 * listeners bind loopback port zero and the test removes no files or
 * configuration entries.
 *
 * This test uses the shared dispatcher for the SERVICES status rows, so
 * its CMake registration must include daemon/TuiServerCommon.cpp and the
 * daemon include directory like test-tui-live-config. It is intentionally
 * not registered in this change; the coordinator owns CMake wiring and
 * the full daemon integration test.
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <boost/program_options/variables_map.hpp>

#include "Config.h"
#include "ClientContext.h"
#include "TuiProtocol.h"
#include "daemon/TuiServerCommon.h"

namespace i2p::client
{
struct RuntimeServiceTestAccess
{
	static std::mutex & Lifecycle (ClientContext & registry) { return registry.m_TunnelLifecycle; }
};
}

namespace
{
using namespace i2p::tui;

template <typename T> void SetConfig (const char * name, const T & value)
{
	i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false));
}

template <typename T> T GetConfig (const char * name)
{
	T value { };
	i2p::config::GetOption (name, value);
	return value;
}

bool Running (const i2p::client::RuntimeServiceStates & states, i2p::client::RuntimeService service)
{
	switch (service)
	{
	case i2p::client::RuntimeService::Sam: return states.sam.running;
	case i2p::client::RuntimeService::Bob: return states.bob.running;
	case i2p::client::RuntimeService::I2CP: return states.i2cp.running;
	}
	return false;
}

void ConfigureServices ()
{
	SetConfig ("sam.enabled", true);
	SetConfig ("sam.address", std::string ("127.0.0.1"));
	SetConfig ("sam.port", static_cast<uint16_t> (0));
	SetConfig ("sam.portudp", static_cast<uint16_t> (0));
	SetConfig ("sam.singlethread", false);
	SetConfig ("sam.auth", false);
	SetConfig ("sam.tls", false);
	SetConfig ("sam.pinginterval", static_cast<uint16_t> (0));

	SetConfig ("bob.enabled", true);
	SetConfig ("bob.address", std::string ("127.0.0.1"));
	SetConfig ("bob.port", static_cast<uint16_t> (0));

	SetConfig ("i2cp.enabled", true);
	SetConfig ("i2cp.address", std::string ("127.0.0.1"));
	SetConfig ("i2cp.port", static_cast<uint16_t> (0));
	SetConfig ("i2cp.singlethread", false);
	SetConfig ("i2cp.auth", false);
	SetConfig ("i2cp.tls", false);
	SetConfig ("i2cp.authstrict", true);

	SetConfig ("i2pcontrol.enabled", false);
}

void TestServiceSetParser ()
{
	struct Expected
	{
		const char * text;
		AdminServiceId id;
		bool enabled;
	};
	const Expected valid[] = {
		{ "I2PDTUI/1 ADMIN SERVICE-SET sam ON", AdminServiceId::Sam, true },
		{ "I2PDTUI/1 ADMIN SERVICE-SET sam OFF", AdminServiceId::Sam, false },
		{ "I2PDTUI/1 ADMIN SERVICE-SET bob ON", AdminServiceId::Bob, true },
		{ "I2PDTUI/1 ADMIN SERVICE-SET bob OFF", AdminServiceId::Bob, false },
		{ "I2PDTUI/1 ADMIN SERVICE-SET i2cp ON", AdminServiceId::I2CP, true },
		{ "I2PDTUI/1 ADMIN SERVICE-SET i2cp OFF", AdminServiceId::I2CP, false },
		{ "I2PDTUI/1 ADMIN SERVICE-SET i2pcontrol ON", AdminServiceId::I2PControl, true },
		{ "I2PDTUI/1 ADMIN SERVICE-SET i2pcontrol OFF", AdminServiceId::I2PControl, false },
	};
	for (const auto & expected : valid)
	{
		const auto request = ParseRequest (expected.text);
		assert (request && request->type == RequestType::AdminServiceSet);
		assert (request->adminService == expected.id && request->enabled == expected.enabled);
	}
	const char * invalid[] = {
		"I2PDTUI/1 ADMIN SERVICE-SET",
		"I2PDTUI/1 ADMIN SERVICE-SET sam",
		"I2PDTUI/1 ADMIN SERVICE-SET sam on",
		"I2PDTUI/1 ADMIN SERVICE-SET SAM ON",
		"I2PDTUI/1 ADMIN SERVICE-SET Sam ON",
		"I2PDTUI/1 ADMIN SERVICE-SET unknown ON",
		"I2PDTUI/1 ADMIN SERVICE-SET sam ON extra",
		"I2PDTUI/1 ADMIN SERVICE-SET sam OFF extra",
		"I2PDTUI/1 ADMIN SERVICE-SET sam yes",
		"I2PDTUI/1 ADMIN SERVICE-SET sam ON OFF",
		"I2PDTUI/1 ADMIN SERVICE-SET sam ON\t",
		"I2PDTUI/1 ADMIN SERVICE-SET 0123456789abcdef ON",
		"I2PDTUI/1 ADMIN SERVICE-SET sam ON\r",
	};
	for (const auto * text : invalid) assert (!ParseRequest (text));
	assert (AdminServiceName (AdminServiceId::Sam) == "sam");
	assert (AdminServiceName (AdminServiceId::Bob) == "bob");
	assert (AdminServiceName (AdminServiceId::I2CP) == "i2cp");
	assert (AdminServiceName (AdminServiceId::I2PControl) == "i2pcontrol");
	const auto parsed = ParseAdminServiceId ("i2pcontrol");
	assert (parsed && *parsed == AdminServiceId::I2PControl);
	assert (!ParseAdminServiceId ("I2PControl"));
}

std::mutex g_CaptureMutex;
AdminCommand g_LastCommand { };
unsigned g_CaptureCount = 0;

void CapturingExecutor (const AdminCommand & command, AdminCommandResult & result)
{
	{
		std::lock_guard lock (g_CaptureMutex);
		g_LastCommand = command;
		++g_CaptureCount;
	}
	result = AdminCommandResult { };
	result.code = AdminResultCode::Ok;
	if (command.kind == AdminCommandKind::ServiceSet)
	{
		result.outcome = command.enabled ? AdminOutcome::Started : AdminOutcome::Stopped;
		result.enabled = command.enabled;
		result.value = command.enabled ? 1 : 0;
		std::snprintf (result.message, sizeof (result.message), "captured");
		result.messageLength = std::string_view (result.message).size ();
	}
}

struct Reply
{
	bool ok = false;
	ErrorCode error = ErrorCode::None;
	std::string payload;
};

Reply SendRequest (std::string_view line)
{
	const auto result = Dispatch (line);
	Reply reply;
	const auto newline = result.response.find ('\n');
	assert (newline != std::string::npos);
	const auto header = ParseResponseHeader (std::string_view (result.response).substr (0, newline));
	assert (header.has_value ());
	reply.ok = header->status == ResponseStatus::Ok;
	reply.error = header->errorCode;
	reply.payload = result.response.substr (newline + 1, header->payloadSize);
	return reply;
}

std::map<std::string, std::string> Fields (const std::string & payload)
{
	std::map<std::string, std::string> fields;
	size_t start = 0;
	while (start < payload.size ())
	{
		const auto end = payload.find ('\n', start);
		const auto line
			= std::string_view (payload).substr (start, end == std::string::npos ? std::string::npos : end - start);
		const auto equals = line.find ('=');
		if (equals != std::string_view::npos && equals != 0)
			fields[std::string (line.substr (0, equals))] = UnescapeValue (line.substr (equals + 1));
		if (end == std::string::npos) break;
		start = end + 1;
	}
	return fields;
}

bool HasRuntimeRow (const std::string & payload, std::string_view id, bool running, bool configured)
{
	const std::string expected
		= "runtime.service=" + std::string (id) + "|" + (running ? "1" : "0") + "|" + (configured ? "1" : "0");
	size_t start = 0;
	while (start < payload.size ())
	{
		const auto end = payload.find ('\n', start);
		const auto line = payload.substr (start, end == std::string::npos ? std::string::npos : end - start);
		if (line == expected) return true;
		if (end == std::string::npos) break;
		start = end + 1;
	}
	return false;
}

void TestAdminDispatch ()
{
	g_CaptureCount = 0;
	g_LastCommand = AdminCommand { };
	assert (StartAdminCommandQueue (&CapturingExecutor));
	const auto response = SendRequest ("I2PDTUI/1 ADMIN SERVICE-SET bob OFF");
	assert (response.ok);
	const auto fields = Fields (response.payload);
	assert (fields.at ("admin") == "service-set");
	assert (fields.at ("service") == "bob");
	assert (fields.at ("result") == "ok");
	assert (fields.at ("code") == "ok");
	assert (fields.at ("outcome") == "stopped");
	assert (fields.at ("running") == "0");
	assert (g_CaptureCount == 1);
	{
		std::lock_guard lock (g_CaptureMutex);
		assert (g_LastCommand.kind == AdminCommandKind::ServiceSet);
		assert (g_LastCommand.service == AdminServiceId::Bob);
		assert (!g_LastCommand.enabled);
	}
	const auto rejected = SendRequest ("I2PDTUI/1 ADMIN SERVICE-SET SAM ON");
	assert (!rejected.ok && rejected.error == ErrorCode::BadArgument);
	assert (g_CaptureCount == 1);
	StopAdminCommandQueue ();
}

void TestClientContextLifecycle ()
{
	ConfigureServices ();
	i2p::client::ClientContext registry;
	const auto optionCount = i2p::config::m_Options.size ();
	std::string error;
	auto states = registry.GetRuntimeServiceStates ();
	assert (!states.sam.running && !states.bob.running && !states.i2cp.running);
	assert (states.sam.configured && states.bob.configured && states.i2cp.configured);

	for (const auto service :
		{ i2p::client::RuntimeService::Sam, i2p::client::RuntimeService::Bob, i2p::client::RuntimeService::I2CP })
	{
		error = "sentinel";
		assert (registry.SetRuntimeService (service, true, error) == i2p::client::RuntimeServiceTransition::Started);
		assert (error.empty ());
		states = registry.GetRuntimeServiceStates ();
		assert (Running (states, service));
		assert (
			registry.SetRuntimeService (service, true, error) == i2p::client::RuntimeServiceTransition::AlreadyRunning);
		assert (Running (registry.GetRuntimeServiceStates (), service));
		assert (registry.SetRuntimeService (service, false, error) == i2p::client::RuntimeServiceTransition::Stopped);
		states = registry.GetRuntimeServiceStates ();
		assert (!Running (states, service));
		if (service == i2p::client::RuntimeService::Sam) assert (registry.GetSAMBridge () == nullptr);
		if (service == i2p::client::RuntimeService::Bob) assert (registry.GetBOBCommandChannel () == nullptr);
		if (service == i2p::client::RuntimeService::I2CP) assert (registry.GetI2CPServer () == nullptr);
		assert (registry.SetRuntimeService (service, false, error)
			== i2p::client::RuntimeServiceTransition::AlreadyStopped);
	}
	// Runtime transitions must not add, remove or alter configuration.
	assert (i2p::config::m_Options.size () == optionCount);
	assert (GetConfig<bool> ("sam.enabled"));
	assert (GetConfig<bool> ("bob.enabled"));
	assert (GetConfig<bool> ("i2cp.enabled"));
	assert (GetConfig<std::string> ("bob.address") == "127.0.0.1");

	// A failed start leaves the service stopped and returns a bounded
	// diagnostic without changing the configured value.
	SetConfig ("bob.address", std::string ("not-an-address"));
	error.clear ();
	assert (registry.SetRuntimeService (i2p::client::RuntimeService::Bob, true, error)
		== i2p::client::RuntimeServiceTransition::Failed);
	assert (!error.empty ());
	assert (!registry.GetRuntimeServiceStates ().bob.running);
	assert (registry.GetBOBCommandChannel () == nullptr);
	assert (GetConfig<std::string> ("bob.address") == "not-an-address");
	SetConfig ("bob.address", std::string ("127.0.0.1"));
	assert (registry.SetRuntimeService (i2p::client::RuntimeService::Bob, true, error)
		== i2p::client::RuntimeServiceTransition::Started);
	assert (registry.SetRuntimeService (i2p::client::RuntimeService::Bob, false, error)
		== i2p::client::RuntimeServiceTransition::Stopped);

	// Non-loopback SAM without authentication and TLS is refused by the
	// existing listener policy before any bind.
	SetConfig ("sam.address", std::string ("192.0.2.1"));
	SetConfig ("sam.auth", false);
	SetConfig ("sam.tls", false);
	error.clear ();
	assert (registry.SetRuntimeService (i2p::client::RuntimeService::Sam, true, error)
		== i2p::client::RuntimeServiceTransition::Failed);
	assert (!error.empty ());
	assert (!registry.GetRuntimeServiceStates ().sam.running);
	assert (registry.GetSAMBridge () == nullptr);
	assert (GetConfig<std::string> ("sam.address") == "192.0.2.1");
	SetConfig ("sam.address", std::string ("127.0.0.1"));

	// SetRuntimeService takes the shared tunnel lifecycle lock, while the
	// status snapshot is readable without waiting on a slow lifecycle.
	std::atomic<bool> entered { false }, done { false };
	i2p::client::RuntimeServiceTransition transition = i2p::client::RuntimeServiceTransition::Failed;
	std::string workerError;
	{
		std::unique_lock<std::mutex> held (i2p::client::RuntimeServiceTestAccess::Lifecycle (registry));
		std::thread worker (
			[&]
			{
				entered.store (true, std::memory_order_release);
				workerError.clear ();
				transition = registry.SetRuntimeService (i2p::client::RuntimeService::Bob, true, workerError);
				done.store (true, std::memory_order_release);
			});
		while (!entered.load (std::memory_order_acquire)) std::this_thread::yield ();
		std::this_thread::sleep_for (std::chrono::milliseconds (50));
		assert (!done.load (std::memory_order_acquire));
		const auto snapshot = registry.GetRuntimeServiceStates ();
		assert (!snapshot.bob.running);
		held.unlock ();
		worker.join ();
	}
	assert (done.load (std::memory_order_acquire));
	assert (transition == i2p::client::RuntimeServiceTransition::Started);
	assert (workerError.empty ());
	assert (registry.SetRuntimeService (i2p::client::RuntimeService::Bob, false, workerError)
		== i2p::client::RuntimeServiceTransition::Stopped);
}

void TestServicesRows ()
{
	ConfigureServices ();
	SetConfig ("sam.enabled", true);
	SetConfig ("bob.enabled", false);
	SetConfig ("i2cp.enabled", true);
	SetConfig ("i2pcontrol.enabled", false);

	auto response = SendRequest ("I2PDTUI/1 SERVICES");
	assert (response.ok);
	assert (HasRuntimeRow (response.payload, "sam", false, true));
	assert (HasRuntimeRow (response.payload, "bob", false, false));
	assert (HasRuntimeRow (response.payload, "i2cp", false, true));
	assert (HasRuntimeRow (response.payload, "i2pcontrol", false, false));
	assert (Fields (response.payload).at ("runtime.service.count") == "4");
	assert (Fields (response.payload).contains ("service.count"));
	assert (Fields (response.payload).contains ("tunnel.service.count"));

	// Starting the process-wide context's BOB service updates the
	// additive row without changing the legacy service= row shape.
	SetConfig ("bob.enabled", true);
	SetConfig ("bob.address", std::string ("127.0.0.1"));
	SetConfig ("bob.port", static_cast<uint16_t> (0));
	std::string error;
	assert (i2p::client::context.SetRuntimeService (i2p::client::RuntimeService::Bob, true, error)
		== i2p::client::RuntimeServiceTransition::Started);
	response = SendRequest ("I2PDTUI/1 SERVICES");
	assert (response.ok);
	assert (HasRuntimeRow (response.payload, "bob", true, true));
	assert (i2p::client::context.SetRuntimeService (i2p::client::RuntimeService::Bob, false, error)
		== i2p::client::RuntimeServiceTransition::Stopped);
	response = SendRequest ("I2PDTUI/1 SERVICES");
	assert (response.ok);
	assert (HasRuntimeRow (response.payload, "bob", false, true));
}
}

int main ()
{
	TestServiceSetParser ();
	TestAdminDispatch ();
	TestClientContextLifecycle ();
	TestServicesRows ();
	return 0;
}
