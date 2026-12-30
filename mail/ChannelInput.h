/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: shared line and literal framing on a single mail stream.
 */

#pragma once

#include "Mime.h"
#include <algorithm>
#include <array>
#include <span>
#include <string>

namespace i2p::mail
{
/// Single-owner buffer. A refill borrows writable storage and must
/// return a positive byte count or fail. Retire on any framing error.
/// A literal and its closing syntax can share the same socket read.
class ChannelInput final
{
	std::array<char, 4096> m_Data { };
	size_t m_Next = 0, m_End = 0;

	template <class Refill> void Ensure (Refill & refill)
	{
		if (m_Next < m_End) return;
		m_End = refill (std::span<char> (m_Data));
		Require (m_End && m_End <= m_Data.size ());
		m_Next = 0;
	}

public:
	ChannelInput () = default;
	ChannelInput (const ChannelInput &) = delete;
	ChannelInput & operator= (const ChannelInput &) = delete;
	~ChannelInput () { OPENSSL_cleanse (m_Data.data (), m_Data.size ()); }

	/// Strip exactly one CRLF. Embedded NUL, CR and LF are invalid.
	template <class Refill> std::string Line (Refill refill)
	{
		std::string line;
		for (;;)
		{
			Ensure (refill);
			const char c = m_Data[m_Next++];
			if (c == '\n')
			{
				Require (line.ends_with ('\r'));
				line.pop_back ();
				return line;
			}
			Require (c && !line.ends_with ('\r') && (line.size () < MaxLine || c == '\r'));
			line += c;
		}
	}

	/// Consume exactly the announced IMAP octets. No line framing,
	/// dot removal or interpretation of server text applies here.
	template <class Refill> std::string Literal (size_t size, Refill refill)
	{
		Require (size <= MaxMessage, Reason::TooLarge);
		std::string data;
		data.reserve (size);
		while (data.size () < size)
		{
			Ensure (refill);
			const auto count = std::min (size - data.size (), m_End - m_Next);
			data.append (m_Data.data () + m_Next, count);
			m_Next += count;
		}
		return data;
	}
};
}
