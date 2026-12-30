/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: routerinfo fixture generator.
 *
 * Creates a signed RouterInfo for the native tool smoke test using the
 * production LocalRouterInfo serializer. Its documentation-range
 * endpoints and signing identity are test-only. Additional profiles
 * exercise signed publication flags, address filtering and rejection
 * of a damaged signature on an otherwise intact descriptor.
 */

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>

#include <boost/asio/ip/address.hpp>

#include "Crypto.h"
#include "Identity.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "../common/crypto.hpp"

int main (int argc, char * argv[])
{
	const std::string_view profile = argc == 3 ? argv[2] : "published";
	if ((argc != 2 && argc != 3) || (profile != "published" && profile != "hidden" && profile != "unreachable"
		&& profile != "mesh" && profile != "private" && profile != "unpublished" && profile != "bad-signature"))
	{
		std::cerr << "usage: routerinfo-fixture output-path [profile]" << std::endl;
		return 2;
	}

	i2p::tools::CryptoGuard cryptoGuard;
	if (!cryptoGuard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	if (!keys.GetPublic ())
	{
		std::cerr << "routerinfo-fixture: cannot create signing identity" << std::endl;
		return 1;
	}

	i2p::data::LocalRouterInfo router;
	router.SetRouterIdentity (keys.GetPublic ());
	router.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
	router.SetProperty ("router.version", "2.50.0");
	router.SetProperty ("caps", profile == "hidden" ? "OH" : profile == "unreachable" ? "OU" : "O");

	const std::array<uint8_t, 32> staticKey = { 0x11 };
	const std::array<uint8_t, 16> iv = { 0x22 };
	const std::array<uint8_t, 32> introKey = { 0x33 };
	using boost::asio::ip::make_address;
	if (profile == "mesh")
	{
		router.AddNTCP2Address (staticKey.data (), iv.data (), make_address ("200::1"), 12349);
		router.AddSSU2Address (staticKey.data (), introKey.data (), make_address ("300::1"), 12350);
	}
	else if (profile == "private")
	{
		router.AddNTCP2Address (staticKey.data (), iv.data (), make_address ("10.0.0.1"), 12345);
		router.AddSSU2Address (staticKey.data (), introKey.data (), make_address ("fd00::1"), 12348);
	}
	else if (profile == "unpublished")
	{
		constexpr uint8_t families = i2p::data::RouterInfo::eV4 | i2p::data::RouterInfo::eV6;
		router.AddNTCP2Address (staticKey.data (), iv.data (), 0, families);
		router.AddSSU2Address (staticKey.data (), introKey.data (), 0, families);
	}
	else
	{
		// Keep the same concrete endpoints for H, U and the positive control.
		router.AddNTCP2Address (staticKey.data (), iv.data (), make_address ("192.0.2.10"), 12345);
		router.AddSSU2Address (staticKey.data (), introKey.data (), make_address ("198.51.100.20"), 12346);
		router.AddNTCP2Address (staticKey.data (), iv.data (), make_address ("2001:db8::10"), 12347);
		router.AddSSU2Address (staticKey.data (), introKey.data (), make_address ("2001:db8::20"), 12348);
	}
	if (!router.CreateBuffer (keys))
	{
		std::cerr << "routerinfo-fixture: cannot create public RouterInfo" << std::endl;
		return 1;
	}
	if (profile == "bad-signature")
	{
		// Keep the signed body parseable so this case cannot pass on
		// a length or syntax error when verification is disabled.
		auto copy = router.CopyBuffer ();
		if (!copy || !copy->GetBufferLen ()) return 1;
		(*copy)[copy->GetBufferLen () - 1] ^= 1;
		return i2p::data::RouterInfo::SaveToFile (argv[1], copy) ? 0 : 1;
	}
	if (!router.SaveToFile (argv[1]))
	{
		std::cerr << "routerinfo-fixture: cannot write public RouterInfo" << std::endl;
		return 1;
	}
	return 0;
}
