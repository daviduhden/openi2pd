/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32NetState.
 *
 * Declares the COM Network List Manager event sink that maps Windows
 * connectivity changes to the router's online or offline state. The
 * sink tracks IPv4 and IPv6 internet capability and releases itself
 * through reference counting.
 *
 */

#ifndef WIN_32_NETSTATE_H__
#define WIN_32_NETSTATE_H__

#include <netlistmgr.h>
#include <ocidl.h>
#include "Log.h"
#include "Transports.h"

/*
 * Map one Network List Manager connectivity bit set onto the router
 * online state. Only the IPv4 and IPv6 Internet capability bits count;
 * local-only or disconnected states are offline.
 * @param connectivity NLM_CONNECTIVITY flags reported by COM.
 * @return true when at least one Internet capability bit is present.
 */
inline bool IsNetworkConnectivityOnline (NLM_CONNECTIVITY connectivity) noexcept
{
	const int flags = static_cast<int> (connectivity);
	return ((flags & static_cast<int> (NLM_CONNECTIVITY_IPV4_INTERNET)) != 0)
		|| ((flags & static_cast<int> (NLM_CONNECTIVITY_IPV6_INTERNET)) != 0);
}

/*
 * Convert the initial VARIANT_BOOL Internet query result to a bool.
 * @param isConnected Value returned by IsConnectedToInternet.
 * @return true only for VARIANT_TRUE.
 */
inline bool IsInternetConnectedFlag (VARIANT_BOOL isConnected) noexcept
{
	return isConnected == VARIANT_TRUE;
}

/*
 * COM sink for Windows Network List Manager connectivity events.
 *
 * The object is created with a reference count of one, advised on the
 * `INetworkListManagerEvents` connection point and released by
 * UnSubscribeFromEvents(); Release() deletes the instance at zero, so
 * it must never live on the stack. Callbacks arrive on the COM
 * apartment of the thread that called SubscribeToEvents (the
 * GUI/message-loop thread). This thread also activates the sink after
 * Advise and retires it before Unadvise can deliver pending callbacks.
 *
 * Only ConnectivityChanged is implemented; cost/usage, proxy and
 * per-network changes are not observed. The sink tracks capability bits
 * rather than interface identity, so any IPv4 or IPv6 Internet
 * capability marks the router online, and the loss of both marks it
 * offline.
 */
class CNetworkListManagerEvent final : public INetworkListManagerEvents
{
public:
	CNetworkListManagerEvent ()
		: m_ref (1)
	{
	}
	~CNetworkListManagerEvent () { }

	/// Only the subscribing STA may change or observe this state.
	void SetActive (bool active) noexcept { m_Active = active; }
	bool ReceivedUpdate () const noexcept { return m_ReceivedUpdate; }

	/*
	 * Standard COM identity: only IUnknown and
	 * INetworkListManagerEvents (with AddRef). A null output pointer is
	 * rejected before any other access, and failed queries clear it.
	 */
	HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void ** ppvObject) noexcept override
	{
		if (!ppvObject) return E_POINTER;
		*ppvObject = nullptr;
		if (IsEqualIID (riid, IID_IUnknown))
		{
			*ppvObject = (IUnknown *)this;
		}
		else if (IsEqualIID (riid, IID_INetworkListManagerEvents))
		{
			*ppvObject = (INetworkListManagerEvents *)this;
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef ();
		return S_OK;
	}

	/*
	 * Instance-count management. Release() deletes the object at zero, so
	 * the count must be balanced exactly once by the subscriber.
	 */
	ULONG STDMETHODCALLTYPE AddRef () noexcept override { return (ULONG)InterlockedIncrement (&m_ref); }

	ULONG STDMETHODCALLTYPE Release () noexcept override
	{
		LONG Result = InterlockedDecrement (&m_ref);
		if (Result == 0) delete this;
		return (ULONG)Result;
	}

	/*
	 * Map one connectivity observation onto the transport online flag.
	 *
	 * IPv4 and/or IPv6 Internet capability means online; no Internet
	 * capability (including a plain disconnected state) means offline.
	 * Transport publication may allocate when it queues a peer test.
	 * @param newConnectivity NLM_CONNECTIVITY bit set for the current
	 * state.
	 * @return S_OK for an applied or retired update, E_FAIL on exception.
	 */
	HRESULT STDMETHODCALLTYPE ConnectivityChanged (NLM_CONNECTIVITY newConnectivity) noexcept override
	{
		if (!m_Active) return S_OK;
		try
		{
			const bool online = IsNetworkConnectivityOnline (newConnectivity);
			i2p::transport::transports.SetOnline (online);
			m_ReceivedUpdate = true;
			LogPrint (eLogInfo, "NetState: ", online ? "internet access available" : "no internet access");
			return S_OK;
		}
		catch (...)
		{
			LogPrint (eLogError, "NetState: could not publish connectivity");
			return E_FAIL;
		}
	}

private:
	LONG m_ref;
	bool m_Active = false;
	bool m_ReceivedUpdate = false;
};

/*
 * Create the Network List Manager COM object, advise its connectivity
 * sink and then query the current connectivity.
 *
 * Initializes COM on the calling thread (STA). If CoInitialize() fails
 * the subscription is not attempted and the transport online state is
 * unchanged. A successful CoInitialize (S_OK or S_FALSE) is balanced
 * exactly once on rollback or in UnSubscribeFromEvents(). An event
 * delivered during the initial property query supersedes its snapshot.
 * A failed query is logged and the subscription stays active. Any COM setup
 * failure logs an error, rolls back the partial subscription and its
 * COM initialization, and leaves the online state unchanged. A repeated
 * call while a subscription or COM initialization is active is refused
 * with a warning. There is no automatic retry. Must be called from the
 * thread that runs the message loop, and never in service mode.
 */
void SubscribeToEvents ();
/*
 * Unadvise the connectivity sink, release every COM object, reset the
 * file-scope handles, and balance the successful CoInitialize().
 *
 * The function is idempotent: each pointer is cleared before its
 * Release(), Cookie is reset, and CoUninitialize() runs only when this
 * module initialized COM. It must be called on the thread that called
 * SubscribeToEvents(); a call from another thread logs an error and
 * leaves the subscription intact so the owning thread can release it.
 * The sink is deleted by its final Release(), so no pointer remains
 * valid afterwards. It does not reset the transport online flag;
 * transports shutdown owns that state.
 */
void UnSubscribeFromEvents ();

#endif
