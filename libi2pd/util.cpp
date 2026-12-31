/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: util.
 *
 * Implements service thread lifecycle, option mapping encoding and
 * decoding with bounds checks, platform-specific MTU discovery and
 * address classification helpers.
 *
 */

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <array>
#include <unordered_set>
#include <utility>
#include <boost/asio.hpp>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include "util.h"
#include "Log.h"
#include "I2PEndian.h"
#include "Modern.h"
#include "Timestamp.h"

#if !defined(_MSC_VER)
#include <pthread.h>
#endif

#if defined(__OpenBSD__) || defined(__FreeBSD__)
#include <pthread_np.h>
#endif

#ifdef _WIN32
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sysinfoapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <shlobj.h>

#if defined(_MSC_VER)
const DWORD MS_VC_EXCEPTION = 0x406D1388;
#pragma pack(push, 8)
typedef struct tagTHREADNAME_INFO
{
	DWORD dwType;
	LPCSTR szName;
	DWORD dwThreadID;
	DWORD dwFlags;
} THREADNAME_INFO;
#pragma pack(pop)
#endif

#define MALLOC(x) HeapAlloc (GetProcessHeap (), 0, (x))
#define FREE(x) HeapFree (GetProcessHeap (), 0, (x))

#else /* !_WIN32 => UNIX */
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#endif

#define address_pair_v4(a, b)                                                                                          \
	std::pair                                                                                                          \
	{                                                                                                                  \
		boost::asio::ip::make_address (a).to_v4 ().to_uint (), boost::asio::ip::make_address (b).to_v4 ().to_uint ()   \
	}
#define address_pair_v6(a, b)                                                                                          \
	std::pair                                                                                                          \
	{                                                                                                                  \
		boost::asio::ip::make_address (a).to_v6 ().to_bytes (), boost::asio::ip::make_address (b).to_v6 ().to_bytes () \
	}

namespace i2p
{
namespace util
{

	void RunnableService::StartIOService ()
	{
		std::lock_guard<std::mutex> l (m_LifecycleMutex);
		if (m_IsRunning.load (std::memory_order_relaxed) || m_Thread) return;
		// StopIOService() leaves the io_context in the stopped state. Restart
		// it before running a new start/stop cycle.
		m_Service.restart ();
		m_RunWork.emplace (m_Service.get_executor ());
		m_IsRunning.store (true, std::memory_order_relaxed);
		try
		{
			m_Thread = std::make_unique<std::thread> (std::bind (&RunnableService::Run, this));
		}
		catch (...)
		{
			m_RunWork.reset ();
			m_IsRunning.store (false, std::memory_order_relaxed);
			throw;
		}
	}

	void RunnableService::StopIOService (bool stopService)
	{
		std::unique_ptr<std::thread> thread;
		{
			std::lock_guard<std::mutex> l (m_LifecycleMutex);
			if (!m_IsRunning.load (std::memory_order_relaxed) && !m_Thread) return;
			m_IsRunning.store (false, std::memory_order_relaxed);
			m_RunWork.reset ();
			if (stopService) m_Service.stop ();
			thread = std::move (m_Thread);
		}
		if (!thread) return;
		if (thread->get_id () == std::this_thread::get_id ())
		{
			// A handler must not self-join. Keep the joinable thread in the
			// service so a later Stop() from another thread can join it; the
			// destructor handles the final same-thread case.
			std::lock_guard<std::mutex> l (m_LifecycleMutex);
			m_Thread = std::move (thread);
			return;
		}
		if (thread->joinable ()) thread->join ();
	}

	void RunnableService::Run ()
	{
		SetThreadName (m_Name.c_str ());

		// A normal return means stopped or drained. Running it again would
		// spin on a stopped context and never dispatch a later post. Enter
		// once even if a draining Stop won the race with thread startup.
		for (;;)
		{
			try
			{
				m_Service.run ();
				break;
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, m_Name, ": Runtime exception: ", ex.what ());
			}
		}
	}

	void RunnableService::SetName (std::string_view name)
	{
		if (name.length () < 16)
			m_Name = name;
		else
			m_Name = name.substr (0, 15);
	}

	void RunnableServiceWithWork::StopWorkAndFinishTasks ()
	{
		m_Work.reset ();
		StopIOService (false);
	}

	void SetThreadName (const char * name)
	{
#if defined(__OpenBSD__) || defined(__FreeBSD__)
		pthread_set_name_np (pthread_self (), name);
#elif defined(__APPLE__)
		pthread_setname_np (name);
#elif defined(__NetBSD__)
		// NetBSD interprets the second argument as a printf format.
		char label[PTHREAD_MAX_NAMELEN_NP];
		CopyString (label, sizeof (label), name);
		pthread_setname_np (pthread_self (), "%s", label);
#elif defined(_MSC_VER)
		THREADNAME_INFO info;
		info.dwType = 0x1000;
		info.szName = name;
		info.dwThreadID = static_cast<DWORD> (-1);
		info.dwFlags = 0;
#pragma warning(push)
#pragma warning(disable : 6320 6322)
		__try
		{
			RaiseException (MS_VC_EXCEPTION, 0, sizeof (info) / sizeof (ULONG_PTR), (ULONG_PTR *)&info);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
#pragma warning(pop)
#else
		pthread_setname_np (pthread_self (), name);
#endif
	}

	namespace
	{
		class UTF8ToUTF16Decoder
		{
		public:
			explicit UTF8ToUTF16Decoder (std::string_view input)
				: m_Input (input)
			{
			}

			bool Next (uint16_t & unit)
			{
				if (m_Pending)
				{
					m_Pending = false;
					unit = m_PendingUnit;
					return true;
				}
				while (m_Pos < m_Input.size ())
				{
					const auto b0 = Byte (m_Pos);
					if (b0 < 0x80)
					{
						++m_Pos;
						unit = b0;
						return true;
					}
					if (b0 >= 0xC2 && b0 <= 0xDF)
					{
						if (m_Pos + 1 < m_Input.size ())
						{
							const auto b1 = Byte (m_Pos + 1);
							if (b1 >= 0x80 && b1 <= 0xBF)
							{
								m_Pos += 2;
								unit = static_cast<uint16_t> (((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu));
								return true;
							}
						}
						++m_Pos;
						unit = 0xFFFD;
						return true;
					}
					if (b0 >= 0xE0 && b0 <= 0xEF)
					{
						const unsigned char minSecond = b0 == 0xE0 ? 0xA0 : 0x80;
						const unsigned char maxSecond = b0 == 0xED ? 0x9F : 0xBF;
						size_t consumed = 1;
						if (m_Pos + 1 < m_Input.size ())
						{
							const auto b1 = Byte (m_Pos + 1);
							if (b1 >= 0x80 && b1 <= 0xBF)
							{
								if (b1 >= minSecond && b1 <= maxSecond)
								{
									consumed = 2;
									if (m_Pos + 2 < m_Input.size ())
									{
										const auto b2 = Byte (m_Pos + 2);
										if (b2 >= 0x80 && b2 <= 0xBF)
										{
											m_Pos += 3;
											unit = static_cast<uint16_t> (
												((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu));
											return true;
										}
									}
								}
							}
						}
						m_Pos += consumed;
						unit = 0xFFFD;
						return true;
					}
					if (b0 >= 0xF0 && b0 <= 0xF4)
					{
						const unsigned char minSecond = b0 == 0xF0 ? 0x90 : 0x80;
						const unsigned char maxSecond = b0 == 0xF4 ? 0x8F : 0xBF;
						size_t consumed = 1;
						if (m_Pos + 1 < m_Input.size ())
						{
							const auto b1 = Byte (m_Pos + 1);
							if (b1 >= 0x80 && b1 <= 0xBF)
							{
								if (b1 >= minSecond && b1 <= maxSecond)
								{
									consumed = 2;
									if (m_Pos + 2 < m_Input.size ())
									{
										const auto b2 = Byte (m_Pos + 2);
										if (b2 >= 0x80 && b2 <= 0xBF)
										{
											consumed = 3;
											if (m_Pos + 3 < m_Input.size ())
											{
												const auto b3 = Byte (m_Pos + 3);
												if (b3 >= 0x80 && b3 <= 0xBF)
												{
													m_Pos += 4;
													uint32_t codePoint = (static_cast<uint32_t> (b0 & 0x07u) << 18)
														| (static_cast<uint32_t> (b1 & 0x3Fu) << 12)
														| (static_cast<uint32_t> (b2 & 0x3Fu) << 6)
														| static_cast<uint32_t> (b3 & 0x3Fu);
													codePoint -= 0x10000;
													unit = static_cast<uint16_t> (0xD800 + (codePoint >> 10));
													m_PendingUnit
														= static_cast<uint16_t> (0xDC00 + (codePoint & 0x3FF));
													m_Pending = true;
													return true;
												}
											}
										}
									}
								}
							}
						}
						m_Pos += consumed;
						unit = 0xFFFD;
						return true;
					}
					++m_Pos;
					unit = 0xFFFD;
					return true;
				}
				return false;
			}

		private:
			uint8_t Byte (size_t index) const { return static_cast<uint8_t> (m_Input[index]); }

			std::string_view m_Input;
			size_t m_Pos = 0;
			uint16_t m_PendingUnit = 0;
			bool m_Pending = false;
		};
	}

	std::u16string DecodeUTF8ToUTF16 (std::string_view text)
	{
		std::u16string result;
		result.reserve (text.size ());
		UTF8ToUTF16Decoder decoder (text);
		uint16_t unit = 0;
		while (decoder.Next (unit)) result.push_back (static_cast<char16_t> (unit));
		return result;
	}

	int CompareUTF16 (std::string_view left, std::string_view right)
	{
		UTF8ToUTF16Decoder lhs (left);
		UTF8ToUTF16Decoder rhs (right);
		for (;;)
		{
			uint16_t a = 0, b = 0;
			const bool hasLeft = lhs.Next (a);
			const bool hasRight = rhs.Next (b);
			if (!hasLeft || !hasRight) return hasLeft == hasRight ? 0 : (hasLeft ? 1 : -1);
			if (a != b) return a < b ? -1 : 1;
		}
	}

	size_t Mapping::FromBuffer (const uint8_t * buf, size_t len)
	{
		if (!buf || len < 2) return 0;
		// The body parser returns 0 for zero size or truncation, but
		// this wrapper still reports the 2-byte prefix. Callers that
		// need strict validation must inspect the wire bytes.
		return FromBuffer (bufbe16toh (buf), buf + 2, len - 2) + 2;
	}

	size_t Mapping::FromBuffer (size_t size, const uint8_t * buf, size_t len)
	{
		if (!buf || !size || len < size) return 0;
		// Each entry is `len key '=' len value ';'`. A malformed entry
		// stops parsing while keeping earlier options; duplicate keys
		// retain the first inserted value. The declared size is still
		// returned so permissive callers can advance past the block.
		size_t offset = 0;
		while (offset < size)
		{
			auto param = ExtractString (buf + offset, size - offset);
			offset += param.length () + 1;
			if (offset + 1 > size)
			{
				LogPrint (eLogWarning, "Mapping: Param length ", param.length (), " is too long");
				break;
			}
			if (buf[offset] != '=')
			{
				LogPrint (eLogWarning, "Mapping: Missing option separator");
				break;
			}
			offset++;

			auto value = ExtractString (buf + offset, size - offset);
			offset += value.length () + 1;
			if (offset + 1 > size)
			{
				LogPrint (eLogWarning, "Mapping: Truncated option value");
				break;
			}
			if (buf[offset] != ';')
			{
				LogPrint (eLogWarning, "Mapping: Missing option terminator");
				break;
			}
			offset++;
			Insert (param, value);
		}
		return size;
	}

	std::string_view Mapping::ExtractString (const uint8_t * buf, size_t len)
	{
		if (!buf || !len) return { };
		// The length prefix is one byte, so the clamped size always fits
		// size_t.
		size_t l = buf[0];
		if (l > len - 1) l = len - 1;
		return { (const char *)(buf + 1), l };
	}

	std::optional<size_t> Mapping::EncodedSize () const
	{
		size_t body = 0;
		for (const auto & [name, value] : m_Options)
		{
			if (name.size () > 255 || value.size () > 255) return std::nullopt;
			const auto bytes = name.size () + value.size () + 4;
			if (bytes > 65535 - body) return std::nullopt;
			body += bytes;
		}
		return body + 2;
	}

	std::optional<size_t> Mapping::ToBufferExact (std::span<uint8_t> output) const
	{
		const auto size = EncodedSize ();
		if (!size || *size > output.size ()) return std::nullopt;
		htobe16buf (output.data (), static_cast<uint16_t> (*size - 2));
		size_t offset = 2;
		for (const auto & [name, value] : m_Options)
			offset += WriteOption (name, value, output.data () + offset, *size - offset);
		return offset;
	}

	size_t Mapping::ToBuffer (uint8_t * buf, size_t len) const
	{
		// Emit whole options only: a buffer too small for the next
		// option ends the body rather than truncating it. At least two
		// bytes are required for the prefix.
		if (!buf || len < 2) return 0;
		len = std::min<size_t> (len, 65535 + 2);
		size_t offset = 2;
		for (const auto & it : m_Options)
		{
			if (len <= offset) break;
			size_t l = WriteOption (it.first, it.second, buf + offset, len - offset);
			if (!l) break;
			offset += l;
		}
		htobe16buf (buf, static_cast<uint16_t> (offset - 2));
		return offset;
	}

	size_t Mapping::WriteString (std::string_view str, uint8_t * buf, size_t len)
	{
		if (!buf || !len) return 0;
		const auto size = std::min<size_t> ({ str.size (), len - 1, 255 });
		buf[0] = static_cast<uint8_t> (size);
		// An empty view may have a null data pointer.
		if (size) std::memcpy (buf + 1, str.data (), size);
		return size + 1;
	}

	size_t Mapping::WriteOption (std::string_view param, std::string_view value, uint8_t * buf, size_t len)
	{
		if (!buf || param.size () > 255 || value.size () > 255 || param.size () + value.size () + 4 > len) return 0;
		size_t offset = 0;
		offset += WriteString (param, buf + offset, len - offset);
		buf[offset] = '=';
		offset++;
		offset += WriteString (value, buf + offset, len - offset);
		buf[offset] = ';';
		offset++;
		return offset;
	}

	std::string_view Mapping::operator[] (std::string_view param) const
	{
		auto it = m_Options.find (param);
		if (it != m_Options.end ()) return it->second;
		return std::string_view (); // empty string
	}

	bool Mapping::Insert (std::string_view param, std::string_view value)
	{
		return m_Options.try_emplace (std::string (param), value).second;
	}

	bool Mapping::Contains (std::string_view param) const
	{
		// find rather than contains: the heterogeneous contains is missing in
		// some standard libraries, while find takes the string_view through
		// std::less<>
		auto it = m_Options.find (param);
		return it != m_Options.end ();
	}

	void Mapping::CleanUp () noexcept
	{
		for (auto & option : m_Options)
			if (!option.second.empty ()) OPENSSL_cleanse (option.second.data (), option.second.size ());
		m_Options.clear ();
	}

	bool Mapping::GetBoolParamValue (std::string_view s, bool & value)
	{
		// Java accepts mixed-case boolean words. Preserve the integer
		// convention for native callers. Option bytes can be sensitive.
		const auto matches = [s] (std::string_view lower)
		{
			if (s.size () != lower.size ()) return false;
			for (size_t i = 0; i < s.size (); ++i)
			{
				auto ch = s[i];
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch + ('a' - 'A'));
				if (ch != lower[i]) return false;
			}
			return true;
		};
		if (matches ("true"))
			value = true;
		else if (matches ("false"))
			value = false;
		else
		{
			int parsed = 0;
			const auto end = s.data () + s.size ();
			const auto result = std::from_chars (s.data (), end, parsed);
			if (result.ec != std::errc { } || result.ptr != end) return false;
			value = parsed != 0;
		}
		return true;
	}

	uint_fast32_t GetRngSeed ()
	{
		// Protocol-visible choices (I2NP message IDs, padding, tunnel order
		// and peer ordering) must not be derived from an observable monotonic
		// clock. mt19937 is only a fast non-cryptographic mixer here; its
		// seed comes from the provider CSPRNG. A failed provider aborts
		// initialization instead of publishing predictable fallback state.
		return detail::RequireRandomSeed (
			[] (std::span<std::byte> bytes)
			{
				return RAND_bytes (reinterpret_cast<unsigned char *> (bytes.data ()), static_cast<int> (bytes.size ()))
					== 1;
			});
	}

	namespace net
	{
#ifdef _WIN32
		int GetMTUWindowsIpv4 (sockaddr_in inputAddress, int fallback)
		{
			ULONG outBufLen = 0;
			PIP_ADAPTER_ADDRESSES pAddresses = nullptr;
			PIP_ADAPTER_ADDRESSES pCurrAddresses = nullptr;
			PIP_ADAPTER_UNICAST_ADDRESS pUnicast = nullptr;

			if (GetAdaptersAddresses (AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen)
				== ERROR_BUFFER_OVERFLOW)
			{
				FREE (pAddresses);
				pAddresses = (IP_ADAPTER_ADDRESSES *)MALLOC (outBufLen);
			}

			DWORD dwRetVal = GetAdaptersAddresses (AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen);

			if (dwRetVal != NO_ERROR)
			{
				LogPrint (eLogError, "NetIface: GetMTU: Enclosed GetAdaptersAddresses() call has failed");
				FREE (pAddresses);
				return fallback;
			}

			pCurrAddresses = pAddresses;
			while (pCurrAddresses)
			{
				pUnicast = pCurrAddresses->FirstUnicastAddress;
				if (pUnicast == nullptr)
					LogPrint (eLogError, "NetIface: GetMTU: Not a unicast IPv4 address, this is not supported");

				while (pUnicast != nullptr)
				{
					LPSOCKADDR lpAddr = pUnicast->Address.lpSockaddr;
					sockaddr_in * localInterfaceAddress = (sockaddr_in *)lpAddr;
					if (localInterfaceAddress->sin_addr.S_un.S_addr == inputAddress.sin_addr.S_un.S_addr)
					{
						const auto addr = i2p::util::net::FormatAddressBytes (
							false, &(((struct sockaddr_in *)localInterfaceAddress)->sin_addr), 0);

						auto result = pCurrAddresses->Mtu;
						FREE (pAddresses);
						pAddresses = nullptr;
						LogPrint (eLogInfo, "NetIface: GetMTU: Using ", result, " bytes for IPv4 address ", addr);
						return result;
					}
					pUnicast = pUnicast->Next;
				}
				pCurrAddresses = pCurrAddresses->Next;
			}

			LogPrint (eLogError, "NetIface: GetMTU: No usable unicast IPv4 addresses found");
			FREE (pAddresses);
			return fallback;
		}

		int GetMTUWindowsIpv6 (sockaddr_in6 inputAddress, int fallback)
		{
			ULONG outBufLen = 0;
			PIP_ADAPTER_ADDRESSES pAddresses = nullptr;
			PIP_ADAPTER_ADDRESSES pCurrAddresses = nullptr;
			PIP_ADAPTER_UNICAST_ADDRESS pUnicast = nullptr;

			if (GetAdaptersAddresses (AF_INET6, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen)
				== ERROR_BUFFER_OVERFLOW)
			{
				FREE (pAddresses);
				pAddresses = (IP_ADAPTER_ADDRESSES *)MALLOC (outBufLen);
			}

			DWORD dwRetVal = GetAdaptersAddresses (AF_INET6, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen);

			if (dwRetVal != NO_ERROR)
			{
				LogPrint (eLogError, "NetIface: GetMTU: Enclosed GetAdaptersAddresses() call has failed");
				FREE (pAddresses);
				return fallback;
			}

			pCurrAddresses = pAddresses;
			while (pCurrAddresses)
			{
				pUnicast = pCurrAddresses->FirstUnicastAddress;
				if (pUnicast == nullptr)
					LogPrint (eLogError, "NetIface: GetMTU: Not a unicast IPv6 address, this is not supported");

				while (pUnicast != nullptr)
				{
					LPSOCKADDR lpAddr = pUnicast->Address.lpSockaddr;
					sockaddr_in6 * localInterfaceAddress = (sockaddr_in6 *)lpAddr;

					bool found_address = true;
					for (int j = 0; j != 8; ++j)
					{
						if (localInterfaceAddress->sin6_addr.u.Word[j] != inputAddress.sin6_addr.u.Word[j])
						{
							found_address = false;
							break;
						}
					}

					if (found_address)
					{
						const auto addr = i2p::util::net::FormatAddressBytes (
							true, &(((struct sockaddr_in6 *)localInterfaceAddress)->sin6_addr), 0);

						auto result = pCurrAddresses->Mtu;
						FREE (pAddresses);
						pAddresses = nullptr;
						LogPrint (eLogInfo, "NetIface: GetMTU: Using ", result, " bytes for IPv6 address ", addr);
						return result;
					}
					pUnicast = pUnicast->Next;
				}

				pCurrAddresses = pCurrAddresses->Next;
			}

			LogPrint (eLogError, "NetIface: GetMTU: No usable unicast IPv6 addresses found");
			FREE (pAddresses);
			return fallback;
		}

		int GetMTUWindows (const boost::asio::ip::address & localAddress, int fallback)
		{
			const std::string localAddressUniversal = i2p::util::net::FormatAddress (localAddress);
			if (localAddress.is_v4 ())
			{
				sockaddr_in inputAddress { };
				if (InetPtonA (AF_INET, localAddressUniversal.c_str (), &inputAddress.sin_addr) != 1)
				{
					LogPrint (eLogError, "NetIface: GetMTU: Can't parse IPv4 address ", localAddressUniversal);
					return fallback;
				}
				return GetMTUWindowsIpv4 (inputAddress, fallback);
			}
			if (localAddress.is_v6 ())
			{
				sockaddr_in6 inputAddress { };
				if (InetPtonA (AF_INET6, localAddressUniversal.c_str (), &inputAddress.sin6_addr) != 1)
				{
					LogPrint (eLogError, "NetIface: GetMTU: Can't parse IPv6 address ", localAddressUniversal);
					return fallback;
				}
				return GetMTUWindowsIpv6 (inputAddress, fallback);
			}
			LogPrint (eLogError, "NetIface: GetMTU: Address family is not supported");
			return fallback;
		}
#else // assume unix
		int GetMTUUnix (const boost::asio::ip::address & localAddress, int fallback)
		{
			ifaddrs *ifaddr = nullptr, *ifa = nullptr;
			if (getifaddrs (&ifaddr) == -1)
			{
				LogPrint (eLogError, "NetIface: Can't call getifaddrs(): ", strerror (errno));
				return fallback;
			}
			auto release = i2p::modern::ScopeExit ([ifaddr] { if (ifaddr) freeifaddrs (ifaddr); });

			int family = 0;
			// look for interface matching local address
			for (ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next)
			{
				if (!ifa->ifa_name || !ifa->ifa_addr) continue;

				family = ifa->ifa_addr->sa_family;
				if (family == AF_INET && localAddress.is_v4 ())
				{
					sockaddr_in * sa = (sockaddr_in *)ifa->ifa_addr;
					if (!memcmp (&sa->sin_addr, localAddress.to_v4 ().to_bytes ().data (), 4)) break; // address matches
				}
				else if (family == AF_INET6 && localAddress.is_v6 ())
				{
					sockaddr_in6 * sa = (sockaddr_in6 *)ifa->ifa_addr;
					if (!memcmp (&sa->sin6_addr, localAddress.to_v6 ().to_bytes ().data (), 16))
						break; // address matches
				}
			}
			int mtu = fallback;
			if (ifa && family)
			{ // interface found?
#ifdef __OpenBSD__
				// getifaddrs supplies if_data for AF_LINK entries. NET_RT_IFLIST
				// is permitted by pledge("inet"), unlike SIOCGIFMTU.
				for (auto link = ifaddr; link; link = link->ifa_next)
					if (link->ifa_name && link->ifa_addr && link->ifa_addr->sa_family == AF_LINK && link->ifa_data
						&& !strcmp (link->ifa_name, ifa->ifa_name))
					{
						mtu = static_cast<const struct if_data *> (link->ifa_data)->ifi_mtu;
						break;
					}
#else
#ifdef SOCK_CLOEXEC
				const int fd = socket (family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
#else
				const int fd = socket (family, SOCK_DGRAM, 0);
#endif
				if (fd >= 0)
				{
					auto closeSocket = i2p::modern::ScopeExit ([fd] { ::close (fd); });
#ifndef SOCK_CLOEXEC
					if (::fcntl (fd, F_SETFD, FD_CLOEXEC) < 0) return fallback;
#endif
					ifreq ifr { };
					if (i2p::util::CopyString (ifr.ifr_name, sizeof (ifr.ifr_name), ifa->ifa_name)
						>= sizeof (ifr.ifr_name))
						return fallback;
					if (ioctl (fd, SIOCGIFMTU, &ifr) >= 0)
						mtu = ifr.ifr_mtu; // MTU
					else
						LogPrint (eLogError, "NetIface: Failed to run ioctl: ", strerror (errno));
				}
				else
					LogPrint (eLogError, "NetIface: Failed to create datagram socket");
#endif
			}
			else
				LogPrint (eLogWarning, "NetIface: Interface for local address",
					i2p::util::net::FormatAddress (localAddress), " not found");
			return mtu;
		}
#endif // _WIN32

		int GetMTU (const boost::asio::ip::address & localAddress)
		{
			int fallback = localAddress.is_v6 () ? 1280 : 620; // fallback MTU

#ifdef _WIN32
			return GetMTUWindows (localAddress, fallback);
#else
			return GetMTUUnix (localAddress, fallback);
#endif
		}

		const boost::asio::ip::address GetInterfaceAddress (const std::string & ifname, bool ipv6)
		{
#ifdef _WIN32
			(void)ifname; // no reliable name-to-address mapping in the Windows API path
			LogPrint (eLogError, "NetIface: Cannot get address by interface name, not implemented on WIN32");
			if (ipv6)
				return boost::asio::ip::make_address ("::1");
			else
				return boost::asio::ip::make_address ("127.0.0.1");
#else
			int af = (ipv6 ? AF_INET6 : AF_INET);
			ifaddrs * addrs = nullptr;
			try
			{
				if (!getifaddrs (&addrs))
				{
					auto release = i2p::modern::ScopeExit ([addrs] { if (addrs) freeifaddrs (addrs); });
					for (auto cur = addrs; cur; cur = cur->ifa_next)
					{
						if (!cur->ifa_name || ifname != cur->ifa_name || !cur->ifa_addr
							|| cur->ifa_addr->sa_family != af)
							continue;
						// Copy the native address while the interface list is
						// still owned, including on exceptional return paths.
						if (af == AF_INET)
						{
							const auto * sa = reinterpret_cast<const sockaddr_in *> (cur->ifa_addr);
							boost::asio::ip::address_v4::bytes_type bytes;
							std::memcpy (bytes.data (), &sa->sin_addr, bytes.size ());
							return boost::asio::ip::address_v4 (bytes);
						}
						const auto * sa = reinterpret_cast<const sockaddr_in6 *> (cur->ifa_addr);
						boost::asio::ip::address_v6::bytes_type bytes;
						std::memcpy (bytes.data (), &sa->sin6_addr, bytes.size ());
						return boost::asio::ip::address_v6 (bytes);
					}
				}
				else
					LogPrint (eLogError, "NetIface: Can't call getifaddrs(): ", strerror (errno));
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "NetIface: Exception while searching address using ifaddr: ", ex.what ());
			}

			std::string fallback;
			if (ipv6)
			{
				fallback = "::1";
				LogPrint (eLogWarning, "NetIface: Cannot find IPv6 address for interface ", ifname);
			}
			else
			{
				fallback = "127.0.0.1";
				LogPrint (eLogWarning, "NetIface: Cannot find IPv4 address for interface ", ifname);
			}
			return boost::asio::ip::make_address (fallback);
#endif
		}

		int GetMaxMTU (const boost::asio::ip::address_v6 & localAddress)
		{
			uint32_t prefix = bufbe32toh (localAddress.to_bytes ().data ());
			switch (prefix)
			{
			case 0x20010470:
			case 0x260070ff:
				// Hurricane Electric
				return 1480;
				break;
			default:;
			}
			return 1500;
		}

		static bool IsYggdrasilAddress (const uint8_t addr[16])
		{
			return addr[0] == 0x02 || addr[0] == 0x03;
		}

		bool IsYggdrasilAddress (const boost::asio::ip::address & addr)
		{
			if (!addr.is_v6 ()) return false;
			return IsYggdrasilAddress (addr.to_v6 ().to_bytes ().data ());
		}

		bool IsPortInReservedRange (const uint16_t port) noexcept
		{
			// Sources: Wikipedia's TCP/UDP port list (Feb. 3, 2023), Tor Browser
			// (9150), and Intel AMT (16992-16995).
			static const std::unordered_set<uint16_t> reservedPorts { 9119, 9150, 9306, 9312, 9389, 9418, 9535, 9536,
				9695, 9800, 9899, 10000, 10050, 10051, 10110, 10212, 10933, 11001, 11112, 11235, 11371, 12222, 12223,
				13075, 13400, 13720, 13721, 13724, 13782, 13783, 13785, 13786, 15345, 16992, 16993, 16994, 16995, 17224,
				17225, 17500, 18104, 19788, 19812, 19813, 19814, 19999, 20000, 24465, 24554, 26000, 27000, 27001, 27002,
				27003, 27004, 27005, 27006, 27007, 27008, 27009, 28000 };

			return (reservedPorts.find (port) != reservedPorts.end ());
		}

		template <typename CheckAddress>
		static boost::asio::ip::address_v6 GetLocalIPV6Address (CheckAddress checkAddress)
		{
#if defined(_WIN32)
			ULONG outBufLen = 0;
			PIP_ADAPTER_ADDRESSES pAddresses = nullptr;
			PIP_ADAPTER_ADDRESSES pCurrAddresses = nullptr;
			PIP_ADAPTER_UNICAST_ADDRESS pUnicast = nullptr;

			if (GetAdaptersAddresses (AF_INET6, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen)
				== ERROR_BUFFER_OVERFLOW)
			{
				FREE (pAddresses);
				pAddresses = (IP_ADAPTER_ADDRESSES *)MALLOC (outBufLen);
			}

			DWORD dwRetVal = GetAdaptersAddresses (AF_INET6, GAA_FLAG_INCLUDE_PREFIX, nullptr, pAddresses, &outBufLen);

			if (dwRetVal != NO_ERROR)
			{
				LogPrint (
					eLogError, "NetIface: GetYggdrasilAddress(): enclosed GetAdaptersAddresses() call has failed");
				FREE (pAddresses);
				return boost::asio::ip::address_v6 ();
			}

			pCurrAddresses = pAddresses;
			while (pCurrAddresses)
			{
				pUnicast = pCurrAddresses->FirstUnicastAddress;

				while (pUnicast != nullptr)
				{
					LPSOCKADDR lpAddr = pUnicast->Address.lpSockaddr;
					sockaddr_in6 * localInterfaceAddress = (sockaddr_in6 *)lpAddr;
					if (checkAddress (localInterfaceAddress->sin6_addr.u.Byte))
					{
						boost::asio::ip::address_v6::bytes_type bytes;
						memcpy (bytes.data (), &localInterfaceAddress->sin6_addr.u.Byte, 16);
						FREE (pAddresses);
						return boost::asio::ip::address_v6 (bytes);
					}
					pUnicast = pUnicast->Next;
				}
				pCurrAddresses = pCurrAddresses->Next;
			}
			LogPrint (eLogWarning, "NetIface: Interface with ipv6 network address not found");
			FREE (pAddresses);
			return boost::asio::ip::address_v6 ();
#else
			ifaddrs * addrs = nullptr;
			try
			{
				if (!getifaddrs (&addrs))
				{
					auto release = i2p::modern::ScopeExit ([addrs] { if (addrs) freeifaddrs (addrs); });
					for (auto cur = addrs; cur; cur = cur->ifa_next)
					{
						if (cur->ifa_addr && cur->ifa_addr->sa_family == AF_INET6)
						{
							sockaddr_in6 * sa = (sockaddr_in6 *)cur->ifa_addr;
							if (checkAddress (sa->sin6_addr.s6_addr))
							{
								boost::asio::ip::address_v6::bytes_type bytes;
								memcpy (bytes.data (), &sa->sin6_addr, 16);
								return boost::asio::ip::address_v6 (bytes);
							}
						}
					}
				}
				else
					LogPrint (eLogError, "NetIface: Can't call getifaddrs(): ", strerror (errno));
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "NetIface: Exception while searching ipv6 address using ifaddr: ", ex.what ());
			}
			LogPrint (eLogWarning, "NetIface: Interface with ipv6 network address not found");
			return boost::asio::ip::address_v6 ();
#endif
		}

		boost::asio::ip::address_v6 GetYggdrasilAddress ()
		{
			return GetLocalIPV6Address ([] (const uint8_t addr[16]) { return IsYggdrasilAddress (addr); });
		}

		boost::asio::ip::address_v6 GetClearnetIPV6Address ()
		{
			return GetLocalIPV6Address (
				[] (const uint8_t addr[16])
				{
					return (addr[0] & 0xF0) == 0x20 || (addr[0] & 0xFC) == 0xFC; // 2000::/3 or FC00:/7
				});
		}

		bool IsLocalAddress (const boost::asio::ip::address & addr)
		{
			// Treat an address as local when the platform reports an interface MTU for it.
			auto mtu =
#ifdef _WIN32
				GetMTUWindows (addr, 0);
#else
				GetMTUUnix (addr, 0);
#endif
			return mtu > 0;
		}

		bool IsInReservedRange (const boost::asio::ip::address & host)
		{
			// https://en.wikipedia.org/wiki/Reserved_IP_addresses
			if (host.is_unspecified ()) return false;
			if (host.is_v4 ())
			{
				static const std::array reservedIPv4Ranges { address_pair_v4 ("0.0.0.0", "0.255.255.255"),
					address_pair_v4 ("10.0.0.0", "10.255.255.255"), address_pair_v4 ("100.64.0.0", "100.127.255.255"),
					address_pair_v4 ("127.0.0.0", "127.255.255.255"),
					address_pair_v4 ("169.254.0.0", "169.254.255.255"),
					address_pair_v4 ("172.16.0.0", "172.31.255.255"), address_pair_v4 ("192.0.0.0", "192.0.0.255"),
					address_pair_v4 ("192.0.2.0", "192.0.2.255"), address_pair_v4 ("192.88.99.0", "192.88.99.255"),
					address_pair_v4 ("192.168.0.0", "192.168.255.255"),
					address_pair_v4 ("198.18.0.0", "198.19.255.255"),
					address_pair_v4 ("198.51.100.0", "198.51.100.255"),
					address_pair_v4 ("203.0.113.0", "203.0.113.255"),
					address_pair_v4 ("224.0.0.0", "255.255.255.255") };

				uint32_t ipv4_address = host.to_v4 ().to_uint ();
				for (const auto & it : reservedIPv4Ranges)
				{
					if (ipv4_address >= it.first && ipv4_address <= it.second) return true;
				}
			}
			if (host.is_v6 ())
			{
				static std::array reservedIPv6Ranges {
					address_pair_v6 ("64:ff9b::", "64:ff9b:ffff:ffff:ffff:ffff:ffff:ffff"), // NAT64
					address_pair_v6 ("2001:db8::", "2001:db8:ffff:ffff:ffff:ffff:ffff:ffff"),
					address_pair_v6 ("fc00::", "fdff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"),
					address_pair_v6 ("fe80::", "febf:ffff:ffff:ffff:ffff:ffff:ffff:ffff"),
					address_pair_v6 ("ff00::", "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff"), address_pair_v6 ("::", "::"),
					address_pair_v6 ("::1", "::1"), address_pair_v6 ("::ffff:0:0", "::ffff:ffff:ffff") // IPv4-mapped
				};

				boost::asio::ip::address_v6::bytes_type ipv6_address = host.to_v6 ().to_bytes ();
				for (const auto & it : reservedIPv6Ranges)
				{
					if (ipv6_address >= it.first && ipv6_address <= it.second) return true;
				}
				if (IsYggdrasilAddress (ipv6_address.data ())) // yggdrasil?
					return true;
			}
			return false;
		}
	} // net
} // util
} // i2p
