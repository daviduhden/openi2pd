/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test secure bytes.
 *
 * Exercises full-capacity wiping of SecureBytes and the secret
 * containers that embed it: destructor, clear, shrink/resize,
 * assignment, move, reallocation, swap, failure paths and the
 * Destination leaseSetSecret parser. The wipe observer receives only
 * the zeroed backing pointer and its complete capacity; no secret is
 * logged. No external network, provider setup or device is used.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "CryptoKey.h"
#include "Destination.h"
#include "Identity.h"
#include "SecureBytes.h"

namespace
{
void TestScopedByteCleanse ()
{
	using Guard = i2p::ScopedByteCleanse<32>;
	static_assert (!std::is_constructible_v<Guard, uint8_t *>);
	static_assert (!std::is_constructible_v<Guard, uint8_t (&)[31]>);
	static_assert (!std::is_move_constructible_v<Guard> && !std::is_copy_constructible_v<Guard>);
	static_assert (std::is_nothrow_destructible_v<Guard>);
	uint8_t storage[3][32] {};
	std::memset (storage, 0x7d, sizeof (storage));
	auto write = [&] (bool fail)
	{
		const i2p::ScopedByteCleanse guard (storage[1]);
		guard.Clear ();
		for (auto value : storage[1]) assert (!value);
		std::memset (storage[1], 0x4c, fail ? 8 : 32);
		if (fail) throw std::runtime_error ("synthetic partial write");
	};
	write (false);
	for (auto value : storage[1]) assert (!value);
	try
	{
		write (true);
		assert (false);
	}
	catch (const std::runtime_error &) {}
	for (auto value : storage[1]) assert (!value);
	for (auto value : storage[0]) assert (value == 0x7d);
	for (auto value : storage[2]) assert (value == 0x7d);
}

struct WipeRecord
{
	const uint8_t * data = nullptr;
	size_t length = 0;
	bool allZero = false;
};

constexpr size_t MAX_RECORDS = 128;
WipeRecord g_Wipes[MAX_RECORDS];
size_t g_WipeCount = 0;
bool g_WipeOverflow = false;

void RecordWipe (const uint8_t * data, size_t length) noexcept
{
	if (g_WipeCount >= MAX_RECORDS)
	{
		g_WipeOverflow = true;
		return;
	}
	bool zero = true;
	for (size_t i = 0; i < length; ++i)
		if (data[i] != 0)
		{
			zero = false;
			break;
		}
	g_Wipes[g_WipeCount++] = { data, length, zero };
}

class WipeRecorder
{
public:
	WipeRecorder ()
	{
		Reset ();
		i2p::SecureBytes::SetWipeObserverForTest (&RecordWipe);
	}
	~WipeRecorder () { i2p::SecureBytes::SetWipeObserverForTest (nullptr); }
	WipeRecorder (const WipeRecorder &) = delete;
	WipeRecorder & operator= (const WipeRecorder &) = delete;

	void Reset ()
	{
		g_WipeCount = 0;
		g_WipeOverflow = false;
	}
	size_t Count () const { return g_WipeCount; }
	bool Overflow () const { return g_WipeOverflow; }
	const WipeRecord & At (size_t index) const { return g_Wipes[index]; }
	bool HasFullWipe (size_t length, size_t * count = nullptr) const
	{
		size_t matches = 0;
		for (size_t i = 0; i < g_WipeCount; ++i)
			if (g_Wipes[i].length == length && g_Wipes[i].allZero) ++matches;
		if (count) *count = matches;
		return matches != 0;
	}
};

void SeedPadded (i2p::SecureBytes & bytes, size_t size, size_t capacity, uint8_t seed)
{
	assert (size <= capacity);
	bytes.clear ();
	bytes.shrink_to_fit ();
	bytes.reserve (capacity);
	bytes.resize (size);
	assert (bytes.size () == size && bytes.capacity () == capacity);
	for (size_t i = 0; i < capacity; ++i) bytes.data ()[i] = static_cast<uint8_t> (seed + i * 3);
}

void AssertWiped (const i2p::SecureBytes & bytes, size_t capacity)
{
	assert (bytes.empty ());
	assert (bytes.capacity () == capacity);
	if (capacity) assert (bytes.data () != nullptr);
	for (size_t i = 0; i < capacity; ++i) assert (bytes.data ()[i] == 0);
}

void TestBasics ()
{
	i2p::SecureBytes empty;
	assert (empty.empty () && empty.size () == 0 && empty.capacity () == 0);
	assert (empty.data () == nullptr && empty.begin () == empty.end ());
	assert (empty.view ().empty () && empty.as_string_view ().empty ());

	i2p::SecureBytes bytes (4);
	assert (bytes.size () == 4 && bytes.capacity () == 4);
	for (auto byte : bytes) assert (byte == 0);
	const uint8_t values[] = { 1, 2, 3, 4 };
	bytes.assign (values, values + 4);
	assert (bytes.size () == 4 && bytes[0] == 1 && bytes[3] == 4);
	bool threw = false;
	try
	{
		(void)bytes.at (4);
	}
	catch (const std::out_of_range &)
	{
		threw = true;
	}
	assert (threw);
	assert (bytes.at (2) == 3);

	const uint8_t extra[] = { 5, 6 };
	bytes.append (extra, sizeof (extra));
	assert (bytes.size () == 6 && bytes[4] == 5 && bytes[5] == 6);
	assert (bytes.equals (std::span<const uint8_t> (bytes.data (), bytes.size ())));

	const std::vector<uint8_t> asVector { 1, 2, 3, 4, 5, 6 };
	assert (bytes == asVector && asVector == bytes && !(bytes != asVector));

	i2p::SecureBytes copy (bytes);
	assert (copy == bytes && copy.data () != bytes.data ());
	copy[0] = 0x7F;
	assert (bytes[0] == 1);

	i2p::SecureBytes other;
	other.assign (3, 0xAB);
	assert (other.size () == 3 && other.capacity () == 3);
	other[0] = 1;
	other[2] = 3;
	bytes.swap (other);
	assert (bytes.size () == 3 && bytes[0] == 1 && bytes[2] == 3);
	assert (other.size () == 6 && other[0] == 1 && other[5] == 6);

	bytes.push_back (9);
	assert (bytes.size () == 4 && bytes[3] == 9);
	assert (bytes.as_string_view ().size () == 4);
}

void TestDestructorWipe ()
{
	i2p::SecureBytes bytes;
	SeedPadded (bytes, 12, 64, 0x21);
	WipeRecorder recorder;
	{
		i2p::SecureBytes scoped;
		SeedPadded (scoped, 12, 64, 0x31);
		recorder.Reset ();
	}
	assert (!recorder.Overflow ());
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 64 && recorder.At (0).allZero);
}

void TestClearWipe ()
{
	i2p::SecureBytes bytes;
	SeedPadded (bytes, 16, 64, 0x41);
	WipeRecorder recorder;
	recorder.Reset ();
	bytes.clear ();
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 64 && recorder.At (0).allZero);
	AssertWiped (bytes, 64);
	for (size_t i = 0; i < bytes.capacity (); ++i) assert (bytes.data ()[i] == 0);
}

void TestResizeWipe ()
{
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 48, 80, 0x51);
		std::array<uint8_t, 17> prefix { };
		std::memcpy (prefix.data (), bytes.data (), prefix.size ());
		const uint8_t * old = bytes.data ();
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.resize (17);
		assert (recorder.Count () == 1);
		assert (recorder.At (0).data == old && recorder.At (0).length == 80 && recorder.At (0).allZero);
		assert (bytes.size () == 17 && bytes.capacity () == 17);
		assert (std::memcmp (bytes.data (), prefix.data (), prefix.size ()) == 0);
	}
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 8, 8, 0x61);
		std::array<uint8_t, 8> prefix { };
		std::memcpy (prefix.data (), bytes.data (), prefix.size ());
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.resize (80);
		assert (recorder.Count () == 1);
		assert (recorder.At (0).length == 8 && recorder.At (0).allZero);
		assert (bytes.size () == 80 && bytes.capacity () == 80);
		assert (std::memcmp (bytes.data (), prefix.data (), prefix.size ()) == 0);
		for (size_t i = 8; i < 80; ++i) assert (bytes.data ()[i] == 0);
	}
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 9, 64, 0x71);
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.resize (0);
		assert (recorder.Count () == 1);
		assert (recorder.At (0).length == 64 && recorder.At (0).allZero);
		AssertWiped (bytes, 64);
	}
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 10, 50, 0x81);
		std::array<uint8_t, 10> prefix { };
		std::memcpy (prefix.data (), bytes.data (), prefix.size ());
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.shrink_to_fit ();
		assert (recorder.Count () == 1);
		assert (recorder.At (0).length == 50 && recorder.At (0).allZero);
		assert (bytes.size () == 10 && bytes.capacity () == 10);
		assert (std::memcmp (bytes.data (), prefix.data (), prefix.size ()) == 0);
	}
}

void TestAssignmentWipe ()
{
	i2p::SecureBytes source;
	SeedPadded (source, 9, 9, 0xA1);
	std::array<uint8_t, 9> expected { };
	std::memcpy (expected.data (), source.data (), expected.size ());

	i2p::SecureBytes target;
	SeedPadded (target, 5, 50, 0xB1);
	WipeRecorder recorder;
	recorder.Reset ();
	target = source;
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 50 && recorder.At (0).allZero);
	assert (target == source && target.capacity () == 9);
	assert (std::memcmp (target.data (), expected.data (), expected.size ()) == 0);

	recorder.Reset ();
	auto & alias = target;
	target = alias;
	assert (recorder.Count () == 0 && target == source);

	recorder.Reset ();
	const uint8_t replacement[] = { 7, 8 };
	target.assign (replacement, replacement + 2);
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 9 && recorder.At (0).allZero);
	assert (target.size () == 2 && target[0] == 7 && target[1] == 8);

	recorder.Reset ();
	target.assign (4, 0xEE);
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 2 && recorder.At (0).allZero);
	assert (target.size () == 4 && target[3] == 0xEE);
}

void TestMoveWipe ()
{
	{
		i2p::SecureBytes source;
		SeedPadded (source, 15, 44, 0xC1);
		std::array<uint8_t, 15> expected { };
		std::memcpy (expected.data (), source.data (), expected.size ());
		WipeRecorder recorder;
		recorder.Reset ();
		{
			i2p::SecureBytes moved (std::move (source));
			assert (recorder.Count () == 1);
			assert (recorder.At (0).length == 44 && recorder.At (0).allZero);
			assert (source.empty () && source.capacity () == 0 && source.data () == nullptr);
			assert (moved.size () == expected.size ());
			assert (std::memcmp (moved.data (), expected.data (), expected.size ()) == 0);
			recorder.Reset ();
		}
	}
	{
		i2p::SecureBytes source;
		SeedPadded (source, 12, 40, 0xD1);
		std::array<uint8_t, 12> expected { };
		std::memcpy (expected.data (), source.data (), expected.size ());
		i2p::SecureBytes target;
		SeedPadded (target, 7, 30, 0xE1);
		WipeRecorder recorder;
		recorder.Reset ();
		target = std::move (source);
		assert (recorder.Count () == 2);
		assert (recorder.At (0).length == 30 && recorder.At (0).allZero);
		assert (recorder.At (1).length == 40 && recorder.At (1).allZero);
		assert (source.empty () && source.capacity () == 0 && source.data () == nullptr);
		assert (target.size () == expected.size ());
		assert (std::memcmp (target.data (), expected.data (), expected.size ()) == 0);
	}
}

void TestReallocationWipe ()
{
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 8, 8, 0xF1);
		std::array<uint8_t, 8> expected { };
		std::memcpy (expected.data (), bytes.data (), expected.size ());
		const uint8_t tail[] = { 0x11, 0x22, 0x33, 0x44 };
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.append (tail, sizeof (tail));
		assert (recorder.Count () == 1);
		assert (recorder.At (0).length == 8 && recorder.At (0).allZero);
		assert (bytes.size () == 12);
		assert (std::memcmp (bytes.data (), expected.data (), expected.size ()) == 0);
		assert (std::memcmp (bytes.data () + 8, tail, sizeof (tail)) == 0);
	}
	{
		i2p::SecureBytes bytes;
		SeedPadded (bytes, 5, 8, 0x12);
		std::array<uint8_t, 5> expected { };
		std::memcpy (expected.data (), bytes.data (), expected.size ());
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.reserve (40);
		assert (recorder.Count () == 1);
		assert (recorder.At (0).length == 8 && recorder.At (0).allZero);
		assert (bytes.size () == 5 && bytes.capacity () == 40);
		assert (std::memcmp (bytes.data (), expected.data (), expected.size ()) == 0);
		for (size_t i = 5; i < 40; ++i) assert (bytes.data ()[i] == 0);
	}
	{
		i2p::SecureBytes bytes;
		bytes.reserve (32);
		bytes.resize (8);
		for (size_t i = 0; i < 8; ++i) bytes[i] = static_cast<uint8_t> (i);
		const uint8_t extra[] = { 100, 101 };
		WipeRecorder recorder;
		recorder.Reset ();
		bytes.append (extra, sizeof (extra));
		assert (recorder.Count () == 0);
		assert (bytes.size () == 10 && bytes[8] == 100 && bytes[9] == 101);
	}
}

void TestSwapAndFailurePaths ()
{
	i2p::SecureBytes first;
	SeedPadded (first, 4, 12, 0x23);
	i2p::SecureBytes second;
	SeedPadded (second, 6, 20, 0x34);
	std::array<uint8_t, 4> firstValue { };
	std::array<uint8_t, 6> secondValue { };
	std::memcpy (firstValue.data (), first.data (), firstValue.size ());
	std::memcpy (secondValue.data (), second.data (), secondValue.size ());
	WipeRecorder recorder;
	recorder.Reset ();
	first.swap (second);
	assert (recorder.Count () == 0);
	assert (first.size () == 6 && second.size () == 4);
	assert (std::memcmp (first.data (), secondValue.data (), secondValue.size ()) == 0);
	assert (std::memcmp (second.data (), firstValue.data (), firstValue.size ()) == 0);

	i2p::SecureBytes bytes;
	SeedPadded (bytes, 9, 16, 0x45);
	std::array<uint8_t, 9> expected { };
	std::memcpy (expected.data (), bytes.data (), expected.size ());

	auto assertUnchanged = [&] (const WipeRecorder & rec)
	{
		assert (rec.Count () == 0);
		assert (bytes.size () == 9 && bytes.capacity () == 16);
		assert (std::memcmp (bytes.data (), expected.data (), expected.size ()) == 0);
	};

	recorder.Reset ();
	bool threw = false;
	try
	{
		bytes.reserve (i2p::SecureBytes::MAX_CAPACITY + 1);
	}
	catch (const std::length_error & error)
	{
		assert (std::string_view (error.what ()).find ("SecureBytes") != std::string_view::npos);
		threw = true;
	}
	assert (threw);
	assertUnchanged (recorder);

	recorder.Reset ();
	threw = false;
	try
	{
		bytes.resize (i2p::SecureBytes::MAX_CAPACITY + 1);
	}
	catch (const std::length_error &)
	{
		threw = true;
	}
	assert (threw);
	assertUnchanged (recorder);

	recorder.Reset ();
	threw = false;
	try
	{
		bytes.append (bytes.data (), i2p::SecureBytes::MAX_CAPACITY);
	}
	catch (const std::length_error &)
	{
		threw = true;
	}
	assert (threw);
	assertUnchanged (recorder);

	recorder.Reset ();
	threw = false;
	try
	{
		bytes.assign (static_cast<const uint8_t *> (nullptr), 1);
	}
	catch (const std::invalid_argument &)
	{
		threw = true;
	}
	assert (threw);
	assertUnchanged (recorder);

	recorder.Reset ();
	threw = false;
	try
	{
		bytes.append (nullptr, 1);
	}
	catch (const std::invalid_argument &)
	{
		threw = true;
	}
	assert (threw);
	assertUnchanged (recorder);
}

void TestB33OfflineKeysWipe ()
{
	using namespace i2p::data;
	IdentHash ident;
	ident.Fill (0x5A);
	std::array<uint8_t, B33_OFFLINE_KEYS_HEADER_LENGTH> header { };
	header[0] = B33_OFFLINE_KEYS_VERSION;
	std::memcpy (header.data () + 1, ident.data (), IdentHash::len);
	// The two count bytes remain zero.
	B33OfflineKeys keys;
	assert (keys.FromBuffer (header.data (), header.size (), ident) == header.size ());
	assert (keys.GetLen () == header.size ());

	WipeRecorder recorder;
	recorder.Reset ();
	// An invalid trailing section clears the previous contents first.
	assert (keys.FromBuffer (header.data (), 1, ident) == 0);
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == header.size () && recorder.At (0).allZero);
	assert (keys.GetLen () == 0);

	// A rejected initial parse also leaves no retained bytes.
	assert (keys.FromBuffer (header.data (), header.size (), ident) == header.size ());
	recorder.Reset ();
	B33OfflineKeys copy = keys;
	assert (copy == keys);
	assert (recorder.Count () == 0);
	recorder.Reset ();
	assert (!keys.FromBuffer (nullptr, 0, ident));
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == header.size () && recorder.At (0).allZero);
}

void TestLocalEncryptionKeyWipe ()
{
	using namespace i2p::data;
	auto key = std::make_unique<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (key->priv.size () == 32 && key->priv.capacity () == 32);
	for (size_t i = 0; i < key->priv.capacity (); ++i) key->priv.data ()[i] = static_cast<uint8_t> (0x80 + i);
	WipeRecorder recorder;
	recorder.Reset ();
	key.reset ();
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 32 && recorder.At (0).allZero);

	auto other = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ELGAMAL);
	assert (other->priv.size () == 256);
	for (size_t i = 0; i < other->priv.capacity (); ++i) other->priv.data ()[i] = static_cast<uint8_t> (i);
	recorder.Reset ();
	other->priv.clear ();
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 256 && recorder.At (0).allZero);
	assert (other->priv.empty () && other->priv.capacity () == 256);
	recorder.Reset ();
}

void TestPrivateKeysCleansing ()
{
	using namespace i2p::data;
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const size_t fullLen = keys.GetFullLen ();
	assert (fullLen > DEFAULT_IDENTITY_SIZE);

	std::string encoded;
	{
		WipeRecorder recorder;
		recorder.Reset ();
		encoded = keys.ToBase64 ();
		assert (!recorder.Overflow ());
		assert (recorder.HasFullWipe (fullLen));
		for (size_t i = 0; i < recorder.Count (); ++i) assert (recorder.At (i).allZero);
	}
	assert (!encoded.empty ());

	PrivateKeys parsed;
	{
		WipeRecorder recorder;
		recorder.Reset ();
		assert (parsed.FromBase64 (encoded) == fullLen);
		assert (!recorder.Overflow ());
		assert (recorder.HasFullWipe (encoded.size ()));
		for (size_t i = 0; i < recorder.Count (); ++i) assert (recorder.At (i).allZero);
	}
	assert (parsed.GetPublic () && parsed.GetPublic ()->GetIdentHash () == keys.GetPublic ()->GetIdentHash ());

	auto offline = keys.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, UINT32_MAX);
	assert (offline.IsOfflineSignature ());
	const size_t offlineLen = offline.GetOfflineSignature ().size ();
	const size_t signingLen = offline.GetPublic ()->GetSigningPrivateKeyLen ();
	assert (offlineLen > 0 && signingLen > 0);

	{
		WipeRecorder recorder;
		recorder.Reset ();
		offline = PrivateKeys ();
		assert (!offline.IsOfflineSignature ());
		assert (!recorder.Overflow ());
		assert (recorder.HasFullWipe (offlineLen));
		assert (recorder.HasFullWipe (signingLen));
		for (size_t i = 0; i < recorder.Count (); ++i) assert (recorder.At (i).allZero);
	}

	// Container destructor also wipes both secure members.
	auto temporary
		= std::make_unique<PrivateKeys> (keys.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, UINT32_MAX));
	const size_t temporaryOfflineLen = temporary->GetOfflineSignature ().size ();
	assert (temporaryOfflineLen > 0 && signingLen > 0);
	WipeRecorder recorder;
	recorder.Reset ();
	temporary.reset ();
	assert (!recorder.Overflow ());
	assert (recorder.HasFullWipe (temporaryOfflineLen));
	assert (recorder.HasFullWipe (signingLen));
	for (size_t i = 0; i < recorder.Count (); ++i) assert (recorder.At (i).allZero);
	recorder.Reset ();
}

void TestLeaseSetSecretParserWipe ()
{
	using i2p::client::ParseLeaseSetSecretOption;
	i2p::SecureBytes secret;
	assert (ParseLeaseSetSecretOption ("aGVsbG8=", secret));
	assert (secret.as_string_view () == "hello");

	i2p::SecureBytes seeded;
	SeedPadded (seeded, 5, 40, 0x9A);
	WipeRecorder recorder;
	recorder.Reset ();
	assert (!ParseLeaseSetSecretOption ("not base64!", seeded));
	assert (seeded.empty ());
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 40 && recorder.At (0).allZero);

	recorder.Reset ();
	assert (ParseLeaseSetSecretOption ("", seeded));
	assert (seeded.empty () && seeded.capacity () == 40);
	assert (recorder.Count () == 1);
	assert (recorder.At (0).length == 40 && recorder.At (0).allZero);
}
} // namespace

int main ()
{
	TestScopedByteCleanse ();
	TestBasics ();
	TestDestructorWipe ();
	TestClearWipe ();
	TestResizeWipe ();
	TestAssignmentWipe ();
	TestMoveWipe ();
	TestReallocationWipe ();
	TestSwapAndFailurePaths ();
	TestB33OfflineKeysWipe ();
	TestLocalEncryptionKeyWipe ();
	TestPrivateKeysCleansing ();
	TestLeaseSetSecretParserWipe ();
	return 0;
}
