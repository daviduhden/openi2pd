/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only verifier of Java-generated ECDSA SU3 files.
 */
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "FS.h"
#include "Reseed.h"

namespace
{
	using namespace i2p::data;

	// Use the worker's actual extraction entry point in process.
	// Only the test consumes the marker. Never publish it to netDb.
	struct Observe final : ReseedVerifier
	{
		unsigned calls = 0;
		std::string publicKey;
		std::optional<ReseedBatch> extracted;

		std::optional<ReseedBatch> Extract (std::string_view signer, std::span<const uint8_t> key,
			std::string_view body, std::span<const uint8_t> signature, bool fresh,
			const std::stop_token & token) override
		{
			++calls;
			if (token.stop_requested () || !fresh || signer != "fixture.invalid" || key.empty ()) return {};
			publicKey.assign (reinterpret_cast<const char *> (key.data ()), key.size ());
			std::string document (body);
			document.append (reinterpret_cast<const char *> (signature.data ()), signature.size ());
			extracted = Reseeder::ExtractSigned (std::string (signer), publicKey, std::move (document), fresh);
			if (!extracted) return {};
			return ReseedBatch {};
		}
	};

	std::string Load (const char * name)
	{
		std::ifstream input (name, std::ios::binary | std::ios::ate);
		const std::streamoff length = input.tellg ();
		if (length <= 0 || length > 8192 || !input.seekg (0)) return {};
		std::string bytes (static_cast<size_t> (length), '\0');
		if (!input.read (bytes.data (), static_cast<std::streamsize> (length))) return {};
		return bytes;
	}

	bool Check (uint8_t code)
	{
		const auto root = std::filesystem::current_path ();
		i2p::fs::SetCertsDir ((root / "certificates").string ());
		auto observer = std::make_shared<Observe> ();
		Reseeder reader (observer);
		if (reader.LoadCertificates () != 1) return false;
		const auto bytes = Load ("signed.su3");
		constexpr std::array<size_t, 3> sizes { 64, 96, 132 };
		if (bytes.size () < 1024 || bytes[8] || static_cast<uint8_t> (bytes[9]) != code
			|| bytes[10] || static_cast<uint8_t> (bytes[11]) != sizes[code - 1]) return false;
		std::puts ("SU3 native trust and extraction");
		const auto result = reader.ImportLocal (ReseedSource::Document, bytes, {});
		if (!result.error.empty () || result.imported || observer->calls != 1 || !observer->extracted
			|| *observer->extracted != ReseedBatch { std::vector<uint8_t> (1024, code) }) return false;

		// Authentication must stop both mutations before even one
		// extraction call. Test the second verifier independently.
		for (const auto * name : { "content.su3", "signature.su3" })
		{
			std::puts (name);
			const auto altered = Load (name);
			if (altered.size () != bytes.size () || altered == bytes
				|| reader.ImportLocal (ReseedSource::Document, altered, {}).error != "signature"
				|| observer->calls != 1
				|| Reseeder::ExtractSigned ("fixture.invalid", observer->publicKey, altered, true)) return false;
		}
		std::puts ("SU3 native signature extent");
		for (const auto & malformed : { bytes.substr (0, bytes.size () - 1), bytes + '\0' })
			if (reader.ImportLocal (ReseedSource::Document, malformed, {}).error != "protocol"
				|| observer->calls != 1) return false;

		// A second valid certificate has the same CN on a different
		// curve. A successful reload rules out an empty trust store.
		std::puts ("SU3 native wrong curve");
		i2p::fs::SetCertsDir ((root / "other").string ());
		return reader.LoadCertificates () == 1
			&& reader.ImportLocal (ReseedSource::Document, bytes, {}).error == "signature"
			&& observer->calls == 1;
	}
}

int main (int argc, char ** argv)
{
	if (argc != 2 || std::string_view (argv[1]).size () != 1 || argv[1][0] < '1' || argv[1][0] > '3') return 2;
	if (!Check (static_cast<uint8_t> (argv[1][0] - '0')))
	{
		std::fputs ("Java SU3 differential failed\n", stderr);
		return 1;
	}
	return 0;
}
