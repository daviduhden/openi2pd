/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Ephemeral group frequencies for aggregate diagnostics.
 */
#ifndef OPENI2PD_DIVERSITY_SAMPLE_H
#define OPENI2PD_DIVERSITY_SAMPLE_H
#include <algorithm>
#include <cstddef>
#include <map>
namespace i2p::util
{
	/// Never expose a group key. Zero means insufficient observations.
	template <typename Key> class DiversitySample
	{
		std::map<Key, size_t> groups;
		size_t observations = 0, peak = 0;
	public:
		void Observe (const Key & key)
		{
			if (observations == 1024) return;
			peak = std::max (peak, ++groups[key]);
			++observations;
		}
		/// Largest share rounded up to deciles (1..10).
		unsigned Decile () const
		{
			return observations < 20 ? 0 : static_cast<unsigned> ((10 * peak + observations - 1) / observations);
		}
	};
}
#endif
