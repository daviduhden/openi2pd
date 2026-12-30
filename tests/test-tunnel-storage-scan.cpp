/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: tunnel storage scan boundaries.
 */

#include <cassert>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include "TemporaryDirectory.h"
#include "daemon/TunnelStorageScan.h"

int main ()
{
	using namespace i2p::util;
	constexpr std::string_view enabled = "isolatedstorage=true";
	assert (RequestsIsolatedStorage (enabled));
	assert (RequestsIsolatedStorage ("[synthetic]\r\n\tIsolatedStorage : YeS \r\n"));
	assert (RequestsIsolatedStorage ("\visolatedStorage\f=\vTRUE\r\n"));
	assert (RequestsIsolatedStorage ("no=1\nisolatedstorage=0\nisolatedstorage=1"));
	assert (!RequestsIsolatedStorage ("# isolatedstorage=true\nother=isolatedstorage=1\n"));
	assert (!RequestsIsolatedStorage ("isolatedstorage=true-more"));
	assert (!RequestsIsolatedStorage ("isolatedstorage=1x\nisolatedstorage=No"));
	assert (!RequestsIsolatedStorage (std::string (MAX_TUNNEL_SCAN_BYTES + 1, '\n') + std::string (enabled)));
	std::string prefix (MAX_TUNNEL_SCAN_BYTES - enabled.size (), ' ');
	prefix += enabled;
	assert (RequestsIsolatedStorage (prefix));
	assert (!RequestsIsolatedStorage (prefix + "x"));
	assert (!RequestsIsolatedStorage ("isolatedstorage=true\n" + prefix));
	assert (!RequestsIsolatedStorage (std::string (enabled) + '\0' + "ignored"));

	const i2p::test::TemporaryDirectory temporary;
	const auto directory = temporary.Path ().string ();
	const auto input = directory + "/tunnels.conf";
	const auto fragments = directory + "/tunnels.d";
	const auto keyRejected = [] (const std::string & path)
	{
		try
		{
			(void)i2p::fs::ReadTunnelKeyInput (path);
			return false;
		}
		catch (const std::runtime_error &)
		{
			return true;
		}
	};
	const auto rejected = [&] (const std::string & path)
	{
		try
		{
			(void)i2p::fs::ReadTunnelConfigInputs (path, fragments);
			return false;
		}
		catch (const std::runtime_error &)
		{
			return true;
		}
	};
	assert (i2p::fs::ReadTunnelConfigInputs (input, fragments).files.empty ());
	const int file = ::open (input.c_str (), O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL, 0600);
	assert (file >= 0);
	assert (::write (file, enabled.data (), enabled.size ()) == static_cast<ssize_t> (enabled.size ()));
	assert (!::close (file));
	assert (RequestsIsolatedStorage (i2p::fs::ReadTunnelConfigInputs (input, fragments)));
	assert (rejected (input + '\0' + "suffix"));
	assert (rejected (input + "/tunnels.conf")); // ENOTDIR is not an absent optional source.
	assert (rejected (directory));
	assert (!::mkdir (fragments.c_str (), 0700));
	const auto dot = fragments + "/.conf";
	assert (!::symlink (input.c_str (), dot.c_str ()));
	assert (keyRejected (dot));
	// Match the exact suffix, including a leaf named ".conf". A link
	// selected by an administrator can point to the same regular file.
	auto snapshot = i2p::fs::ReadTunnelConfigInputs (input, fragments);
	assert (snapshot.files.size () == 2);
	assert (snapshot.remaining == i2p::fs::MAX_TUNNEL_CONFIG_BYTES - 2 * enabled.size ());
	assert (RequestsIsolatedStorage (snapshot));
	assert (!::unlink (input.c_str ()));
	assert (keyRejected (dot));
	assert (rejected (input)); // dangling fragment
	assert (RequestsIsolatedStorage (snapshot)); // original bytes survive removal
	assert (!::unlink (dot.c_str ()));
	assert (!::rmdir (fragments.c_str ()));
	// A preflight reader must never wait for the other end of a FIFO.
	assert (!::mkfifo (input.c_str (), 0600));
	assert (rejected (input));
	assert (keyRejected (input));
	assert (!::unlink (input.c_str ()));
	return 0;
}
