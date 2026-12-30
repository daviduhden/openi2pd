/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated JNI adapter with no filesystem or socket interface.
 */

#include "dev_uhden_i2pd_router_IrcNative.h"
#include "IsolatedSession.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>
#include <openssl/crypto.h>

namespace
{
using namespace openi2pd::irc;

// One isolated service instance per connection. Never interpret a value
// supplied by Java as a native address, even after the caller was checked.
std::mutex owner;
std::unique_ptr<IsolatedSession> active;
jlong current = 0;

template <std::size_t Limit> class Input final
{
public:
	Input () = default;
	Input (const Input &) = delete;
	Input & operator= (const Input &) = delete;
	~Input () { OPENSSL_cleanse (m_Data.data (), m_Data.size ()); }

	bool Read (JNIEnv * env, jbyteArray bytes)
	{
		if (!bytes || env->ExceptionCheck ()) return false;
		const jsize length = env->GetArrayLength (bytes);
		if (env->ExceptionCheck () || length < 0 || static_cast<std::size_t> (length) > Limit) return false;
		if (length) env->GetByteArrayRegion (bytes, 0, length, m_Data.data ());
		m_Size = static_cast<std::size_t> (length);
		return !env->ExceptionCheck ();
	}

	std::string_view View () const { return { reinterpret_cast<const char *> (m_Data.data ()), m_Size }; }

private:
	std::array<jbyte, Limit> m_Data;
	std::size_t m_Size = 0;
};
}

extern "C" JNIEXPORT jboolean JNICALL Java_dev_uhden_i2pd_router_IrcNative_begin (JNIEnv * env, jclass,
	jlong generation, jbyteArray destination, jint port, jbyteArray nickname, jbyteArray channel, jboolean allowPlain) noexcept
{
	try
	{
		std::lock_guard lock (owner);
		if (current || active || generation <= 0 || port < 1024 || port > 65535) return JNI_FALSE;
		Input<67> host;
		Input<32> nick;
		Input<50> room;
		if (!host.Read (env, destination) || !nick.Read (env, nickname) || !room.Read (env, channel))
			return JNI_FALSE;
		Configuration config;
		config.destination = host.View ();
		config.port = static_cast<std::uint16_t> (port);
		config.nick = nick.View ();
		if (!room.View ().empty ()) config.channels.emplace_back (room.View ());
		config.privacy = allowPlain == JNI_TRUE ? Privacy::AllowPlain : Privacy::Block;
		if (!Valid (config)) return JNI_FALSE;
		active = std::make_unique<IsolatedSession> (std::move (config), Session::Clock::now ());
		current = generation;
		return JNI_TRUE;
	}
	catch (...)
	{
		return JNI_FALSE;
	}
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_dev_uhden_i2pd_router_IrcNative_exchange (JNIEnv * env, jclass,
	jlong generation, jlong sequence, jint written, jbyteArray incoming, jlong selection, jbyteArray target,
	jbyteArray command, jboolean snapshot) noexcept
{
	try
	{
		std::lock_guard lock (owner);
		if (!active || current != generation || sequence <= 0 || selection < 0 || written < 0) return nullptr;
		Input<IsolatedSession::MaxRead> received;
		Input<50> expected;
		Input<MaxLine> line;
		if (!received.Read (env, incoming) || !expected.Read (env, target) || !line.Read (env, command))
			return nullptr;
		const auto result = active->Step (static_cast<std::uint64_t> (sequence), static_cast<std::size_t> (written),
			received.View (), static_cast<std::uint64_t> (selection), expected.View (), line.View (),
			snapshot == JNI_TRUE, Session::Clock::now ());
		if (result.empty ()) return nullptr;
		const auto length = static_cast<jsize> (result.size ());
		auto bytes = env->NewByteArray (length);
		if (!bytes || env->ExceptionCheck ()) return nullptr;
		env->SetByteArrayRegion (bytes, 0, length, reinterpret_cast<const jbyte *> (result.data ()));
		return env->ExceptionCheck () ? nullptr : bytes;
	}
	catch (...)
	{
		return nullptr;
	}
}

extern "C" JNIEXPORT void JNICALL Java_dev_uhden_i2pd_router_IrcNative_finish (JNIEnv *, jclass, jlong generation) noexcept
{
	try
	{
		std::lock_guard lock (owner);
		// Each service UID is single-use, including after a failed frame.
		if (generation == current)
		{
			active.reset ();
			current = 0;
		}
	}
	catch (...)
	{
		// Process retirement is the final bound on all native state.
	}
}
