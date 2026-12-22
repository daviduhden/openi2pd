/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32NetState.
 *
 * Subscribes to INetworkListManagerEvents through COM and drives the
 * transport online state from connectivity and internet-capability
 * changes. It performs one initial connectivity probe and releases the
 * connection point and COM objects when unsubscribing.
 *
 */

#include "Win32NetState.h"
#include <windows.h>
#include <exception>
#include <mutex>
#include <utility>
#include "Log.h"

namespace
{
	std::mutex g_Mutex;
	bool g_ComInitialized = false;
	DWORD g_ComThreadId = 0;
	bool g_Subscribed = false;

	IUnknown * pUnknown = nullptr;
	INetworkListManager * pNetworkListManager = nullptr;
	IConnectionPointContainer * pCPContainer = nullptr;
	IConnectionPoint * pConnectPoint = nullptr;
	CNetworkListManagerEvent * pNetEvent = nullptr;
	DWORD Cookie = 0;

	/*
	 * Release every owned COM pointer exactly once. Each global is
	 * cleared before its Release(), and the sink is unadvised before its
	 * own reference is dropped. Caller holds g_Mutex.
	 */
	void ReleaseComObjectsLocked ()
	{
		if (pConnectPoint)
		{
			if (Cookie != 0)
			{
				HRESULT Result = pConnectPoint->Unadvise (Cookie);
				if (FAILED (Result))
					LogPrint (eLogError, "NetState: Unable to unsubscribe from NetworkListManagerEvent messages");
			}
			auto * connectPoint = std::exchange (pConnectPoint, nullptr);
			connectPoint->Release ();
		}
		Cookie = 0;

		auto * sink = std::exchange (pNetEvent, nullptr);
		if (sink) sink->Release ();

		auto * container = std::exchange (pCPContainer, nullptr);
		if (container) container->Release ();

		auto * manager = std::exchange (pNetworkListManager, nullptr);
		if (manager) manager->Release ();

		auto * unknown = std::exchange (pUnknown, nullptr);
		if (unknown) unknown->Release ();

		g_Subscribed = false;
	}

	/*
	 * Roll back a failed subscription attempt and balance the COM
	 * initialization acquired by this attempt. Caller holds g_Mutex and
	 * runs on the initializing thread.
	 */
	void RollbackSubscriptionLocked ()
	{
		ReleaseComObjectsLocked ();
		if (g_ComInitialized)
		{
			CoUninitialize ();
			g_ComInitialized = false;
			g_ComThreadId = 0;
		}
	}
}

void SubscribeToEvents ()
{
	LogPrint (eLogInfo, "NetState: Trying to subscribe to NetworkListManagerEvents");
	std::lock_guard<std::mutex> lock (g_Mutex);
	if (g_Subscribed || g_ComInitialized)
	{
		LogPrint (eLogWarning, "NetState: NetworkListManager subscription is already active");
		return;
	}

	HRESULT Result = CoInitialize (NULL);
	if (FAILED (Result))
	{
		LogPrint (eLogError, "NetState: Unable to initialize COM");
		return;
	}
	g_ComInitialized = true;
	g_ComThreadId = GetCurrentThreadId ();

	try
	{
		Result = CoCreateInstance (
			CLSID_NetworkListManager, NULL, CLSCTX_ALL, IID_IUnknown, reinterpret_cast<void **> (&pUnknown));
		if (FAILED (Result))
		{
			LogPrint (eLogError, "NetState: Unable to create INetworkListManager interface");
			RollbackSubscriptionLocked ();
			return;
		}

		Result = pUnknown->QueryInterface (
			IID_INetworkListManager, reinterpret_cast<void **> (&pNetworkListManager));
		if (FAILED (Result))
		{
			LogPrint (eLogError, "NetState: Unable to query INetworkListManager interface");
			RollbackSubscriptionLocked ();
			return;
		}

		VARIANT_BOOL IsConnect = VARIANT_FALSE;
#if defined(_MSC_VER)
		Result = pNetworkListManager->get_IsConnectedToInternet (&IsConnect);
#else
		Result = pNetworkListManager->IsConnectedToInternet (&IsConnect);
#endif
		if (SUCCEEDED (Result))
		{
			const bool online = IsInternetConnectedFlag (IsConnect);
			i2p::transport::transports.SetOnline (online);
			LogPrint (eLogInfo, "NetState: Current state: ", online ? "connected" : "disconnected");
		}
		else
			LogPrint (eLogError, "NetState: Unable to query current connectivity state");

		Result = pNetworkListManager->QueryInterface (
			IID_IConnectionPointContainer, reinterpret_cast<void **> (&pCPContainer));
		if (FAILED (Result))
		{
			LogPrint (eLogError, "NetState: Unable to query NetworkListManager interface");
			RollbackSubscriptionLocked ();
			return;
		}

		Result = pCPContainer->FindConnectionPoint (IID_INetworkListManagerEvents, &pConnectPoint);
		if (FAILED (Result))
		{
			LogPrint (eLogError, "NetState: Unable to find interface connection point");
			RollbackSubscriptionLocked ();
			return;
		}

		pNetEvent = new CNetworkListManagerEvent;
		Cookie = 0;
		Result = pConnectPoint->Advise (static_cast<IUnknown *> (pNetEvent), &Cookie);
		if (FAILED (Result))
		{
			Cookie = 0;
			LogPrint (eLogError, "NetState: Unable to subscribe to NetworkListManagerEvent messages");
			RollbackSubscriptionLocked ();
			return;
		}

		g_Subscribed = true;
		LogPrint (eLogInfo, "NetState: Successfully subscribed to NetworkListManagerEvent messages");
	}
	catch (const std::exception & ex)
	{
		LogPrint (eLogError, "NetState: Received exception while subscribing: ", ex.what ());
		RollbackSubscriptionLocked ();
	}
	catch (...)
	{
		LogPrint (eLogError, "NetState: Received unknown exception while subscribing");
		RollbackSubscriptionLocked ();
	}
}

void UnSubscribeFromEvents ()
{
	LogPrint (eLogInfo, "NetState: Unsubscribing from NetworkListManagerEvents");
	std::lock_guard<std::mutex> lock (g_Mutex);
	try
	{
		if (!g_ComInitialized && !g_Subscribed && !pConnectPoint && !pNetEvent
			&& !pCPContainer && !pNetworkListManager && !pUnknown)
			return;

		if (g_ComInitialized && GetCurrentThreadId () != g_ComThreadId)
		{
			LogPrint (eLogError, "NetState: COM cleanup requires the subscribing thread");
			return;
		}

		ReleaseComObjectsLocked ();
		if (g_ComInitialized)
		{
			CoUninitialize ();
			g_ComInitialized = false;
			g_ComThreadId = 0;
		}
	}
	catch (const std::exception & ex)
	{
		LogPrint (eLogError, "NetState: Received exception: ", ex.what ());
	}
	catch (...)
	{
		LogPrint (eLogError, "NetState: Received unknown exception while unsubscribing");
	}
}
