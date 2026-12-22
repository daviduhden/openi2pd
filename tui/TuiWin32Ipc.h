/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiWin32Ipc.
 *
 * Derives the Windows named-pipe path shared by the daemon and i2pd-tui
 * from the configured local endpoint. The endpoint is normalised and
 * hashed with FNV-1a into \\.\pipe\openi2pd-tui-&lt;16 hex digits&gt;,
 * so path spelling cannot change the pipe and arbitrary pipe names
 * cannot be selected.
 */

#ifndef TUI_WIN32_IPC_H__
#define TUI_WIN32_IPC_H__

#include <string>
#include <string_view>

namespace i2p
{
namespace tui
{
	/*
	 * Map a configured local endpoint to a stable Windows named-pipe path.
	 *
	 * The daemon and i2pd-tui are separate processes and do not share a
	 * runtime object, so both derive the pipe from the same configured
	 * value: `tui.socket` when set, otherwise
	 * &lt;datadir&gt;/i2pd-tui.sock.
	 * The derivation is deliberately one-way:
	 *
	 *   - separators are normalised to `\` and ASCII is folded to
	 *     lower case so equivalent path spellings yield the same pipe;
	 *   - the normalised bytes are hashed with 64-bit FNV-1a;
	 *   - the result is `\\.\pipe\openi2pd-tui-&lt;16 lowercase hex
	 *     digits&gt;`.
	 * No endpoint byte becomes part of the pipe name, which avoids invalid
	 * pipe characters and keeps the name bounded. A full `\\.\pipe\...`
	 * value is still hashed, never opened verbatim; callers cannot select
	 * an arbitrary existing pipe by choosing `--socket`.
	 */
	std::wstring MakeWin32PipeName (std::string_view endpoint);

	/*
	 * Decide whether a connected named-pipe server's token is trusted.
	 *
	 * The client must authorize the server, not the local process. A
	 * same-user server, LocalSystem, or a server token in the built-in
	 * Administrators group is accepted; the local user's own group
	 * membership never authorizes a different server identity.
	 *
	 * @param sameUser server and client user SIDs are equal.
	 * @param localSystem server token is LocalSystem.
	 * @param serverAdministrator server token is a member of
	 * Administrators.
	 */
	constexpr bool Win32PipeServerAuthorized (bool sameUser, bool localSystem, bool serverAdministrator)
	{
		return sameUser || localSystem || serverAdministrator;
	}

	/*
	 * Normalised UTF-8 form used by MakeWin32PipeName
	 * (diagnostics/tests). */
	std::string NormalizeWin32Endpoint (std::string_view endpoint);
}
}

#endif // TUI_WIN32_IPC_H__
