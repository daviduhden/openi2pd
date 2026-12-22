/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: KadDHT.
 *
 * Binary-trie Kademlia routing table ordered by XOR distance over
 * IdentHash. Supports insert, remove, closest-peer lookup with an
 * optional filter and cleanup of stale RouterInfo entries; nodes are
 * uniquely owned and non-copyable.
 *
 */

#ifndef KADDHT_H__
#define KADDHT_H__

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <sstream>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#include "RouterInfo.h"

// Kademlia DHT (XOR distance)

namespace i2p
{
namespace data
{
	class DHTTable;

	/// Binary-trie node modeled as a closed sum type: empty (only
	/// used before the first insert), a leaf holding a router, or an
	/// internal branch with at least one child. A node never holds
	/// both a router and children. Routing entries are shared with
	/// callers only through `shared_ptr`.
	struct DHTNode
	{
		struct Leaf
		{
			std::shared_ptr<RouterInfo> router;
		};

		struct Branch
		{
			std::unique_ptr<DHTNode> zero, one;
		};

	private:
		using Storage = std::variant<std::monostate, Leaf, Branch>;
		Storage m_State;

		friend class DHTTable;

	public:
		DHTNode () = default;
		explicit DHTNode (std::shared_ptr<RouterInfo> router)
		{
			SetRouter (std::move (router));
		}
		~DHTNode () = default;

		DHTNode (const DHTNode &) = delete;
		DHTNode & operator= (const DHTNode &) = delete;

		bool IsEmpty () const { return std::holds_alternative<std::monostate> (m_State); }
		bool IsLeaf () const { return std::holds_alternative<Leaf> (m_State); }
		bool IsBranch () const { return std::holds_alternative<Branch> (m_State); }

		const std::shared_ptr<RouterInfo> & GetRouter () const
		{
			return std::get<Leaf> (m_State).router;
		}
		std::shared_ptr<RouterInfo> & GetRouter ()
		{
			return std::get<Leaf> (m_State).router;
		}

		const Branch * GetBranch () const { return std::get_if<Branch> (&m_State); }
		Branch * GetBranch () { return std::get_if<Branch> (&m_State); }

		/// Replace this node with a leaf; a null router yields the
		/// empty node.
		void SetRouter (std::shared_ptr<RouterInfo> router) noexcept
		{
			if (!router)
			{
				Clear ();
				return;
			}
			m_State = Leaf { std::move (router) };
		}

		/// Replace this node with a branch; two null children yield
		/// the empty node.
		void SetBranch (std::unique_ptr<DHTNode> zero, std::unique_ptr<DHTNode> one) noexcept
		{
			if (!zero && !one)
			{
				Clear ();
				return;
			}
			m_State = Branch { std::move (zero), std::move (one) };
		}

		void Clear () noexcept { m_State = std::monostate {}; }
		void MoveRouterUp (bool fromOne) noexcept;
	};

	/// XOR-distance routing table over 256-bit identity hashes.
	/// The table does not lock. Mutating calls must not overlap any
	/// other access; const queries carry their predicate by argument
	/// and hold no transient member state, so they may nest with one
	/// another while the tree is stable.
	class DHTTable
	{
		using Filter = std::function<bool (const std::shared_ptr<RouterInfo> &)>;

		struct AcceptAll
		{
			bool operator() (const std::shared_ptr<RouterInfo> &) const noexcept { return true; }
		};

	public:
		DHTTable ();
		~DHTTable ();

		/// Insert or replace a router by identity hash, splitting a
		/// leaf at the first differing bit; a null entry is ignored.
		void Insert (const std::shared_ptr<RouterInfo> & r);
		/// Remove the exact identity hash and collapse empty or
		/// single-router branches. @return true if it was present.
		bool Remove (const IdentHash & h);
		/// Return the closest acceptable router in XOR-prefix order,
		/// or null. Rejected leaves are skipped and the other subtree
		/// is tried; the predicate runs on the calling thread and an
		/// exception propagates without leaving query state behind.
		std::shared_ptr<RouterInfo> FindClosest (const IdentHash & h, const Filter & filter = nullptr) const;
		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
			&& (!std::same_as<std::remove_cvref_t<Predicate>, Filter>)
		std::shared_ptr<RouterInfo> FindClosest (const IdentHash & h, Predicate && filter) const
		{
			return FindClosest (h, m_Root.get (), 0, filter);
		}
		/// Return up to @a num acceptable routers in increasing XOR
		/// distance order. A zero count returns an empty vector without
		/// invoking the filter.
		std::vector<std::shared_ptr<RouterInfo>> FindClosest (
			const IdentHash & h, size_t num, const Filter & filter = nullptr) const;
		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
			&& (!std::same_as<std::remove_cvref_t<Predicate>, Filter>)
		std::vector<std::shared_ptr<RouterInfo>> FindClosest (
			const IdentHash & h, size_t num, Predicate && filter) const
		{
			std::vector<std::shared_ptr<RouterInfo>> hashes;
			if (num > 0)
				FindClosest (h, num, m_Root.get (), 0, hashes, filter);
			return hashes;
		}

		void Print (std::stringstream & s);
		size_t GetSize () const { return m_Size; };
		/// Replace the whole tree with an empty root; allocation happens
		/// before the old tree is released.
		void Clear ();
		/// Remove entries for which @a filter returns false and collapse
		/// branches. An empty filter clears the whole table instead; a
		/// throwing predicate propagates without leaving query state
		/// behind.
		void Cleanup (const Filter & filter);
		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
			&& (!std::same_as<std::remove_cvref_t<Predicate>, Filter>)
		void Cleanup (Predicate && filter)
		{
			Cleanup (m_Root.get (), filter);
		}

	private:
		void Insert (const std::shared_ptr<RouterInfo> & r, DHTNode * root, int level); // recursive
		bool Remove (const IdentHash & h, DHTNode * root, int level);

		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
		std::shared_ptr<RouterInfo> FindClosest (
			const IdentHash & h, const DHTNode * root, int level, Predicate & filter) const
		{
			const DHTNode * node = root;
			const DHTNode::Branch * branch = nullptr;
			int currentLevel = level;
			bool split = false;
			do
			{
				if (node->IsLeaf ())
				{
					const auto & router = node->GetRouter ();
					return std::invoke (filter, router) ? router : nullptr;
				}
				branch = node->GetBranch ();
				if (!branch) return nullptr;
				split = branch->zero && branch->one;
				if (!split)
				{
					if (branch->zero)
						node = branch->zero.get ();
					else if (branch->one)
						node = branch->one.get ();
					else
						return nullptr;
					currentLevel++;
				}
			} while (!split);
			const int bit = h.GetBit (currentLevel);
			if (bit)
			{
				if (branch->one)
				{
					auto r = FindClosest (h, branch->one.get (), currentLevel + 1, filter);
					if (r) return r;
				}
				if (branch->zero)
				{
					auto r = FindClosest (h, branch->zero.get (), currentLevel + 1, filter);
					if (r) return r;
				}
			}
			else
			{
				if (branch->zero)
				{
					auto r = FindClosest (h, branch->zero.get (), currentLevel + 1, filter);
					if (r) return r;
				}
				if (branch->one)
				{
					auto r = FindClosest (h, branch->one.get (), currentLevel + 1, filter);
					if (r) return r;
				}
			}
			return nullptr;
		}

		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
		void FindClosest (const IdentHash & h, size_t num, const DHTNode * root, int level,
			std::vector<std::shared_ptr<RouterInfo>> & hashes, Predicate & filter) const
		{
			if (hashes.size () >= num) return;
			const DHTNode * node = root;
			const DHTNode::Branch * branch = nullptr;
			int currentLevel = level;
			bool split = false;
			do
			{
				if (node->IsLeaf ())
				{
					const auto & router = node->GetRouter ();
					if (std::invoke (filter, router)) hashes.push_back (router);
					return;
				}
				branch = node->GetBranch ();
				if (!branch) return;
				split = branch->zero && branch->one;
				if (!split)
				{
					if (branch->zero)
						node = branch->zero.get ();
					else if (branch->one)
						node = branch->one.get ();
					else
						return;
					currentLevel++;
				}
			} while (!split);
			const int bit = h.GetBit (currentLevel);
			if (bit)
			{
				if (branch->one) FindClosest (h, num, branch->one.get (), currentLevel + 1, hashes, filter);
				if (hashes.size () < num && branch->zero)
					FindClosest (h, num, branch->zero.get (), currentLevel + 1, hashes, filter);
			}
			else
			{
				if (branch->zero) FindClosest (h, num, branch->zero.get (), currentLevel + 1, hashes, filter);
				if (hashes.size () < num && branch->one)
					FindClosest (h, num, branch->one.get (), currentLevel + 1, hashes, filter);
			}
		}

		template <typename Predicate>
		requires std::predicate<Predicate &, const std::shared_ptr<RouterInfo> &>
		void Cleanup (DHTNode * root, Predicate & filter)
		{
			if (!root) return;
			if (root->IsLeaf ())
			{
				if (!std::invoke (filter, root->GetRouter ()))
				{
					m_Size--;
					root->Clear ();
				}
				return;
			}
			auto * branch = root->GetBranch ();
			if (!branch) return;
			// Collapse on normal return and on unwind, so a throwing
			// predicate cannot leave empty children or a unary leaf behind.
			struct CollapseGuard
			{
				DHTNode * node;
				~CollapseGuard () noexcept
				{
					auto * current = node->GetBranch ();
					if (!current) return;
					if (current->zero && current->zero->IsEmpty ()) current->zero.reset ();
					if (current->one && current->one->IsEmpty ()) current->one.reset ();
					if (!current->zero && !current->one)
						node->Clear ();
					else if (!current->zero && current->one && current->one->IsLeaf ())
						node->MoveRouterUp (true);
					else if (!current->one && current->zero && current->zero->IsLeaf ())
						node->MoveRouterUp (false);
				}
			};
			CollapseGuard guard { root };
			if (branch->zero) Cleanup (branch->zero.get (), filter);
			if (branch->one) Cleanup (branch->one.get (), filter);
		}

		void Print (std::stringstream & s, const DHTNode * root, int level) const;

	private:
		std::unique_ptr<DHTNode> m_Root;
		size_t m_Size;
	};
}
}

#endif
