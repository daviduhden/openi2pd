/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Windows service dispatcher and lifecycle owner.
 */

#ifndef WIN_32_SERVICE_H__
#define WIN_32_SERVICE_H__

#include <atomic>
#include <memory>
#include <string>
#include <windows.h>
#include "ServiceControl.h"

#define SERVICE_NAME "i2pdService"

/// ServiceMain owns router startup, status transitions and final drain.
/// The SCM control callback has no access to mutable service status. A
/// callback holds a lifetime reference until it returns, even if the
/// dispatcher has already observed SERVICE_STOPPED on the other thread.
class I2PService
{
public:
	explicit I2PService (const char * name, BOOL canStop = TRUE, BOOL canShutdown = TRUE,
		BOOL canPauseContinue = FALSE);
	virtual ~I2PService ();

	I2PService (const I2PService &) = delete;
	I2PService & operator= (const I2PService &) = delete;

	/// Window station visibility is a startup hint only.
	static BOOL isService ();
	/// Block for one dispatcher lifetime. Success requires successful
	/// daemon startup, persistence and shutdown.
	static BOOL Run (const std::shared_ptr<I2PService> & service);
	void Stop () noexcept;

protected:
	virtual void OnStart (DWORD argc, PSTR * argv);
	virtual void OnStop ();
	virtual void OnPause ();
	virtual void OnContinue ();
	virtual void OnShutdown ();

private:
	using Control = i2p::win32::ServiceControl;
	static void WINAPI ServiceMain (DWORD argc, LPSTR * argv);
	static void WINAPI ServiceCtrlHandler (DWORD control);
	void Post (Control::Request request) noexcept;
	void Start (DWORD argc, PSTR * argv) noexcept;
	DWORD Monitor ();
	DWORD SetServiceStatus (DWORD state, DWORD error = NO_ERROR, DWORD waitHint = 0) noexcept;

	std::string m_Name;
	DWORD m_Accepted = 0;
	SERVICE_STATUS m_Status {};
	SERVICE_STATUS_HANDLE m_StatusHandle = nullptr;
	std::atomic<DWORD> m_Result { ERROR_SERVICE_NOT_ACTIVE };
	Control m_Control;
	HANDLE m_Changed = nullptr;
};

#endif // WIN_32_SERVICE_H__
