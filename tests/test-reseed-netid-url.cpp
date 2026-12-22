/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: reseed netid URL composition regression.
 *
 * Proposal 147 appends the router network ID to a reseed URL. A `netid`
 * parameter is matched as a complete query parameter (never as a raw
 * substring), the fragment is stripped and the composition is
 * idempotent. Compile-free logic only: no socket, no thread.
 *
 */

#include <cassert>
#include <string>

#include "Reseed.h"

int main ()
{
	using i2p::data::AppendReseedNetId;

	// No query: the parameter opens the query.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3", 2)
		== "https://example.invalid/i2pseeds.su3?netid=2");

	// Existing query: the parameter is appended.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=1", 2)
		== "https://example.invalid/i2pseeds.su3?x=1&netid=2");

	// A real netid parameter is never duplicated.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?netid=7", 2)
		== "https://example.invalid/i2pseeds.su3?netid=7");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=1&netid=7", 2)
		== "https://example.invalid/i2pseeds.su3?x=1&netid=7");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?netid", 2)
		== "https://example.invalid/i2pseeds.su3?netid");

	// A spoofed match in another parameter name or value is not a netid.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?xnetid=9", 2)
		== "https://example.invalid/i2pseeds.su3?xnetid=9&netid=2");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=netid=9", 2)
		== "https://example.invalid/i2pseeds.su3?x=netid=9&netid=2");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?xnetid=9&y=2", 2)
		== "https://example.invalid/i2pseeds.su3?xnetid=9&y=2&netid=2");

	// The fragment is never sent to the server and must not swallow the
	// parameter.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3#fragment", 2)
		== "https://example.invalid/i2pseeds.su3?netid=2");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=1#fragment", 2)
		== "https://example.invalid/i2pseeds.su3?x=1&netid=2");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3#fragment?netid=9", 2)
		== "https://example.invalid/i2pseeds.su3?netid=2");

	// A trailing separator is reused instead of producing "?&".
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?", 2)
		== "https://example.invalid/i2pseeds.su3?netid=2");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=1&", 2)
		== "https://example.invalid/i2pseeds.su3?x=1&netid=2");

	// Idempotent: a second pass cannot append a duplicate parameter.
	for (const char * url : { "https://example.invalid/i2pseeds.su3", "https://example.invalid/i2pseeds.su3?x=1",
			 "https://example.invalid/i2pseeds.su3#f", "https://example.invalid/i2pseeds.su3?x=netid=9" })
	{
		const auto once = AppendReseedNetId (url, 2);
		assert (AppendReseedNetId (once, 2) == once);
		assert (once.find ("netid=2") != std::string::npos);
	}

	// Network IDs other than the default keep their own value.
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3", 0)
		== "https://example.invalid/i2pseeds.su3?netid=0");
	assert (AppendReseedNetId ("https://example.invalid/i2pseeds.su3", 42)
		== "https://example.invalid/i2pseeds.su3?netid=42");

	// Redirect targets are resolved against the current reseed URL;
	// credentials, fragments and non-http(s) schemes never propagate.
	using i2p::data::ResolveReseedRedirect;
	bool https = false;
	const char * base = "https://reseed.example.invalid/dir/i2pseeds.su3?netid=2";
	assert (ResolveReseedRedirect (base, "https://other.invalid/x", https) == "https://other.invalid/x" && https);
	assert (ResolveReseedRedirect (base, "HTTPS://other.invalid", https) == "https://other.invalid/" && https);
	assert (ResolveReseedRedirect (base, "//other.invalid/x", https) == "https://other.invalid/x" && https);
	assert (ResolveReseedRedirect (base, "/next.su3", https) == "https://reseed.example.invalid/next.su3" && https);
	assert (ResolveReseedRedirect (base, "next.su3", https)
		== "https://reseed.example.invalid/dir/next.su3" && https);
	assert (ResolveReseedRedirect (base, "?x=1", https)
		== "https://reseed.example.invalid/dir/i2pseeds.su3?x=1"
		&& https);
	assert (ResolveReseedRedirect (base, "https://other.invalid/x#frag", https) == "https://other.invalid/x");
	assert (ResolveReseedRedirect (base, "HTTP://mesh.invalid/x", https) == "http://mesh.invalid/x" && !https);
	https = true;
	assert (ResolveReseedRedirect ("http://mesh.invalid/base/", "/next", https) == "http://mesh.invalid/next" && !https);
	assert (ResolveReseedRedirect (base, "https://user:pass@other.invalid/x", https).empty ());
	assert (ResolveReseedRedirect (base, "ftp://other.invalid/x", https).empty ());
	assert (ResolveReseedRedirect (base, "https://other.invalid/a b", https).empty ());
	assert (ResolveReseedRedirect (base, "#only-fragment", https).empty ());
	// Configured user information is never carried into a redirect target.
	assert (ResolveReseedRedirect ("https://user:pass@reseed.invalid/dir/", "next", https)
		== "https://reseed.invalid/dir/next");

	return 0;
}
