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

#include <filesystem>
#include <memory>
#include <string>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>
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
	// The embedding host serializes lifecycle calls. The C wrapper also
	// enforces that requirement when callbacks reenter the host.
	static std::unique_ptr<i2p::fs::DataDirectoryLock> directoryLock;
	static bool servicesAdmitted = false;

	void InitI2P (int argc, char * argv[], const char * appName)
	{
		if (directoryLock) throw std::logic_error ("API: router already initialized");
		if (!appName || !*appName || argc < 0 || (argc && !argv))
			throw std::invalid_argument ("API: invalid initialization arguments");
		const std::string_view name (appName);
		if (name == "." || name == ".." || name.find_first_of ("/\\:") != std::string_view::npos)
			throw std::invalid_argument ("API: expected an application name without a path");
		for (int i = 0; i < argc; ++i)
			if (!argv[i]) throw std::invalid_argument ("API: missing command-line argument");
		// Boost skips argv[0]. A host with no command line still needs
		// the default option map, without reading past an empty array.
		char program[] = "openi2pd";
		char * defaults[] = { program, nullptr };
		i2p::config::Init ();
		i2p::config::ParseCmdline (argc ? argc : 1, argc ? argv : defaults, true);
		i2p::config::ParseEmbeddedConfig ();
		i2p::config::Finalize ();

		std::string datadir;
		i2p::config::GetOption ("datadir", datadir);

		i2p::fs::SetAppName (appName);
		i2p::fs::DetectDataDir (datadir, false);
		i2p::fs::DetectDataDir (std::filesystem::absolute (i2p::fs::GetDataDir ()).string (), false);
		auto guard = std::make_unique<i2p::fs::DataDirectoryLock> ();
		if (!guard->Acquire ()) throw std::runtime_error ("API: data directory lock unavailable");
		if (!i2p::fs::Init ()) throw std::runtime_error ("API: data directory unavailable");
		std::string certsdir;
		i2p::config::GetOption ("certsdir", certsdir);
		i2p::fs::SetCertsDir (certsdir);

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

		try
		{
			i2p::context.Init ();
			directoryLock = std::move (guard);
		}
		catch (...)
		{
			i2p::context.ResetAfterFailedInit ();
			i2p::crypto::TerminateCrypto ();
			throw;
		}
	}

	void TerminateI2P ()
	{
		if (!directoryLock || servicesAdmitted)
			throw std::logic_error ("API: expected an initialized router with stopped services");
		// Init alone queues the initial signed descriptor. Keep the current
		// configuration and data directory authoritative until it is durable.
		if (!i2p::context.DrainPersistence ()) throw std::runtime_error ("API: router persistence failed");
		i2p::crypto::TerminateCrypto ();
		directoryLock.reset ();
	}

	static void StopLogging ()
	{
		auto & logger = i2p::log::Logger ();
		logger.Stop ();
		if (!logger.ResetDestination ()) throw std::runtime_error ("API: log worker still active");
	}

	void StartI2P (std::shared_ptr<std::ostream> logStream)
	{
		if (!TryStartI2P (std::move (logStream))) LogPrint (eLogError, "API: router startup failed");
	}

	bool TryStartI2P (std::shared_ptr<std::ostream> logStream)
	try
	{
		if (!directoryLock || servicesAdmitted || !i2p::log::Logger ().ResetDestination ()) return false;
		if (logStream)
		{
			if (!*logStream) return false;
			i2p::log::Logger ().SendTo (logStream);
		}
		else if (!i2p::log::Logger ().TrySendTo (i2p::fs::DataDirPath (i2p::fs::GetAppName () + ".log")))
			return false;
		servicesAdmitted = true;
		i2p::log::Logger ().Start ();
		i2p::transport::InitTransports ();
		LogPrint (eLogInfo, "API: Starting NetDB");
		if (!i2p::data::netdb.Start ())
		{
			if (!i2p::context.DrainPersistence ()) LogPrint (eLogError, "API: Router persistence failed");
			StopLogging ();
			servicesAdmitted = false;
			return false;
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
			StopLogging ();
			servicesAdmitted = false;
			return false;
		}
		LogPrint (eLogInfo, "API: Starting Tunnels");
		i2p::tunnel::tunnels.Start ();
		LogPrint (eLogInfo, "API: Starting Router context");
		i2p::context.Start ();
		return true;
	}
	catch (...)
	{
		// All Stop methods accept partial startup. Roll back admitted work
		// before returning control to a host that may release crypto.
		StopI2P ();
		throw;
	}

	void StopI2P ()
	{
		if (!servicesAdmitted) return;
		LogPrint (eLogInfo, "API: Shutting down");
		LogPrint (eLogInfo, "API: Stopping Router context");
		i2p::context.Stop ();
		LogPrint (eLogInfo, "API: Stopping Tunnels");
		i2p::tunnel::tunnels.Stop ();
		LogPrint (eLogInfo, "API: Stopping Transports");
		i2p::transport::transports.Stop ();
		LogPrint (eLogInfo, "API: Stopping NetDB");
		i2p::data::netdb.Stop ();
		const bool persisted = i2p::context.DrainPersistence ();
		StopLogging ();
		if (!persisted) throw std::runtime_error ("API: router persistence failed");
		servicesAdmitted = false;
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
