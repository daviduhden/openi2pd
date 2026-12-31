/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TunnelConfig.
 *
 * Describes tunnel hop configuration and short ECIES build records: hop
 * keys, reply routing, record encryption/decryption and phony hops.
 * TunnelConfig assembles inbound and outbound hop chains;
 * ZeroHopsTunnelConfig covers the local shortcut case.
 *
 */

#ifndef TUNNEL_CONFIG_H__
#define TUNNEL_CONFIG_H__

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <vector>
#include "Identity.h"
#include "RouterContext.h"
#include "Crypto.h"
#include "Random.h"

namespace i2p
{
namespace tunnel
{
	/// Reserve zero for direct delivery. Propagate provider failures
	/// and bound retries even if a source continually returns zero.
	template <i2p::crypto::detail::RandomWordSource Next> uint32_t GenerateTunnelID (Next && next)
	{
		for (int attempt = 0; attempt < 8; ++attempt)
			if (const auto id = std::invoke (next)) return id;
		throw std::runtime_error ("Nonzero tunnel ID unavailable");
	}

	/// One build record's keys and routing data for a configured hop.
	/// next and prev are non-owning links into the owning TunnelConfig.
	/// @see https://i2p.net/en/docs/specs/tunnel-creation/
	struct TunnelHopConfig
	{
		std::shared_ptr<const i2p::data::IdentityEx> ident;
		i2p::data::IdentHash nextIdent;
		uint32_t tunnelID, nextTunnelID;
		uint8_t layerKey[32];
		uint8_t ivKey[32];
		uint8_t replyKey[32];
		bool isGateway, isEndpoint;

		TunnelHopConfig *next, *prev;
		int recordIndex; // record # in tunnel build message

		TunnelHopConfig (std::shared_ptr<const i2p::data::IdentityEx> r);
		virtual ~TunnelHopConfig () { };

		void SetNextIdent (const i2p::data::IdentHash & identHash);
		void SetReplyHop (uint32_t replyTunnelID, const i2p::data::IdentHash & replyIdent);
		void SetNext (TunnelHopConfig * n);
		void SetPrev (TunnelHopConfig * p);

		virtual uint8_t GetRetCode (const uint8_t * records) const = 0;
		/*
		 * Write this hop's build request record at `recordIndex`.
		 *
		 * `numRecords` bounds the record table. Returns false when the record
		 * index is out of range or the record could not be encrypted; the
		 * caller must then fail the whole build instead of sending a
		 * partially initialised record.
		 */
		virtual bool CreateBuildRequestRecord (uint8_t * records, size_t numRecords, uint32_t replyMsgID) = 0;
		virtual bool DecryptBuildResponseRecord (uint8_t * records) const = 0;
		virtual void DecryptRecord (uint8_t * records, int index) const = 0;
		virtual std::pair<const uint8_t *, uint64_t> GetGarlicKey () const
		{
			return { nullptr, 0 };
		}; // return [key,tag]
		bool IsRecordIndexValid (size_t numRecords) const
		{
			return recordIndex >= 0 && static_cast<size_t> (recordIndex) < numRecords;
		}
	};

	struct ShortECIESTunnelHopConfig : public TunnelHopConfig, public i2p::crypto::NoiseSymmetricState
	{
		ShortECIESTunnelHopConfig (std::shared_ptr<const i2p::data::IdentityEx> r)
			: TunnelHopConfig (r) { };

		/* @return False on encryption failure; callers must fail closed. */
		bool EncryptECIES (const uint8_t * clearText, uint8_t * encrypted);

		uint8_t GetRetCode (const uint8_t * records) const override
		{
			return (records + recordIndex * SHORT_TUNNEL_BUILD_RECORD_SIZE)[SHORT_RESPONSE_RECORD_RET_OFFSET];
		};
		bool CreateBuildRequestRecord (uint8_t * records, size_t numRecords, uint32_t replyMsgID) override;
		bool DecryptBuildResponseRecord (uint8_t * records) const override;
		void DecryptRecord (uint8_t * records, int index) const override; // Chacha20
		std::pair<const uint8_t *, uint64_t> GetGarlicKey () const override;
	};

	struct ShortPhonyTunnelHopConfig : public TunnelHopConfig
	{
		ShortPhonyTunnelHopConfig ()
			: TunnelHopConfig (nullptr)
		{
		}
		uint8_t GetRetCode (const uint8_t * /* records */) const override { return 0; }
		bool DecryptBuildResponseRecord (uint8_t * /* records */) const override { return true; }
		void DecryptRecord (uint8_t * /* records */, int /* index */) const override { } // do nothing
		bool CreateBuildRequestRecord (uint8_t * records, size_t numRecords, uint32_t /* replyMsgID */) override;
	};

	/// Owns the ordered hop chain used to construct a tunnel build
	/// request. GetFirstHop()/GetLastHop() return borrowed observers;
	/// insertion/removal of a phony hop or destruction of the config can
	/// invalidate an observer.
	class TunnelConfig
	{
	public:
		TunnelConfig (const std::vector<std::shared_ptr<const i2p::data::IdentityEx>> & peers,
			i2p::data::RouterInfo::CompatibleTransports farEndTransports
			= i2p::data::RouterInfo::eAllTransports); // inbound

		TunnelConfig (const std::vector<std::shared_ptr<const i2p::data::IdentityEx>> & peers, uint32_t replyTunnelID,
			const i2p::data::IdentHash & replyIdent,
			i2p::data::RouterInfo::CompatibleTransports farEndTransports
			= i2p::data::RouterInfo::eAllTransports); // outbound

		virtual ~TunnelConfig () = default;
		TunnelConfig (const TunnelConfig &) = delete;
		TunnelConfig & operator= (const TunnelConfig &) = delete;

		i2p::data::RouterInfo::CompatibleTransports GetFarEndTransports () const { return m_FarEndTransports; }

		TunnelHopConfig * GetFirstHop () const { return m_FirstHop; }

		TunnelHopConfig * GetLastHop () const { return m_LastHop; }

		int GetNumHops () const
		{
			int num = 0;
			TunnelHopConfig * hop = m_FirstHop;
			while (hop)
			{
				num++;
				hop = hop->next;
			}
			return num;
		}

		bool IsEmpty () const { return !m_FirstHop; }

		/// @pre This base implementation requires a non-empty hop chain.
		virtual bool IsInbound () const { return m_FirstHop->isGateway; }

		virtual uint32_t GetTunnelID () const
		{
			if (!m_FirstHop) return 0;
			return IsInbound () ? m_LastHop->nextTunnelID : m_FirstHop->tunnelID;
		}

		virtual uint32_t GetNextTunnelID () const
		{
			if (!m_FirstHop) return 0;
			return m_FirstHop->tunnelID;
		}

		virtual const i2p::data::IdentHash & GetNextIdentHash () const { return m_FirstHop->ident->GetIdentHash (); }

		virtual const i2p::data::IdentHash & GetLastIdentHash () const { return m_LastHop->ident->GetIdentHash (); }

		std::vector<std::shared_ptr<const i2p::data::IdentityEx>> GetPeers () const
		{
			std::vector<std::shared_ptr<const i2p::data::IdentityEx>> peers;
			TunnelHopConfig * hop = m_FirstHop;
			while (hop)
			{
				peers.push_back (hop->ident);
				hop = hop->next;
			}
			return peers;
		}

		size_t GetRecordSize () const { return SHORT_TUNNEL_BUILD_RECORD_SIZE; };

		void CreatePhonyHop ();
		void DeletePhonyHop ();

	protected:
		// this constructor can't be called from outside
		TunnelConfig ()
			: m_FirstHop (nullptr)
			, m_LastHop (nullptr)
			, m_FarEndTransports (i2p::data::RouterInfo::eAllTransports)
		{
		}

	private:
		void CreatePeers (const std::vector<std::shared_ptr<const i2p::data::IdentityEx>> & peers);

	private:
		std::vector<std::unique_ptr<TunnelHopConfig>> m_Hops; // owning, ordered
		TunnelHopConfig *m_FirstHop = nullptr, *m_LastHop = nullptr; // observers into m_Hops
		i2p::data::RouterInfo::CompatibleTransports m_FarEndTransports;
	};

	class ZeroHopsTunnelConfig : public TunnelConfig
	{
	public:
		ZeroHopsTunnelConfig ()
			: m_TunnelID (GenerateTunnelID (i2p::crypto::RandomUInt32))
		{
		}

		bool IsInbound () const { return true; }; // zero-hop loopback has no opposite direction
		uint32_t GetTunnelID () const { return m_TunnelID; };
		uint32_t GetNextTunnelID () const { return m_TunnelID; };
		const i2p::data::IdentHash & GetNextIdentHash () const { return LocalIdentHash (); };
		const i2p::data::IdentHash & GetLastIdentHash () const { return LocalIdentHash (); };

	private:
		static const i2p::data::IdentHash & LocalIdentHash ()
		{
			// Unit tests can construct a zero-hop config before RouterContext
			// has loaded keys. A zero hash is safer than dereferencing a null
			// identity and is never used by a running router in that state.
			static const i2p::data::IdentHash empty { };
			auto identity = i2p::context.GetIdentity ();
			return identity ? identity->GetIdentHash () : empty;
		}
		uint32_t m_TunnelID;
	};
}
}

#endif
