/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: b33address.
 *
 * Reads a base64 destination from stdin and prints its b33 address and
 * the current daily store hash. Only ED25519-SHA512 and RED25519-SHA512
 * destinations can be blinded; the input length is bounded.
 *
 */

#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <memory>
#include <openssl/crypto.h>
#include "Identity.h"
#include "LeaseSet.h"
#include "Modern.h"
#include "common/key.hpp"
#include "common/crypto.hpp"
#include "common/secret.hpp"

int main (int argc, char * argv[])
{
	constexpr const char * usage = "Usage: b33address [--secret-file <file>] < base64-destination";
	if (argc == 2 && (std::string_view (argv[1]) == "-h" || std::string_view (argv[1]) == "--help"))
	{
		std::cout << usage << std::endl;
		return 0;
	}
	std::string secretFile;
	for (int i = 1; i < argc; i++)
	{
		const std::string_view option (argv[i]);
		if (option == "--secret-file")
		{
			if (i + 1 >= argc)
			{
				std::cerr << usage << std::endl;
				return 1;
			}
			secretFile = argv[++i];
		}
		else if (option.starts_with ("--secret-file="))
		{
			secretFile.assign (option.substr (std::string_view ("--secret-file=").size ()));
			if (secretFile.empty ())
			{
				std::cerr << usage << std::endl;
				return 1;
			}
		}
		else
		{
			std::cerr << usage << std::endl;
			return 1;
		}
	}
	// Contract: the prompt goes to stderr so stdout carries only the two
	// data lines a pipeline can parse, and only the first line of stdin is
	// read (a pasted multi-address input uses the first destination, not
	// an error). Exit status is 0 for `--help` or a derived address, 1 for
	// a usage error, oversized input, non-printable byte, undecodable
	// base64 or a non-blindable key.
	//
	// base64 input, b33 and store key output, 11->11 only. Read one byte
	// at a time so the cap is enforced before allocation and an embedded
	// NUL can never silently truncate the value the way
	// getline()+string_view did.
	constexpr size_t MAX_BASE64_INPUT = 4096;
	std::cerr << "Waiting for base64 from stdin..." << std::endl;
	std::string base64;
	base64.reserve (MAX_BASE64_INPUT);
	bool tooLong = false;
	char ch = 0;
	while (std::cin.get (ch))
	{
		if (ch == '\n') break;
		if (base64.size () >= MAX_BASE64_INPUT)
		{
			tooLong = true;
			break;
		}
		base64.push_back (ch);
	}
	if (tooLong)
	{
		std::cerr << "Invalid base64 address (input too long)" << std::endl;
		return 1;
	}
	while (!base64.empty () && (base64.back () == '\r' || base64.back () == '\n')) base64.pop_back ();
	if (base64.empty ())
	{
		std::cerr << "Invalid base64 address" << std::endl;
		return 1;
	}
	for (unsigned char byte : base64)
	{
		if (byte < 0x20 || byte == 0x7f)
		{
			std::cerr << "Invalid base64 address" << std::endl;
			return 1;
		}
	}

	i2p::tools::CryptoGuard cryptoGuard;
	if (!cryptoGuard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}
	std::string secret;
	i2p::modern::ScopeExit wipeSecret (
		[&]
		{
			if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
			secret.clear ();
		});
	if (!secretFile.empty ())
	{
		auto loaded = i2p::tools::LoadLeaseSetSecretFile (secretFile, secret);
		if (!loaded)
		{
			std::cerr << loaded.error () << std::endl;
			return 1;
		}
	}
	auto ident = std::make_shared<i2p::data::IdentityEx> ();
	if (ident->FromBase64 (base64) && ident->IsValid () && ident->ToBase64 () == base64)
	{
		const auto sigType = ident->GetSigningKeyType ();
		if (!IsBlindableSigningKeyType (sigType))
		{
			std::cerr << "Invalid signature type " << SigTypeToName (sigType) << std::endl;
			return 1;
		}
		i2p::data::BlindedPublicKey blindedKey (ident, false, std::string_view (secret));
		if (!blindedKey.IsValid ())
		{
			// A blindable type with unusable key material: report the data
			// problem instead of mislabelling the signature type.
			std::cerr << "Invalid blinded public key" << std::endl;
			return 1;
		}
		std::cout << "b33 address: " << blindedKey.ToB33 () << ".b32.i2p" << std::endl;
		std::cout << "Today's store hash: " << blindedKey.GetStoreHash ().ToBase64 () << std::endl;
	}
	else
	{
		std::cerr << "Invalid base64 address" << std::endl;
		return 1;
	}

	return 0;
}
