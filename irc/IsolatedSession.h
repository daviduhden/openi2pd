/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded IRC protocol adapter for a single authorized transport.
 */

#pragma once

#include "Session.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace openi2pd::irc
{
/// Single owner, one already authorized stream. The caller supplies only
/// reads, completed write counts and operator commands. No descriptors,
/// credentials, private keys or filesystem operations cross this interface.
class IsolatedSession final
{
public:
	static constexpr std::size_t MaxRead = 4096, MaxReply = 65536, MaxEvents = 32;
	static constexpr std::uint8_t Version = 1;

	explicit IsolatedSession (Configuration config, Session::Time now);
	~IsolatedSession ();
	IsolatedSession (const IsolatedSession &) = delete;
	IsolatedSession & operator= (const IsolatedSession &) = delete;

	/// A zero-length result retires the stream. The caller must copy the
	/// returned bytes before the next operation. The transport must finish
	/// the preceding line and acknowledge its exact size or close the stream.
	std::span<const std::uint8_t> Step (std::uint64_t sequence, std::size_t written, std::string_view incoming,
		std::uint64_t selection, std::string_view target, std::string_view command, bool snapshot, Session::Time now);

private:
	void Byte (std::uint8_t value);
	void Short (std::size_t value);
	void Long (std::uint64_t value);
	void Text (std::string_view text);
	void Snapshot ();
	void Clear () noexcept;

	Session m_Session;
	std::array<std::uint8_t, MaxReply> m_Output;
	std::size_t m_Size = 0;
	std::uint64_t m_Sequence = 0;
	bool m_Active = false, m_PartialLine = false;
};
}
