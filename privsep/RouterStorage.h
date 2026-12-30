/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: fixed-name isolated router persistence transport.
 */
#ifndef I2PD_PRIVSEP_ROUTER_STORAGE_H
#define I2PD_PRIVSEP_ROUTER_STORAGE_H
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include "../libi2pd/PersistentStorage.h"
namespace i2p::privsep
{
/// Owns the worker and validated directory capability for fixed router
/// files. Calls are serialized. A lost response makes a write's outcome
/// ambiguous and leaves a read unresolved; the client may restart a
/// worker for a later call but never replays that request. OpenBSD
/// cannot respawn this worker after runtime pledge and fails closed.
/// Scope: exactly the four fixed names (`router.keys`, `router.info`,
/// `ntcp2.keys`, `ssu2.keys`). A request carries no path field, so the
/// worker cannot be redirected; netDb RouterInfo files, peer profiles,
/// destination keys, the address book and the configuration stay with
/// their own writers. This class is not thread-safe for its own
/// lifetime management: Start, Write and Stop serialize on one internal
/// mutex, but the object must not be destroyed while another thread is
/// inside a call. Stop (also run by the destructor) closes the retained
/// root and the channel.
class RouterStorageClient
{
public:
	RouterStorageClient ();
	~RouterStorageClient ();
	/// Open and validate the administrator-selected root and configure a
	/// worker.
	/// The root is resolved to an absolute, non-symlink directory that
	/// must be owned by the worker uid and free of group/world write
	/// permission; a core without a configured worker identity is refused
	/// instead of falling back to an unseparated writer.
	/// Failed initial configuration releases the acquired root, including
	/// on unwind. Automatic backoff preserves the bound directory.
	/// @param root Administrator-selected storage root; it must be an
	///             absolute, non-symlink directory owned by the worker uid.
	/// @param error Receives a non-secret failure description; cleared on
	/// entry.
	/// @return true only when the worker accepted its configuration.
	bool Start (const std::filesystem::path & root, std::string & error);
	/// Atomically replace one of the fixed router files with 1..32768
	/// bytes.
	/// @return true on worker confirmation; false may include a lost reply
	/// after the filesystem change, so the caller must not assume
	/// rollback.
	bool Write (i2p::data::RouterPersistentFile file, std::span<const uint8_t> bytes);
	/// Read one fixed router file through the worker.
	/// An empty output queries the complete length without transferring
	/// bytes. Returns the complete length, zero for an absent leaf, or
	/// nullopt for a failed, rejected or ambiguous operation; output is
	/// scrubbed on every failure and absent result. A lost or malformed
	/// reply retires the channel and is never replayed.
	/// @return exact length, zero for absence, or nullopt on failure.
	std::optional<size_t> Read (i2p::data::RouterPersistentFile file, std::span<uint8_t> output);
	/// Close the retained root capability and stop or detach the worker.
	void Stop ();
	/// Diagnostic snapshot under the lifecycle mutex. May wait for an
	/// operation. Returns -1 if no child is owned. A positive value
	/// neither reserves the PID nor establishes channel readiness.
	long WorkerPid () const;

private:
	struct Impl;
	std::unique_ptr<Impl> m_Impl;
};
/// Serve fixed-name reads and writes until shutdown or failure. FreeBSD
/// requires the inherited directory at fd 4 and enters Capsicum before
/// reading the first frame. The channel cannot supply another root.
int RunRouterStorageWorker (int fd, int inheritedRoot = -1);
}
#endif
