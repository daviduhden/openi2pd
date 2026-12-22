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
 * GUI/message-loop thread); they only publish the transport online flag
 * and never touch router sessions, sockets or configuration.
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

	/*
	 * Standard COM identity: only IUnknown and
	 * INetworkListManagerEvents (with AddRef). A null output pointer is
	 * rejected before any other access, and failed queries clear it.
	 */
	HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void ** ppvObject)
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
	ULONG STDMETHODCALLTYPE AddRef () { return (ULONG)InterlockedIncrement (&m_ref); }

	ULONG STDMETHODCALLTYPE Release ()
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
	 * Called on the subscribing thread; it performs no blocking or router
	 * work.
	 * @param newConnectivity NLM_CONNECTIVITY bit set for the current
	 * state.
	 * @return S_OK always; the SCM/COM layer has no failure path to
	 * report.
	 */
	virtual HRESULT STDMETHODCALLTYPE ConnectivityChanged (NLM_CONNECTIVITY newConnectivity)
	{
		const int flags = static_cast<int> (newConnectivity);
		const bool hasIPv4 = (flags & static_cast<int> (NLM_CONNECTIVITY_IPV4_INTERNET)) != 0;
		const bool hasIPv6 = (flags & static_cast<int> (NLM_CONNECTIVITY_IPV6_INTERNET)) != 0;

		if (hasIPv4)
		{
			i2p::transport::transports.SetOnline (true);
			LogPrint (eLogInfo, "NetState: connected to internet with IPv4 capability");
		}

		if (hasIPv6)
		{
			i2p::transport::transports.SetOnline (true);
			LogPrint (eLogInfo, "NetState: connected to internet with IPv6 capability");
		}

		if (!IsNetworkConnectivityOnline (newConnectivity))
		{
			i2p::transport::transports.SetOnline (false);
			if (newConnectivity == NLM_CONNECTIVITY_DISCONNECTED)
				LogPrint (eLogInfo, "NetState: disconnected from network");
			else
				LogPrint (eLogInfo, "NetState: connected without internet access");
		}

		return S_OK;
	}

private:
	LONG m_ref;
};

/*
 * Create the Network List Manager COM object, apply its current
 * connectivity state to the transports, and advise the connectivity
 * sink.
 *
 * Initializes COM on the calling thread (STA). If CoInitialize() fails
 * the subscription is not attempted and the transport online state is
 * unchanged. A successful CoInitialize (S_OK or S_FALSE) is balanced
 * exactly once by UnSubscribeFromEvents(). The initial query maps
 * directly to SetOnline(): Internet connectivity marks transports
 * online and a disconnected or local-only result marks them offline.
 * A failed property query is logged and leaves the online state
 * unchanged while the subscription is still attempted. Any COM setup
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
