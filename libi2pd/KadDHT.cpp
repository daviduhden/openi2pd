/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: KadDHT.
 *
 * Implements a binary-trie Kademlia routing table keyed by IdentHash
 * bits, supporting insert, remove, closest-peer selection (one or many,
 * with an optional filter) and stale-entry cleanup. Child nodes are
 * uniquely owned and collapsed singles are promoted; the table does no
 * locking and relies on the caller's synchronisation. Query and cleanup
 * predicates are carried through the traversal stack instead of shared
 * mutable member state.
 *
 */

#include "KadDHT.h"

#include <utility>

namespace i2p
{
namespace data
{
	namespace
	{
		/// Build the replacement subtree for a leaf split: one unary
		/// branch per shared leading bit and a binary split at the
		/// first differing bit. The caller commits the result only
		/// after every allocation succeeds.
		std::unique_ptr<DHTNode> BuildSplitNode (const std::shared_ptr<RouterInfo> & existing,
			const std::shared_ptr<RouterInfo> & incoming, int level)
		{
			const int existingBit = existing->GetIdentHash ().GetBit (level);
			const int incomingBit = incoming->GetIdentHash ().GetBit (level);
			auto node = std::make_unique<DHTNode> ();
			if (existingBit == incomingBit)
			{
				auto child = BuildSplitNode (existing, incoming, level + 1);
				if (existingBit)
					node->SetBranch (nullptr, std::move (child));
				else
					node->SetBranch (std::move (child), nullptr);
				return node;
			}
			auto existingChild = std::make_unique<DHTNode> (existing);
			auto incomingChild = std::make_unique<DHTNode> (incoming);
			if (incomingBit)
				node->SetBranch (std::move (existingChild), std::move (incomingChild));
			else
				node->SetBranch (std::move (incomingChild), std::move (existingChild));
			return node;
		}
	}

	void DHTNode::MoveRouterUp (bool fromOne) noexcept
	{
		auto * branch = GetBranch ();
		if (!branch) return;
		auto & side = fromOne ? branch->one : branch->zero;
		if (!side || !side->IsLeaf ()) return;
		SetRouter (std::move (side->GetRouter ()));
	}

	DHTTable::DHTTable ()
		: m_Root (std::make_unique<DHTNode> ())
		, m_Size (0)
	{
	}

	DHTTable::~DHTTable () = default;

	void DHTTable::Clear ()
	{
		// Allocate the replacement before releasing the old tree so a failed
		// allocation leaves the table unchanged.
		m_Root = std::make_unique<DHTNode> ();
		m_Size = 0;
	}

	void DHTTable::Insert (const std::shared_ptr<RouterInfo> & r)
	{
		if (!r) return;
		Insert (r, m_Root.get (), 0);
	}

	void DHTTable::Insert (const std::shared_ptr<RouterInfo> & r, DHTNode * root, int level)
	{
		if (auto * branch = root->GetBranch ())
		{
			const int bit = r->GetIdentHash ().GetBit (level);
			auto & child = bit ? branch->one : branch->zero;
			if (!child)
			{
				child = std::make_unique<DHTNode> (r);
				m_Size++;
				return;
			}
			Insert (r, child.get (), level + 1);
			return;
		}
		if (root->IsEmpty ())
		{
			root->SetRouter (r);
			m_Size++;
			return;
		}
		const auto & existing = root->GetRouter ();
		if (existing->GetIdentHash () == r->GetIdentHash ())
		{
			root->SetRouter (r); // replace
			return;
		}
		auto split = BuildSplitNode (existing, r, level);
		root->m_State = std::move (split->m_State);
		m_Size++;
	}

	bool DHTTable::Remove (const IdentHash & h)
	{
		return Remove (h, m_Root.get (), 0);
	}

	bool DHTTable::Remove (const IdentHash & h, DHTNode * root, int level)
	{
		if (!root) return false;
		if (root->IsLeaf ())
		{
			if (root->GetRouter ()->GetIdentHash () == h)
			{
				root->Clear ();
				m_Size--;
				return true;
			}
			return false;
		}
		auto * branch = root->GetBranch ();
		if (!branch) return false;
		const int bit = h.GetBit (level);
		if (bit)
		{
			if (branch->one && Remove (h, branch->one.get (), level + 1))
			{
				if (branch->one->IsEmpty ())
				{
					branch->one.reset ();
					if (branch->zero && branch->zero->IsLeaf ())
						root->MoveRouterUp (false);
					else if (!branch->zero)
						root->Clear ();
				}
				else if (branch->one->IsLeaf () && !branch->zero)
					root->MoveRouterUp (true);
				return true;
			}
		}
		else
		{
			if (branch->zero && Remove (h, branch->zero.get (), level + 1))
			{
				if (branch->zero->IsEmpty ())
				{
					branch->zero.reset ();
					if (branch->one && branch->one->IsLeaf ())
						root->MoveRouterUp (true);
					else if (!branch->one)
						root->Clear ();
				}
				else if (branch->zero->IsLeaf () && !branch->one)
					root->MoveRouterUp (false);
				return true;
			}
		}
		return false;
	}

	std::shared_ptr<RouterInfo> DHTTable::FindClosest (const IdentHash & h, const Filter & filter) const
	{
		if (!filter)
		{
			AcceptAll accept;
			return FindClosest (h, m_Root.get (), 0, accept);
		}
		return FindClosest (h, m_Root.get (), 0, filter);
	}

	std::vector<std::shared_ptr<RouterInfo>> DHTTable::FindClosest (
		const IdentHash & h, size_t num, const Filter & filter) const
	{
		std::vector<std::shared_ptr<RouterInfo>> vec;
		if (num > 0)
		{
			if (filter)
				FindClosest (h, num, m_Root.get (), 0, vec, filter);
			else
			{
				AcceptAll accept;
				FindClosest (h, num, m_Root.get (), 0, vec, accept);
			}
		}
		return vec;
	}

	void DHTTable::Cleanup (const Filter & filter)
	{
		if (!filter)
		{
			Clear ();
			return;
		}
		Cleanup (m_Root.get (), filter);
	}

	void DHTTable::Print (std::stringstream & s)
	{
		Print (s, m_Root.get (), 0);
	}

	void DHTTable::Print (std::stringstream & s, const DHTNode * root, int level) const
	{
		if (!root) return;
		s << std::string (level, '-');
		if (root->IsLeaf ())
			s << '>' << GetIdentHashAbbreviation (root->GetRouter ()->GetIdentHash ());
		s << std::endl;
		if (const auto * branch = root->GetBranch ())
		{
			if (branch->zero)
			{
				s << std::string (level, '-') << "0" << std::endl;
				Print (s, branch->zero.get (), level + 1);
			}
			if (branch->one)
			{
				s << std::string (level, '-') << "1" << std::endl;
				Print (s, branch->one.get (), level + 1);
			}
		}
	}
}
}
