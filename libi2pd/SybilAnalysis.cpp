/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAnalysis.
 *
 * Implements pure deterministic bounded Sybil scoring over immutable
 * caller-supplied snapshots. No I/O, clock, RNG, DNS or blocking is
 * performed here.
 *
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <map>
#include <numeric>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "SybilAnalysis.h"

namespace i2p
{
namespace data
{
	namespace
	{
		using Ipv4Bytes = std::array<uint8_t, 4>;
		using Ipv6Bytes = std::array<uint8_t, 16>;
		using XorBytes = std::array<uint8_t, 32>;

		struct NormalizedRouter
		{
			IdentHash hash {};
			bool isFloodfill = false;
			bool hasReachableCapability = false;
			bool runtimeBanned = false;
			SybilVersion version {};
			SybilFamilyStatus familyStatus = SybilFamilyStatus::NoFamily;
			std::string familyRaw;
			std::string familyDisplay;
			std::optional<Ipv4Bytes> ipv4;
			std::optional<Ipv6Bytes> ipv6;
			uint64_t firstHeardAtMs = 0;
			uint32_t lookupFailures = 0;
			uint32_t lookupEvents = 0;
		};

		struct NormalizedDestination
		{
			IdentHash hash {};
			IdentHash today {};
			IdentHash tomorrow {};
			std::string label;
		};

		struct PairCandidate
		{
			size_t first = 0;
			size_t second = 0;
			XorBytes distance {};
		};

		struct Accumulator
		{
			double points = 0.0;
			std::vector<std::string> reasons;
			std::vector<double> reasonPoints;
			bool hasEntry = false;
		};

		std::string_view TrimTo (std::string_view value, size_t maxLength)
		{
			return value.substr (0, std::min (value.size (), maxLength));
		}

		/// Keep only safe ASCII identifier characters for reasons.
		std::string SanitizeIdentifier (std::string_view value, size_t maxLength)
		{
			const size_t limit = std::min (value.size (), maxLength);
			std::string result;
			result.reserve (limit);
			for (size_t i = 0; i < limit; ++i)
			{
				const unsigned char ch = static_cast<unsigned char> (value[i]);
				const bool safe = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z')
					|| (ch >= 'a' && ch <= 'z') || ch == '.' || ch == '_' || ch == '-';
				result.push_back (safe ? static_cast<char> (ch) : '_');
			}
			return result;
		}

		/// Java Analysis.getIPv6 skips ::1 and the i2pd NAT64 prefix
		/// 64:ff9b::/96.
		bool IsUsableIpv6 (const Ipv6Bytes & bytes)
		{
			bool localhost = true;
			for (size_t i = 0; i < 15; ++i)
				if (bytes[i] != 0)
				{
					localhost = false;
					break;
				}
			if (localhost && bytes[15] == 1) return false;

			// The final four bytes carry the embedded IPv4 address.
			constexpr std::array<uint8_t, 12> nat64Prefix = { 0x00, 0x64, 0xff, 0x9b };
			return std::memcmp (bytes.data (), nat64Prefix.data (), nat64Prefix.size ()) != 0;
		}

		XorBytes XorHashes (const IdentHash & left, const IdentHash & right)
		{
			XorBytes result {};
			const uint8_t * leftBytes = left.data ();
			const uint8_t * rightBytes = right.data ();
			for (size_t i = 0; i < result.size (); ++i)
				result[i] = static_cast<uint8_t> (leftBytes[i] ^ rightBytes[i]);
			return result;
		}

		IdentHash ToIdentHash (const XorBytes & bytes)
		{
			IdentHash result {};
			result.Fill (0);
			std::memcpy (result (), bytes.data (), bytes.size ());
			return result;
		}

		int CompareXor (const XorBytes & left, const XorBytes & right)
		{
			return std::memcmp (left.data (), right.data (), left.size ());
		}

		bool PairLess (const PairCandidate & left, const PairCandidate & right,
			const std::vector<NormalizedRouter> & routers)
		{
			const int distance = CompareXor (left.distance, right.distance);
			if (distance != 0) return distance < 0;
			const IdentHash & leftFirst = routers[left.first].hash;
			const IdentHash & rightFirst = routers[right.first].hash;
			if (leftFirst != rightFirst) return leftFirst < rightFirst;
			return routers[left.second].hash < routers[right.second].hash;
		}

		bool EqualsIgnoreAsciiCase (std::string_view left, std::string_view right)
		{
			if (left.size () != right.size ()) return false;
			for (size_t i = 0; i < left.size (); ++i)
			{
				const auto a = static_cast<unsigned char> (left[i]);
				const auto b = static_cast<unsigned char> (right[i]);
				if (std::tolower (a) != std::tolower (b)) return false;
			}
			return true;
		}

		std::string FormatCount (size_t count)
		{
			return std::to_string (count) + (count == 1 ? " other" : " others");
		}

		std::string FormatVersion (const SybilVersion & version)
		{
			return std::to_string (version.major) + '.' + std::to_string (version.minor) + '.'
				+ std::to_string (version.micro);
		}

		// Plain-text duration for the first-heard reason. It contains
		// only digits and ASCII unit letters, so no HTML or control
		// characters can be introduced.
		std::string FormatAge (uint64_t ageMs)
		{
			const uint64_t seconds = ageMs / 1000;
			if (seconds < 60)
				return std::to_string (seconds) + "s";
			const uint64_t minutes = seconds / 60;
			if (minutes < 60)
				return std::to_string (minutes) + "m " + std::to_string (seconds % 60) + "s";
			const uint64_t hours = minutes / 60;
			return std::to_string (hours) + "h " + std::to_string (minutes % 60) + "m";
		}

		void AddPoints (Accumulator & accumulator, double points, std::string reason)
		{
			accumulator.hasEntry = true;
			accumulator.points += points;
			if (accumulator.reasons.size () < SYBIL_MAX_REASONS_PER_ROUTER)
			{
				accumulator.reasons.push_back (SanitizeSybilReason (reason));
				accumulator.reasonPoints.push_back (points);
			}
		}

		NormalizedRouter NormalizeRouter (const SybilRouterFacts & facts)
		{
			NormalizedRouter result;
			result.hash = facts.hash;
			result.isFloodfill = facts.isFloodfill;
			result.hasReachableCapability = facts.hasReachableCapability;
			result.runtimeBanned = facts.runtimeBanned;
			result.version = facts.version;
			result.firstHeardAtMs = facts.firstHeardAtMs;
			result.lookupFailures = facts.lookupFailures;
			result.lookupEvents = facts.lookupEvents;

			SybilFamilyStatus status = facts.family.status;
			const std::string_view rawName = facts.family.name;
			if (status == SybilFamilyStatus::NoFamily)
			{
				result.familyStatus = SybilFamilyStatus::NoFamily;
			}
			else
			{
				const bool bounded = rawName.size () <= SYBIL_MAX_FAMILY_NAME_LENGTH;
				if (!bounded || rawName.empty ())
					status = SybilFamilyStatus::UnknownFamily;
				result.familyStatus = status;
				if (bounded) result.familyRaw.assign (rawName);
				result.familyDisplay = SanitizeIdentifier (TrimTo (rawName, SYBIL_MAX_FAMILY_NAME_LENGTH),
					SYBIL_MAX_FAMILY_NAME_LENGTH);
				if (result.familyRaw.empty () && !result.familyDisplay.empty ())
					result.familyRaw = result.familyDisplay;
			}

			if (facts.ipv4) result.ipv4 = facts.ipv4;
			if (facts.ipv6 && IsUsableIpv6 (*facts.ipv6)) result.ipv6 = facts.ipv6;
			return result;
		}

		std::vector<NormalizedRouter> SelectRouters (const SybilAnalysisRequest & request,
			std::span<const SybilRouterFacts> facts, bool & inputTruncated)
		{
			inputTruncated = facts.size () > SYBIL_MAX_ROUTERS;
			const size_t copyCount = std::min (facts.size (), SYBIL_MAX_ROUTERS);
			std::vector<NormalizedRouter> normalized;
			normalized.reserve (copyCount);
			for (size_t i = 0; i < copyCount; ++i)
				normalized.push_back (NormalizeRouter (facts[i]));

			// Deterministic order and duplicate removal. Duplicate
			// hashes keep the first supplied item.
			std::stable_sort (normalized.begin (), normalized.end (),
				[] (const NormalizedRouter & left, const NormalizedRouter & right) {
					return left.hash < right.hash;
				});
			std::vector<NormalizedRouter> unique;
			unique.reserve (normalized.size ());
			for (auto & router : normalized)
			{
				if (!unique.empty () && unique.back ().hash == router.hash) continue;
				if (router.hash == request.selfHash) continue;
				if (!request.includeAll && !router.isFloodfill) continue;
				unique.push_back (std::move (router));
			}
			return unique;
		}

		std::vector<NormalizedDestination> SelectDestinations (const SybilAnalysisRequest & request,
			bool & truncated)
		{
			truncated = request.localDestinations.size () > SYBIL_MAX_LOCAL_DESTINATIONS;
			const size_t copyCount = std::min (request.localDestinations.size (), SYBIL_MAX_LOCAL_DESTINATIONS);
			std::vector<NormalizedDestination> result;
			result.reserve (copyCount);
			for (size_t i = 0; i < copyCount; ++i)
			{
				const auto & destination = request.localDestinations[i];
				NormalizedDestination normalized;
				normalized.hash = destination.hash;
				normalized.today = destination.routingKeyToday;
				normalized.tomorrow = destination.routingKeyTomorrow;
				normalized.label = SanitizeIdentifier (TrimTo (destination.label, SYBIL_MAX_LABEL_LENGTH),
					SYBIL_MAX_LABEL_LENGTH);
				if (normalized.label.empty ())
					normalized.label = destination.hash.ToBase64 ().substr (0, 4);
				result.push_back (std::move (normalized));
			}
			std::stable_sort (result.begin (), result.end (),
				[] (const NormalizedDestination & left, const NormalizedDestination & right) {
					return left.hash < right.hash;
				});
			return result;
		}

		void AddFamilyPoints (const SybilAnalysisRequest & request,
			const std::vector<NormalizedRouter> & routers, std::vector<Accumulator> & accumulators)
		{
			const std::string_view ourFamily = request.ourFamilyName.size () <= SYBIL_MAX_FAMILY_NAME_LENGTH
				? std::string_view (request.ourFamilyName)
				: std::string_view {};
			const std::string ourDisplay = SanitizeIdentifier (
				TrimTo (request.ourFamilyName, SYBIL_MAX_FAMILY_NAME_LENGTH), SYBIL_MAX_FAMILY_NAME_LENGTH);

			std::map<std::string, size_t> counts;
			for (const auto & router : routers)
			{
				if (router.familyStatus == SybilFamilyStatus::NoFamily) continue;
				++counts[router.familyRaw];
			}

			for (size_t i = 0; i < routers.size (); ++i)
			{
				const auto & router = routers[i];
				if (router.familyStatus == SybilFamilyStatus::NoFamily) continue;
				const size_t count = counts[router.familyRaw];
				const size_t others = count > 0 ? count - 1 : 0;
				const bool ours = !ourFamily.empty () && EqualsIgnoreAsciiCase (router.familyRaw, ourFamily);
				double points = SYBIL_POINTS_FAMILY;
				std::string reason;

				if (ours)
				{
					if (router.familyStatus == SybilFamilyStatus::VerifiedKnownKey)
					{
						points = SYBIL_POINTS_OUR_FAMILY;
						reason = "Our family \"" + ourDisplay + "\"";
					}
					else
					{
						points = SYBIL_POINTS_BAD_OUR_FAMILY;
						reason = "Spoofed our family \"" + ourDisplay + "\"";
					}
				}
				else
				{
					switch (router.familyStatus)
					{
					case SybilFamilyStatus::VerifiedKnownKey:
						points = SYBIL_POINTS_FAMILY_VERIFIED;
						reason = "In verified family \"" + router.familyDisplay + "\"";
						break;
					case SybilFamilyStatus::NoSignature:
					case SybilFamilyStatus::BadSignature:
						points = SYBIL_POINTS_BAD_FAMILY;
						reason = "Bad family config \"" + router.familyDisplay + "\"";
						break;
					case SybilFamilyStatus::UnknownFamily:
					case SybilFamilyStatus::UnsupportedKey:
					default:
						points = SYBIL_POINTS_FAMILY;
						reason = "In unverified family \"" + router.familyDisplay + "\"";
						break;
					}
				}
				if (others > 0 && !reason.empty ())
					reason += " with " + FormatCount (others);
				AddPoints (accumulators[i], points, std::move (reason));
			}
		}

		void AddOurIpPoints (const SybilAnalysisRequest & request,
			const std::vector<NormalizedRouter> & routers, std::vector<Accumulator> & accumulators)
		{
			std::optional<Ipv6Bytes> localIpv6;
			if (request.localIpv6 && IsUsableIpv6 (*request.localIpv6)) localIpv6 = request.localIpv6;
			if (!request.localIpv4 && !localIpv6) return;

			for (size_t i = 0; i < routers.size (); ++i)
			{
				const auto & router = routers[i];
				if (request.localIpv4 && router.ipv4)
				{
					const auto & local = *request.localIpv4;
					const auto & candidate = *router.ipv4;
					if (local[0] == candidate[0] && local[1] == candidate[1])
					{
						if (local[2] == candidate[2])
						{
							if (local[3] == candidate[3])
								AddPoints (accumulators[i], SYBIL_POINTS_US_IPV4_32, "Same IP as us");
							else
								AddPoints (accumulators[i], SYBIL_POINTS_US_IPV4_24, "Same IPv4 /24 as us");
						}
						else
							AddPoints (accumulators[i], SYBIL_POINTS_US_IPV4_16, "Same IPv4 /16 as us");
					}
				}
				if (localIpv6 && router.ipv6)
				{
					const auto & local = *localIpv6;
					const auto & candidate = *router.ipv6;
					if (std::memcmp (local.data (), candidate.data (), 6) == 0)
					{
						if (local[6] == candidate[6] && local[7] == candidate[7])
							AddPoints (accumulators[i], SYBIL_POINTS_US_IPV6_64, "Same IPv6 /64 as us");
						else
							AddPoints (accumulators[i], SYBIL_POINTS_US_IPV6_48, "Same IPv6 /48 as us");
					}
				}
			}
		}

		void AddIpGroupPoints (const std::vector<NormalizedRouter> & routers,
			std::vector<Accumulator> & accumulators)
		{
			std::map<uint32_t, size_t> ipv4Counts;
			std::map<uint32_t, size_t> ipv4_24Counts;
			std::map<uint16_t, size_t> ipv4_16Counts;
			std::map<std::array<uint8_t, 8>, size_t> ipv6_64Counts;
			std::map<std::array<uint8_t, 6>, size_t> ipv6_48Counts;

			for (const auto & router : routers)
			{
				if (router.ipv4)
				{
					const auto & ip = *router.ipv4;
					const uint32_t value = (static_cast<uint32_t> (ip[0]) << 24)
						| (static_cast<uint32_t> (ip[1]) << 16) | (static_cast<uint32_t> (ip[2]) << 8)
						| static_cast<uint32_t> (ip[3]);
					++ipv4Counts[value];
					++ipv4_24Counts[value & 0xFFFFFF00u];
					const uint16_t value16 = static_cast<uint16_t> ((static_cast<uint16_t> (ip[0]) << 8) | ip[1]);
					++ipv4_16Counts[value16];
				}
				if (router.ipv6)
				{
					const auto & ip = *router.ipv6;
					std::array<uint8_t, 8> key64 {};
					std::array<uint8_t, 6> key48 {};
					std::copy_n (ip.begin (), key64.size (), key64.begin ());
					std::copy_n (ip.begin (), key48.size (), key48.begin ());
					++ipv6_64Counts[key64];
					++ipv6_48Counts[key48];
				}
			}

			for (const auto & [key, count] : ipv4Counts)
			{
				if (count < 2) continue;
				const uint8_t i0 = static_cast<uint8_t> ((key >> 24) & 0xFF);
				const uint8_t i1 = static_cast<uint8_t> ((key >> 16) & 0xFF);
				const uint8_t i2 = static_cast<uint8_t> ((key >> 8) & 0xFF);
				const uint8_t i3 = static_cast<uint8_t> (key & 0xFF);
				const size_t others = count - 1;
				for (size_t i = 0; i < routers.size (); ++i)
				{
					if (!routers[i].ipv4) continue;
					const auto & ip = *routers[i].ipv4;
					if (ip[0] != i0 || ip[1] != i1 || ip[2] != i2 || ip[3] != i3) continue;
					AddPoints (accumulators[i], SYBIL_POINTS_IPV4_32 * static_cast<double> (others),
						"Same IPv4 /32 with " + FormatCount (others));
				}
			}
			for (const auto & [key, count] : ipv4_24Counts)
			{
				if (count < 2) continue;
				const uint8_t i0 = static_cast<uint8_t> ((key >> 24) & 0xFF);
				const uint8_t i1 = static_cast<uint8_t> ((key >> 16) & 0xFF);
				const uint8_t i2 = static_cast<uint8_t> ((key >> 8) & 0xFF);
				const size_t others = count - 1;
				for (size_t i = 0; i < routers.size (); ++i)
				{
					if (!routers[i].ipv4) continue;
					const auto & router = routers[i];
					const auto & ip = *router.ipv4;
					if (ip[0] != i0 || ip[1] != i1 || ip[2] != i2) continue;
					const bool exempt = router.familyStatus == SybilFamilyStatus::VerifiedKnownKey
						&& (EqualsIgnoreAsciiCase (router.familyRaw, "sunysb")
							|| EqualsIgnoreAsciiCase (router.familyRaw, "stormycloud"));
					if (exempt) continue;
					AddPoints (accumulators[i], SYBIL_POINTS_IPV4_24 * static_cast<double> (others),
						"Same IPv4 /24 with " + FormatCount (others));
				}
			}
			for (const auto & [key, count] : ipv4_16Counts)
			{
				if (count < 4) continue;
				const uint8_t i0 = static_cast<uint8_t> ((key >> 8) & 0xFF);
				const uint8_t i1 = static_cast<uint8_t> (key & 0xFF);
				const size_t others = count - 1;
				for (size_t i = 0; i < routers.size (); ++i)
				{
					if (!routers[i].ipv4) continue;
					const auto & ip = *routers[i].ipv4;
					if (ip[0] != i0 || ip[1] != i1) continue;
					AddPoints (accumulators[i], SYBIL_POINTS_IPV4_16 * static_cast<double> (others),
						"Same IPv4 /16 with " + FormatCount (others));
				}
			}
			for (const auto & [key, count] : ipv6_64Counts)
			{
				if (count < 2) continue;
				const size_t others = count - 1;
				for (size_t i = 0; i < routers.size (); ++i)
				{
					if (!routers[i].ipv6) continue;
					if (std::memcmp (routers[i].ipv6->data (), key.data (), key.size ()) != 0) continue;
					AddPoints (accumulators[i], SYBIL_POINTS_IPV6_64 * static_cast<double> (others),
						"Same IPv6 /64 with " + FormatCount (others));
				}
			}
			for (const auto & [key, count] : ipv6_48Counts)
			{
				if (count < 4) continue;
				const size_t others = count - 1;
				for (size_t i = 0; i < routers.size (); ++i)
				{
					if (!routers[i].ipv6) continue;
					if (std::memcmp (routers[i].ipv6->data (), key.data (), key.size ()) != 0) continue;
					AddPoints (accumulators[i], SYBIL_POINTS_IPV6_48 * static_cast<double> (others),
						"Same IPv6 /48 with " + FormatCount (others));
				}
			}
		}

		void AddPairPoints (const std::vector<NormalizedRouter> & routers,
			std::vector<Accumulator> & accumulators, SybilReport & report)
		{
			std::vector<PairCandidate> pairs;
			pairs.reserve (SYBIL_PAIR_MAX);
			size_t checks = 0;
			bool stopped = false;
			for (size_t i = 0; i < routers.size () && !stopped; ++i)
			{
				if (!routers[i].isFloodfill) continue;
				for (size_t j = i + 1; j < routers.size (); ++j)
				{
					if (!routers[j].isFloodfill) continue;
					if (checks >= SYBIL_MAX_PAIR_CHECKS)
					{
						report.pairLimitReached = true;
						stopped = true;
						break;
					}
					++checks;
					PairCandidate candidate;
					candidate.first = i;
					candidate.second = j;
					candidate.distance = XorHashes (routers[i].hash, routers[j].hash);
					if (pairs.size () < SYBIL_PAIR_MAX)
					{
						pairs.push_back (candidate);
						std::sort (pairs.begin (), pairs.end (),
							[&routers] (const PairCandidate & left, const PairCandidate & right) {
								return PairLess (left, right, routers);
							});
					}
					else if (PairLess (candidate, pairs.back (), routers))
					{
						pairs.back () = candidate;
						std::sort (pairs.begin (), pairs.end (),
							[&routers] (const PairCandidate & left, const PairCandidate & right) {
								return PairLess (left, right, routers);
							});
					}
				}
			}
			std::sort (pairs.begin (), pairs.end (),
				[&routers] (const PairCandidate & left, const PairCandidate & right) {
					return PairLess (left, right, routers);
				});
			report.pairCount = pairs.size ();
			for (const auto & pair : pairs)
			{
				const double distance = SybilBiLog2 (ToIdentHash (pair.distance));
				double points = SYBIL_MIN_CLOSE - distance;
				if (points < 0.0) break;
				points *= SYBIL_PAIR_DISTANCE_FACTOR;
				const std::string firstHash = routers[pair.first].hash.ToBase64 ();
				const std::string secondHash = routers[pair.second].hash.ToBase64 ();
				AddPoints (accumulators[pair.first], points,
					"Very close (" + SybilFormatFixed2 (distance) + ") to other floodfill " + secondHash);
				AddPoints (accumulators[pair.second], points,
					"Very close (" + SybilFormatFixed2 (distance) + ") to other floodfill " + firstHash);
			}
		}

		void AddKeyProximity (const IdentHash & key, std::string_view label,
			const std::vector<NormalizedRouter> & routers, std::vector<Accumulator> & accumulators)
		{
			if (routers.empty ()) return;
			std::vector<size_t> order (routers.size ());
			std::iota (order.begin (), order.end (), 0);
			std::vector<XorBytes> distances (routers.size ());
			for (size_t i = 0; i < routers.size (); ++i)
				distances[i] = XorHashes (key, routers[i].hash);
			std::sort (order.begin (), order.end (), [&] (size_t left, size_t right) {
				const int cmp = CompareXor (distances[left], distances[right]);
				if (cmp != 0) return cmp < 0;
				return routers[left].hash < routers[right].hash;
			});
			const size_t count = std::min (SYBIL_CLOSE_MAX, order.size ());
			const std::string keyText = key.ToBase64 ();
			for (size_t position = 0; position < count; ++position)
			{
				const size_t index = order[position];
				if (!routers[index].isFloodfill) continue;
				const double distance = SybilBiLog2 (ToIdentHash (distances[index]));
				double points = SYBIL_MIN_CLOSE - distance;
				if (points <= 0.0) break;
				points *= SYBIL_OUR_KEY_FACTOR;
				AddPoints (accumulators[index], points,
					"Very close (" + SybilFormatFixed2 (distance) + ") to our key " + std::string (label)
						+ ": " + keyText);
			}
		}

		// Java Analysis.addProfilePoints: the runtime-ban analogue applies
		// to every selected router. Profile age and lookup-failure points
		// apply only to floodfill routers. request.generatedAt is the only
		// clock; this function performs no profile lookup or I/O.
		void AddProfilePoints (const SybilAnalysisRequest & request,
			const std::vector<NormalizedRouter> & routers, std::vector<Accumulator> & accumulators)
		{
			const uint64_t now = request.generatedAt;
			for (size_t i = 0; i < routers.size (); ++i)
			{
				const auto & router = routers[i];
				if (router.runtimeBanned)
					AddPoints (accumulators[i], SYBIL_POINTS_BANLIST, "Runtime banned");
				if (!router.isFloodfill) continue;

				if (router.firstHeardAtMs > 0)
				{
					// Match Java long arithmetic: a timestamp ahead of
					// the request clock clamps to age 1 ms, not underflow.
					uint64_t age = now >= router.firstHeardAtMs ? now - router.firstHeardAtMs : 0;
					if (age < 1) age = 1;
					if (age < SYBIL_PROFILE_NEW_AGE_MS)
					{
						const double window = static_cast<double> (SYBIL_PROFILE_NEW_AGE_MS);
						const double points = std::min (SYBIL_POINTS_NEW,
							(window - static_cast<double> (age)) / (window / SYBIL_POINTS_NEW));
						AddPoints (accumulators[i], points,
							"First heard about: " + FormatAge (age) + " ago");
					}
				}

				if (router.lookupEvents > 0)
				{
					const double avg = 100.0 * static_cast<double> (router.lookupFailures)
						/ static_cast<double> (router.lookupEvents);
					if (avg > 40.0)
					{
						const double points = (avg - 40.0) / 6.0;
						const auto display = static_cast<uint64_t> (avg);
						AddPoints (accumulators[i], points,
							"Lookup fail rate " + std::to_string (display) + '%');
					}
				}
			}
		}

		void AddVersionPoints (const SybilAnalysisRequest & request,
			const std::vector<NormalizedRouter> & routers, std::vector<Accumulator> & accumulators)
		{
			if (request.ourVersion.major != 0 || request.ourVersion.minor != 9) return;
			for (size_t i = 0; i < routers.size (); ++i)
			{
				const auto & router = routers[i];
				if (!router.hasReachableCapability)
					AddPoints (accumulators[i], SYBIL_POINTS_UNREACHABLE, "Unreachable");
				if (!router.isFloodfill)
					AddPoints (accumulators[i], SYBIL_POINTS_NONFF, "Non-floodfill");
				if (router.version.major == 0 && router.version.minor == 9)
				{
					const int64_t howOld = static_cast<int64_t> (request.ourVersion.micro)
						- static_cast<int64_t> (router.version.micro);
					if (howOld >= 3)
						AddPoints (accumulators[i], SYBIL_VERSION_FACTOR * static_cast<double> (howOld),
							std::to_string (howOld) + " versions behind");
				}
				else if (router.version.major != 1)
				{
					AddPoints (accumulators[i], SYBIL_POINTS_BAD_VERSION,
						"Strange version " + FormatVersion (router.version));
				}
			}
		}
	}

	namespace
	{
		bool DecodeUtf8 (std::string_view value, size_t index,
			uint32_t & codePoint, size_t & length)
		{
			const uint8_t lead = static_cast<uint8_t> (value[index]);
			if (lead < 0x80)
			{
				codePoint = lead;
				length = 1;
				return true;
			}
			size_t need = 0;
			uint32_t result = 0;
			uint32_t minimum = 0;
			if ((lead & 0xE0) == 0xC0)
			{
				need = 2;
				result = lead & 0x1F;
				minimum = 0x80;
			}
			else if ((lead & 0xF0) == 0xE0)
			{
				need = 3;
				result = lead & 0x0F;
				minimum = 0x800;
			}
			else if ((lead & 0xF8) == 0xF0)
			{
				need = 4;
				result = lead & 0x07;
				minimum = 0x10000;
			}
			else
				return false;
			if (index > value.size () || need > value.size () - index)
				return false;
			for (size_t i = 1; i < need; ++i)
			{
				const uint8_t next = static_cast<uint8_t> (value[index + i]);
				if ((next & 0xC0) != 0x80)
					return false;
				result = (result << 6) | (next & 0x3F);
			}
			if (result < minimum || result > 0x10FFFF
				|| (result >= 0xD800 && result <= 0xDFFF))
				return false;
			codePoint = result;
			length = need;
			return true;
		}

		bool IsStrippedBidi (uint32_t codePoint)
		{
			return codePoint == 0x061C || codePoint == 0x200E
				|| codePoint == 0x200F || codePoint == 0xFEFF
				|| (codePoint >= 0x202A && codePoint <= 0x202E)
				|| (codePoint >= 0x2066 && codePoint <= 0x2069);
		}

		bool IsControlCodePoint (uint32_t codePoint)
		{
			return codePoint < 0x20 || codePoint == 0x7F
				|| (codePoint >= 0x80 && codePoint <= 0x9F)
				|| codePoint == 0x2028 || codePoint == 0x2029;
		}
	}

	std::string SanitizeSybilReason (std::string_view text)
	{
		std::string result;
		result.reserve (std::min (text.size (), SYBIL_MAX_REASON_LENGTH));
		size_t index = 0;
		while (index < text.size ()
			&& result.size () < SYBIL_MAX_REASON_LENGTH)
		{
			uint32_t codePoint = 0;
			size_t length = 0;
			if (!DecodeUtf8 (text, index, codePoint, length))
			{
				if (result.size () < SYBIL_MAX_REASON_LENGTH)
					result.push_back ('_');
				++index;
				continue;
			}
			if (IsStrippedBidi (codePoint))
			{
				index += length;
				continue;
			}
			if (IsControlCodePoint (codePoint))
			{
				if (result.size () < SYBIL_MAX_REASON_LENGTH)
					result.push_back (' ');
				index += length;
				continue;
			}
			if (length > SYBIL_MAX_REASON_LENGTH - result.size ())
				break;
			result.append (text.data () + index, length);
			index += length;
		}
		return result;
	}

	double SybilBiLog2 (const IdentHash & distance)
	{
		const uint8_t * bytes = distance.data ();
		int highestByte = -1;
		for (int i = 0; i < 32; ++i)
		{
			if (bytes[i] != 0)
			{
				highestByte = i;
				break;
			}
		}
		if (highestByte < 0) return -1.0;
		const uint8_t first = bytes[highestByte];
		int bitInByte = 7;
		while (bitInByte > 0 && ((first >> bitInByte) & 1u) == 0)
			--bitInByte;
		const int b = (31 - highestByte) * 8 + bitInByte;
		double fraction = 0.0;
		double weight = 0.5;
		for (int bit = b; bit >= 0; --bit)
		{
			const int byteIndex = 31 - (bit / 8);
			const int bitIndex = bit % 8;
			if ((bytes[byteIndex] & (1u << bitIndex)) != 0)
				fraction += weight;
			weight /= 2.0;
		}
		return static_cast<double> (b) + fraction;
	}

	std::string SybilFormatFixed2 (double value)
	{
		if (!std::isfinite (value)) return "0.00";
		const bool negative = value < 0.0;
		double magnitude = negative ? -value : value;
		constexpr double MAX_MAGNITUDE = 1.0e12;
		if (magnitude > MAX_MAGNITUDE) magnitude = MAX_MAGNITUDE;
		const uint64_t scaled = static_cast<uint64_t> (magnitude * 100.0 + 0.5);
		const uint64_t whole = scaled / 100;
		const uint64_t fraction = scaled % 100;
		std::string result;
		if (negative && scaled != 0) result.push_back ('-');
		result += std::to_string (whole);
		result.push_back ('.');
		result.push_back (static_cast<char> ('0' + (fraction / 10)));
		result.push_back (static_cast<char> ('0' + (fraction % 10)));
		return result;
	}

	SybilReport AnalyzeSybil (const SybilAnalysisRequest & request,
		std::span<const SybilRouterFacts> routerFacts)
	{
		SybilReport report;
		report.generatedAt = request.generatedAt;
		report.includeAll = request.includeAll;
		report.threshold = std::isfinite (request.threshold) && request.threshold >= SYBIL_MIN_BLOCK_POINTS
			? request.threshold
			: SYBIL_MIN_BLOCK_POINTS;

		std::vector<NormalizedRouter> routers = SelectRouters (request, routerFacts, report.inputTruncated);
		std::vector<NormalizedDestination> destinations = SelectDestinations (request, report.destinationsTruncated);
		report.analyzedRouters = routers.size ();
		for (const auto & router : routers)
			if (router.isFloodfill) ++report.floodfillCount;

		std::vector<Accumulator> accumulators (routers.size ());

		AddFamilyPoints (request, routers, accumulators);
		AddOurIpPoints (request, routers, accumulators);
		AddIpGroupPoints (routers, accumulators);
		AddPairPoints (routers, accumulators, report);
		AddKeyProximity (request.localRoutingKeyToday, "our rkey", routers, accumulators);
		AddKeyProximity (request.localRoutingKeyTomorrow, "our rkey (tomorrow)", routers, accumulators);
		AddKeyProximity (request.selfHash, "our router", routers, accumulators);
		for (const auto & destination : destinations)
		{
			AddKeyProximity (destination.today, destination.label, routers, accumulators);
			AddKeyProximity (destination.tomorrow, destination.label + " (tomorrow)", routers, accumulators);
		}
		AddProfilePoints (request, routers, accumulators);
		AddVersionPoints (request, routers, accumulators);

		std::vector<size_t> scored;
		scored.reserve (routers.size ());
		for (size_t i = 0; i < accumulators.size (); ++i)
		{
			if (!accumulators[i].hasEntry) continue;
			scored.push_back (i);
			if (accumulators[i].points >= report.threshold) ++report.overThresholdCount;
		}
		report.scoredRouters = scored.size ();
		std::sort (scored.begin (), scored.end (), [&] (size_t left, size_t right) {
			if (accumulators[left].points != accumulators[right].points)
				return accumulators[left].points > accumulators[right].points;
			return routers[left].hash < routers[right].hash;
		});
		report.entriesTruncated = scored.size () > SYBIL_MAX_REPORT_ENTRIES;
		const size_t entryCount = std::min (scored.size (), SYBIL_MAX_REPORT_ENTRIES);
		report.entries.reserve (entryCount);
		for (size_t i = 0; i < entryCount; ++i)
		{
			const size_t index = scored[i];
			SybilEntry entry;
			entry.hash = routers[index].hash;
			entry.points = accumulators[index].points;
			entry.reasons = std::move (accumulators[index].reasons);
			entry.reasonPoints = std::move (accumulators[index].reasonPoints);
			report.entries.push_back (std::move (entry));
		}
		return report;
	}
}
}
