/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Local-only hybrid transport diagnostics.
 */
#ifndef OPENI2PD_HYBRID_STATUS_H
#define OPENI2PD_HYBRID_STATUS_H

#include <array>
#include <cstdint>
#include "RouterInfo.h"

namespace i2p::util
{
	/// Positions 0, 1, 2 represent ML-KEM 512, 768 and 1024.
	/// A mark is descriptive and never authorizes negotiation.
	constexpr char HybridStatus (int version, bool compiled, bool supported, int requested,
		bool udp, bool ipv6, int mtu, bool address, unsigned advertised)
	{
		if (udp && version > 4) return '-';
		if (!compiled) return 'C';
		if (!supported) return 'P';
		if (requested < version) return 'D';
		if (!address) return 'A';
		if (advertised & (1U << version)) return '+';
		if (udp && version == 4 && mtu && mtu < (ipv6 ? i2p::data::MIN_SSU2_MLKEM768_MTU_IPV6
			: i2p::data::MIN_SSU2_MLKEM768_MTU_IPV4)) return 'M';
		return '.';
	}
}
#endif
