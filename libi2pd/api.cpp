/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: api.
 *
 * Implements the embeddable C++ API that initialises configuration,
 * storage and crypto and starts or stops NetDB, transports, tunnels and
 * the router context. Local destinations, streams and LeaseSet lookups
 * are exposed, and startup is separated from initialisation so a host
 * can install its own log stream.
 *
 */

#include <string>
#include <map>
#include <stdexcept>
#include "Config.h"
#include "Log.h"
#include "NetDb.hpp"
#include "Transports.h"
#include "Tunnel.h"
#include "RouterContext.h"
#include "Identity.h"
#include "Destination.h"
#include "Crypto.h"
#include "FS.h"
#include "api.h"

namespace i2p
{
namespace api
{
	void InitI2P (int argc, char * argv[], const char * appName)
	{
		i2p::config::Init ();
		i2p::config::ParseCmdline (argc, argv, true); // ignore unknown options and help
		i2p::config::Finalize ();

		std::string datadir;
		i2p::config::GetOption ("datadir", datadir);

		i2p::fs::SetAppName (appName);
		i2p::fs::DetectDataDir (datadir, false);
		i2p::fs::Init ();

		bool precomputation;
		i2p::config::GetOption ("precomputation.elgamal", precomputation);
		if (!i2p::crypto::InitCrypto (precomputation))
			throw std::runtime_error ("Crypto: required libcrypto provider algorithms are unavailable");

		int netID;
		i2p::config::GetOption ("netid", netID);
		i2p::context.SetNetID (netID);

		bool checkReserved;
		i2p::config::GetOption ("reservedrange", checkReserved);
		i2p::transport::transports.SetCheckReserved (checkReserved);
		bool diversity = true;
		i2p::config::GetOption ("tunneldiversity", diversity);
		i2p::transport::transports.SetTunnelDiversity (diversity);

		i2p::context.Init ();
	}

	void TerminateI2P ()
	{
		i2p::crypto::TerminateCrypto ();
	}

	void StartI2P (std::shared_ptr<std::ostream> logStream)
	{
		if (logStream)
			i2p::log::Logger ().SendTo (logStream);
		else
			i2p::log::Logger ().SendTo (i2p::fs::DataDirPath (i2p::fs::GetAppName () + ".log"));
		i2p::log::Logger ().Start ();
		i2p::transport::InitTransports ();
		LogPrint (eLogInfo, "API: Starting NetDB");
		if (!i2p::data::netdb.Start ())
		{
			if (!i2p::context.DrainPersistence ()) LogPrint (eLogError, "API: Router persistence failed");
			i2p::log::Logger ().Stop ();
			return;
		}
		LogPrint (eLogInfo, "API: Starting Transports");
		bool ntcp2, ssu2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		i2p::config::GetOption ("ssu2.enabled", ssu2);
		i2p::transport::transports.Start (ntcp2, ssu2);
		if (!i2p::transport::transports.IsRunning ()
			|| (!i2p::transport::transports.IsBoundSSU2 () && !i2p::transport::transports.IsBoundNTCP2 ()))
		{
			i2p::transport::transports.Stop ();
			i2p::data::netdb.Stop ();
			if (!i2p::context.DrainPersistence ()) LogPrint (eLogError, "API: Router persistence failed");
			i2p::log::Logger ().Stop ();
			return;
		}
		LogPrint (eLogInfo, "API: Starting Tunnels");
		i2p::tunnel::tunnels.Start ();
		LogPrint (eLogInfo, "API: Starting Router context");
		i2p::context.Start ();
	}

	void StopI2P ()
	{
		LogPrint (eLogInfo, "API: Shutting down");
		LogPrint (eLogInfo, "API: Stopping Router context");
		i2p::context.Stop ();
		LogPrint (eLogInfo, "API: Stopping Tunnels");
		i2p::tunnel::tunnels.Stop ();
		LogPrint (eLogInfo, "API: Stopping Transports");
		i2p::transport::transports.Stop ();
		LogPrint (eLogInfo, "API: Stopping NetDB");
		i2p::data::netdb.Stop ();
		i2p::log::Logger ().Stop ();
	}

	void RunPeerTest ()
	{
		i2p::transport::transports.PeerTest ();
	}

	std::shared_ptr<i2p::client::ClientDestination> CreateLocalDestination (
		const i2p::data::PrivateKeys & keys, bool isPublic, const i2p::util::Mapping * params)
	{
		auto localDestination = std::make_shared<i2p::client::RunnableClientDestination> (keys, isPublic, params);
		localDestination->Start ();
		return localDestination;
	}

	std::shared_ptr<i2p::client::ClientDestination> CreateLocalDestination (
		bool isPublic, i2p::data::SigningKeyType sigType, const i2p::util::Mapping * params)
	{
		i2p::data::PrivateKeys keys = i2p::data::PrivateKeys::CreateRandomKeys (sigType);
		auto localDestination = std::make_shared<i2p::client::RunnableClientDestination> (keys, isPublic, params);
		localDestination->Start ();
		return localDestination;
	}

	void DestroyLocalDestination (std::shared_ptr<i2p::client::ClientDestination> dest)
	{
		if (dest) dest->Stop ();
	}

	void RequestLeaseSet (std::shared_ptr<i2p::client::ClientDestination> dest, const i2p::data::IdentHash & remote)
	{
		if (dest) dest->RequestDestination (remote);
	}

	std::shared_ptr<i2p::stream::Stream> CreateStream (
		std::shared_ptr<i2p::client::ClientDestination> dest, const i2p::data::IdentHash & remote)
	{
		if (!dest) return nullptr;
		auto leaseSet = dest->FindLeaseSet (remote);
		if (leaseSet)
		{
			auto stream = dest->CreateStream (leaseSet);
			if (!stream) return nullptr;
			stream->Send (nullptr, 0); // connect
			return stream;
		}
		else
		{
			RequestLeaseSet (dest, remote);
			return nullptr;
		}
	}

	void AcceptStream (std::shared_ptr<i2p::client::ClientDestination> dest,
		const i2p::stream::StreamingDestination::Acceptor & acceptor)
	{
		if (dest) dest->AcceptStreams (acceptor);
	}

	void DestroyStream (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (stream) stream->AsyncClose ();
	}
}
}
