/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2pcontrol credential.
 *
 * Focused regression for the native I2PControl credential artifact:
 * PBKDF2-HMAC-SHA256 round trip, wrong-password rejection, fresh salt,
 * strict/canonical parser rejection, private file loading and
 * replacement, legacy-plaintext precedence, password-change state
 * transitions and fail-closed ambiguous write handling. It uses only
 * temporary files and local KDF operations; no service, network,
 * daemon or real secret is created.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "Log.h"
#include "PersistentStorage.h"
#include "../daemon/I2PControlCredential.h"

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}

struct TemporaryDirectory
{
	std::filesystem::path path;

	explicit TemporaryDirectory (std::string_view label)
	{
		const auto stamp = std::chrono::steady_clock::now ().time_since_epoch ().count ();
		path = std::filesystem::temp_directory_path ()
			/ (std::string (label) + "-" + std::to_string (static_cast<long long> (stamp)));
		std::error_code ec;
		std::filesystem::create_directories (path, ec);
		Check (!ec && std::filesystem::is_directory (path), "temporary directory created");
	}

	~TemporaryDirectory ()
	{
		std::error_code ec;
		std::filesystem::remove_all (path, ec);
	}
};

void WriteText (const std::filesystem::path & path, std::string_view text)
{
	std::ofstream output (path, std::ios::binary | std::ios::trunc);
	output.write (text.data (), static_cast<std::streamsize> (text.size ()));
	Check (static_cast<bool> (output), "fixture file written");
	output.close ();
#ifndef _WIN32
	Check (::chmod (path.c_str (), 0600) == 0, "fixture file private mode");
#endif
}

std::array<std::string, 5> SplitArtifact (const std::string & encoded)
{
	std::array<std::string, 5> fields { };
	size_t index = 0;
	size_t start = 0;
	std::string_view line (encoded);
	Check (!line.empty () && line.back () == '\n', "fixture artifact ends with LF");
	line.remove_suffix (1);
	while (start <= line.size () && index < fields.size ())
	{
		const auto separator = line.find (' ', start);
		fields[index++]
			= std::string (separator == std::string_view::npos ? line.substr (start) : line.substr (start, separator - start));
		if (separator == std::string_view::npos) break;
		start = separator + 1;
	}
	return fields;
}

std::string JoinArtifact (const std::array<std::string, 5> & fields, std::string_view ending = "\n")
{
	std::string out;
	for (size_t i = 0; i < fields.size (); ++i)
	{
		if (i) out.push_back (' ');
		out.append (fields[i]);
	}
	out.append (ending);
	return out;
}

void ExpectRejected (std::string_view artifact, const std::string & what)
{
	Check (!i2p::client::I2PControlCredential::Parse (artifact).has_value (), what);
}

void TestPasswordValidation ()
{
	using Credential = i2p::client::I2PControlCredential;
	Check (Credential::IsValidPassword ("itoopie"), "nonempty ASCII password accepted");
	Check (Credential::IsValidPassword ("caf\xc3\xa9"), "valid UTF-8 password accepted");
	Check (!Credential::IsValidPassword (""), "empty password rejected");
	Check (Credential::IsValidPassword (std::string (i2p::client::I2P_CONTROL_MAX_PASSWORD_BYTES, 'a')),
		"maximum-length password is valid");
	Check (!Credential::IsValidPassword (std::string (i2p::client::I2P_CONTROL_MAX_PASSWORD_BYTES + 1, 'a')),
		"oversized password rejected");
	Check (!Credential::IsValidPassword (std::string_view ("bad\0secret", 10)), "NUL password rejected");
	Check (!Credential::IsValidPassword ("bad\npassword"), "control password rejected");
	Check (!Credential::IsValidPassword ("bad\x7fpassword"), "DEL password rejected");
	Check (!Credential::IsValidPassword ("\xff"), "invalid UTF-8 password rejected");
	Check (!Credential::IsValidPassword ("\xc0\xaf"), "overlong UTF-8 password rejected");
	Check (!Credential::IsValidPassword ("\xed\xa0\x80"), "surrogate UTF-8 password rejected");
}

void TestKdfRoundTrip ()
{
	using Credential = i2p::client::I2PControlCredential;
	using Status = i2p::client::I2PControlCredentialFileStatus;
	const auto iterations = Credential::MIN_ITERATIONS;
	const std::string password = "correct horse battery staple";
	auto first = Credential::Create (password, iterations);
	Check (first.has_value () && first->IsValid (), "credential created");
	if (!first) return;
	Check (first->Iterations () == iterations, "credential keeps iterations");
	Check (first->Verify (password), "correct password verifies");
	Check (!first->Verify ("correct horse battery stapl"), "wrong password rejected");
	Check (!first->Verify (""), "empty verification rejected");
	Check (!first->Verify (std::string (i2p::client::I2P_CONTROL_MAX_PASSWORD_BYTES + 1, 'a')),
		"oversized verification rejected");
	Check (!Credential::Create (password, Credential::MIN_ITERATIONS - 1).has_value (),
		"below-floor iterations rejected");
	Check (!Credential::Create (password, Credential::MAX_ITERATIONS + 1).has_value (),
		"above-ceiling iterations rejected");
	Check (!Credential::Create ("", iterations).has_value (), "empty password cannot create credential");

	std::string encoded;
	Check (first->Encode (encoded), "credential encodes canonically");
	Check (encoded.find (password) == std::string::npos, "artifact does not contain plaintext password");
	Check (encoded.back () == '\n' && encoded.find ('\r') == std::string::npos,
		"artifact uses one LF record");
	auto parsed = Credential::Parse (encoded);
	Check (parsed.has_value () && parsed->IsValid (), "canonical artifact parses");
	if (parsed)
	{
		Check (parsed->Equals (*first), "parsed credential matches original");
		Check (parsed->Verify (password), "parsed credential verifies password");
		Check (!parsed->Verify ("wrong password"), "parsed credential rejects wrong password");
	}

	auto second = Credential::Create (password, iterations);
	Check (second.has_value (), "second credential created");
	if (second)
	{
		std::string secondEncoded;
		Check (second->Encode (secondEncoded), "second credential encodes");
		Check (secondEncoded != encoded, "fresh salt yields a distinct artifact");
		Check (!second->Equals (*first), "fresh salt yields distinct fields");
	}

	TemporaryDirectory temporary ("openi2pd-i2pcontrol-credential");
	const auto path = temporary.path / "i2pcontrol.passwd";
	auto absent = i2p::client::LoadI2PControlCredentialFile (path.string ());
	Check (absent.status == Status::Absent, "missing artifact is absent");
	Check (i2p::client::WriteI2PControlCredentialFile (path.string (), *first),
		"private credential artifact written");
	auto loaded = i2p::client::LoadI2PControlCredentialFile (path.string ());
	Check (loaded.status == Status::Loaded, "written artifact loads");
	Check (loaded.credential.Equals (*first), "loaded artifact matches written credential");
#ifndef _WIN32
	struct stat status { };
	Check (::stat (path.c_str (), &status) == 0 && (status.st_mode & 0777) == 0600,
		"credential artifact mode is 0600");
#endif

	const auto malformed = temporary.path / "malformed";
	WriteText (malformed, "not a credential\n");
	auto malformedResult = i2p::client::LoadI2PControlCredentialFile (malformed.string ());
	Check (malformedResult.status == Status::Invalid, "malformed artifact rejected");
	Check (!malformedResult.credential.IsValid (), "malformed artifact yields no credential");

	const auto tooLarge = temporary.path / "oversized";
	std::string oversized (Credential::MAX_ARTIFACT_BYTES + 1, 'a');
	oversized.push_back ('\n');
	WriteText (tooLarge, oversized);
	Check (i2p::client::LoadI2PControlCredentialFile (tooLarge.string ()).status == Status::Invalid,
		"oversized artifact rejected");

	const auto empty = temporary.path / "empty";
	WriteText (empty, "");
	Check (i2p::client::LoadI2PControlCredentialFile (empty.string ()).status == Status::Invalid,
		"empty artifact rejected");

	const auto directory = temporary.path / "directory";
	std::filesystem::create_directory (directory);
	Check (i2p::client::LoadI2PControlCredentialFile (directory.string ()).status == Status::Invalid,
		"directory artifact rejected");

#ifndef _WIN32
	const auto link = temporary.path / "link";
	std::filesystem::create_symlink (path.filename (), link);
	Check (i2p::client::LoadI2PControlCredentialFile (link.string ()).status == Status::Invalid,
		"symlink artifact rejected");

	const auto loose = temporary.path / "loose";
	std::filesystem::copy_file (path, loose);
	Check (::chmod (loose.c_str (), 0644) == 0, "loose fixture mode set");
	Check (i2p::client::LoadI2PControlCredentialFile (loose.string ()).status == Status::Invalid,
		"group/world-readable artifact rejected");

	const auto linkedBase = temporary.path / "linked-base";
	WriteText (linkedBase, encoded);
	const auto hardlink = temporary.path / "hardlink";
	std::filesystem::create_hard_link (linkedBase, hardlink);
	Check (i2p::client::LoadI2PControlCredentialFile (hardlink.string ()).status == Status::Invalid,
		"multiply-linked artifact rejected");
#endif
}

void TestStrictParser ()
{
	using Credential = i2p::client::I2PControlCredential;
	auto credential = Credential::Create ("parser password", Credential::MIN_ITERATIONS);
	Check (credential.has_value (), "parser fixture credential created");
	if (!credential) return;
	std::string encoded;
	Check (credential->Encode (encoded), "parser fixture encodes");
	auto fields = SplitArtifact (encoded);

	ExpectRejected ("", "empty artifact rejected");
	ExpectRejected (std::string_view ("\n", 1), "bare newline rejected");
	ExpectRejected (encoded.substr (0, encoded.size () - 1), "missing final LF rejected");
	ExpectRejected (encoded + "\n", "extra trailing line rejected");
	ExpectRejected (encoded + " ", "trailing bytes rejected");
	ExpectRejected (std::string ("\0", 1) + encoded, "leading NUL rejected");
	ExpectRejected (encoded + std::string ("\0", 1), "trailing NUL rejected");
	std::string withCr (encoded);
	withCr.back () = '\r';
	ExpectRejected (withCr, "CR ending rejected");
	std::string withCrlf = encoded.substr (0, encoded.size () - 1) + "\r\n";
	ExpectRejected (withCrlf, "CRLF ending rejected");
	ExpectRejected (encoded + std::string (Credential::MAX_ARTIFACT_BYTES, 'x') + "\n",
		"oversized artifact rejected before parsing");

	{
		auto bad = fields;
		bad[0] = "openi2pd-i2pcontrol-v2";
		ExpectRejected (JoinArtifact (bad), "unknown version rejected");
	}
	{
		auto bad = fields;
		bad[1] = "pbkdf2-hmac-sha1";
		ExpectRejected (JoinArtifact (bad), "unknown KDF rejected");
	}
	for (const auto * iterations :
		{ "99999", "2000001", "0100000", "100000x", "-100000", "+100000", "0", "",
			"99999999999999999999" })
	{
		auto bad = fields;
		bad[2] = iterations;
		ExpectRejected (JoinArtifact (bad), std::string ("bad iterations rejected: ") + iterations);
	}
	{
		auto bad = fields;
		bad[3] = bad[3].substr (1);
		ExpectRejected (JoinArtifact (bad), "short salt rejected");
	}
	{
		auto bad = fields;
		bad[3] += "00";
		ExpectRejected (JoinArtifact (bad), "long salt rejected");
	}
	{
		auto bad = fields;
		bad[3][0] = 'A';
		ExpectRejected (JoinArtifact (bad), "uppercase salt rejected");
	}
	{
		auto bad = fields;
		bad[3][0] = 'g';
		ExpectRejected (JoinArtifact (bad), "non-hex salt rejected");
	}
	{
		auto bad = fields;
		bad[4] = bad[4].substr (1);
		ExpectRejected (JoinArtifact (bad), "short key rejected");
	}
	{
		auto bad = fields;
		bad[4] += "00";
		ExpectRejected (JoinArtifact (bad), "long key rejected");
	}
	{
		auto bad = fields;
		bad[4][0] = 'A';
		ExpectRejected (JoinArtifact (bad), "uppercase key rejected");
	}
	{
		auto bad = fields;
		bad[4][0] = 'g';
		ExpectRejected (JoinArtifact (bad), "non-hex key rejected");
	}
	{
		auto bad = fields;
		std::swap (bad[3], bad[4]);
		ExpectRejected (JoinArtifact (bad), "reordered fields rejected");
	}
	{
		auto bad = fields;
		bad[1] = fields[1] + " " + fields[1];
		ExpectRejected (JoinArtifact (bad), "duplicate field rejected");
	}
	{
		auto bad = fields;
		bad[4] = fields[4] + " extra";
		ExpectRejected (JoinArtifact (bad), "extra field rejected");
	}
	ExpectRejected (fields[0] + "  " + fields[1] + " " + fields[2] + " " + fields[3] + " " + fields[4] + "\n",
		"double space rejected");
	ExpectRejected (fields[0] + " " + fields[1] + " " + fields[2] + " " + fields[3] + " " + fields[4] + " \n",
		"trailing space rejected");
	ExpectRejected (" " + encoded, "leading space rejected");
	ExpectRejected (fields[0] + "\t" + fields[1] + " " + fields[2] + " " + fields[3] + " " + fields[4] + "\n",
		"tab separator rejected");
	std::string control = encoded;
	control[5] = '\x01';
	ExpectRejected (control, "C0 control byte rejected");
	std::string del = encoded;
	del[5] = '\x7f';
	ExpectRejected (del, "DEL byte rejected");
	std::string high = encoded;
	high[5] = '\xff';
	ExpectRejected (high, "non-ASCII byte rejected");
}

void TestBootstrapPrecedence ()
{
	using Status = i2p::client::I2PControlCredentialBootstrapStatus;
	using Credential = i2p::client::I2PControlCredential;
	i2p::data::ClearArtifactStorage ();
	TemporaryDirectory temporary ("openi2pd-i2pcontrol-bootstrap");
	const auto missing = (temporary.path / "absent").string ();
	int calls = 0;
	auto delegated = i2p::client::BootstrapI2PControlCredential (
		true, missing,
		[&calls] (std::string & password) {
			++calls;
			password = "legacy password";
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (delegated.status == Status::InvalidArtifact, "delegated storage without a reader fails closed");
	Check (calls == 0, "delegated refusal does not read legacy plaintext");
	Check (!delegated.credential.IsValid (), "delegated refusal returns no credential");

	auto legacy = i2p::client::BootstrapI2PControlCredential (
		false, missing,
		[&calls] (std::string & password) {
			++calls;
			password = "legacy password";
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (legacy.status == Status::Ok, "legacy password bootstraps when artifact is absent");
	Check (calls == 1, "legacy provider consulted once");
	Check (!legacy.fromArtifact, "legacy bootstrap is not persistent");
	Check (!legacy.isDefaultPassword, "non-default legacy password detected");
	Check (legacy.credential.Verify ("legacy password"), "legacy credential verifies configured password");
	Check (!legacy.credential.Verify ("other password"), "legacy credential rejects other password");

	auto defaultLegacy = i2p::client::BootstrapI2PControlCredential (
		false, missing,
		[] (std::string & password) {
			password = std::string (i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (defaultLegacy.status == Status::Ok, "default legacy password bootstraps");
	Check (defaultLegacy.isDefaultPassword, "default password is detected by verification");

	auto emptyLegacy = i2p::client::BootstrapI2PControlCredential (
		false, missing, [] (std::string &) { }, i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (emptyLegacy.status == Status::EmptyLegacyPassword, "empty legacy password rejected");

	auto oversizedLegacy = i2p::client::BootstrapI2PControlCredential (
		false, missing,
		[] (std::string & password) {
			password.assign (i2p::client::I2P_CONTROL_MAX_PASSWORD_BYTES + 1, 'a');
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (oversizedLegacy.status == Status::InvalidLegacyPassword, "oversized legacy password rejected");

	auto controlLegacy = i2p::client::BootstrapI2PControlCredential (
		false, missing, [] (std::string & password) { password = "legacy\npassword"; },
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (controlLegacy.status == Status::InvalidLegacyPassword, "control legacy password rejected");

	const auto artifactPath = (temporary.path / "i2pcontrol.passwd").string ();
	auto artifactCredential = Credential::Create ("artifact password", Credential::MIN_ITERATIONS);
	Check (artifactCredential.has_value (), "artifact bootstrap fixture created");
	if (!artifactCredential) return;
	Check (i2p::client::WriteI2PControlCredentialFile (artifactPath, *artifactCredential),
		"artifact bootstrap fixture written");
	int artifactCalls = 0;
	auto fromArtifact = i2p::client::BootstrapI2PControlCredential (
		false, artifactPath,
		[&artifactCalls] (std::string & password) {
			++artifactCalls;
			password = "legacy password";
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (fromArtifact.status == Status::Ok, "present artifact bootstraps");
	Check (fromArtifact.fromArtifact, "artifact is selected");
	Check (artifactCalls == 0, "present artifact ignores legacy plaintext");
	Check (!fromArtifact.isDefaultPassword, "artifact password is not default");
	Check (fromArtifact.credential.Verify ("artifact password"), "artifact credential verifies");
	Check (!fromArtifact.credential.Verify ("legacy password"), "artifact overrides legacy password");

	const auto malformedPath = temporary.path / "malformed-artifact";
	WriteText (malformedPath, "broken artifact\n");
	int malformedCalls = 0;
	auto malformed = i2p::client::BootstrapI2PControlCredential (
		false, malformedPath.string (),
		[&malformedCalls] (std::string & password) {
			++malformedCalls;
			password = "legacy password";
		},
		i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
	Check (malformed.status == Status::InvalidArtifact, "malformed artifact fails closed");
	Check (malformedCalls == 0, "malformed artifact does not fall back to legacy plaintext");
	Check (!malformed.credential.IsValid (), "malformed artifact returns no credential");
}

void TestDefaultPasswordPolicy ()
{
	Check (i2p::client::I2PControlAllowsDefaultPassword (true, true, false, false),
		"non-default password allows any TCP listener");
	Check (i2p::client::I2PControlAllowsDefaultPassword (false, false, false, false),
		"non-default password allows local socket without peer credentials");
	Check (i2p::client::I2PControlAllowsDefaultPassword (true, true, false, true),
		"default password allows loopback TCP listener");
	Check (!i2p::client::I2PControlAllowsDefaultPassword (true, false, false, true),
		"default password refuses non-loopback TCP listener");
	Check (i2p::client::I2PControlAllowsDefaultPassword (false, false, true, true),
		"default password allows local socket with peer credentials");
	Check (!i2p::client::I2PControlAllowsDefaultPassword (false, false, false, true),
		"default password refuses local socket without peer credentials");
}

void TestPasswordChange ()
{
	using Credential = i2p::client::I2PControlCredential;
	using State = i2p::client::I2PControlCredentialState;
	using Change = i2p::client::I2PControlPasswordChangeStatus;
	const auto iterations = Credential::MIN_ITERATIONS;
	TemporaryDirectory temporary ("openi2pd-i2pcontrol-change");
	const auto path = temporary.path / "i2pcontrol.passwd";
	auto initial = Credential::Create ("initial password", iterations);
	Check (initial.has_value (), "password-change fixture created");
	if (!initial) return;

	State state;
	state.credential = *initial;

	for (const auto & invalid : { std::string (), std::string (i2p::client::I2P_CONTROL_DEFAULT_PASSWORD),
			 std::string (i2p::client::I2P_CONTROL_MAX_PASSWORD_BYTES + 1, 'a'), std::string ("bad\npassword"),
			 std::string ("\xff") })
		Check (i2p::client::ChangeI2PControlPassword (state, path.string (), invalid, iterations)
				== Change::InvalidPassword,
			"invalid new password rejected");
	Check (!std::filesystem::exists (path), "invalid password performs no write");

	Check (i2p::client::ChangeI2PControlPassword (state, path.string (), "initial password", iterations)
			== Change::Unchanged,
		"same password reports unchanged");
	Check (!std::filesystem::exists (path), "unchanged password performs no write");
	Check (!state.locked && !state.hasArtifact, "unchanged password preserves state");
	Check (state.credential.Verify ("initial password"), "unchanged password remains verifiable");

	Check (i2p::client::ChangeI2PControlPassword (state, path.string (), "changed password", iterations)
			== Change::Saved,
		"password change saves artifact");
	Check (state.hasArtifact && !state.locked, "saved change publishes artifact state");
	Check (state.credential.Verify ("changed password"), "new password verifies");
	Check (!state.credential.Verify ("initial password"), "old password no longer verifies");
	auto savedFile = i2p::client::LoadI2PControlCredentialFile (path.string ());
	Check (savedFile.status == i2p::client::I2PControlCredentialFileStatus::Loaded,
		"saved change reloads from artifact");
	Check (savedFile.credential.Equals (state.credential), "saved artifact matches active credential");

	const auto missingParent = temporary.path / "missing" / "i2pcontrol.passwd";
	State legacyState;
	legacyState.credential = *initial;
	Check (i2p::client::ChangeI2PControlPassword (legacyState, missingParent.string (), "new password", iterations)
			== Change::WriteFailed,
		"pre-commit write failure reports failed");
	Check (!legacyState.locked, "intact absent state does not lock");
	Check (!legacyState.hasArtifact && legacyState.credential.Equals (*initial),
		"failed write retains old credential");
	Check (!std::filesystem::exists (missingParent), "failed write creates no artifact");

	const auto directoryTarget = temporary.path / "credential-directory";
	std::filesystem::create_directory (directoryTarget);
	State ambiguousState;
	ambiguousState.credential = *initial;
	Check (i2p::client::ChangeI2PControlPassword (
			   ambiguousState, directoryTarget.string (), "new password", iterations)
			== Change::WriteAmbiguous,
		"changed target state reports ambiguous failure");
	Check (ambiguousState.locked, "ambiguous write locks further changes");
	Check (ambiguousState.credential.Equals (*initial), "ambiguous write retains old credential");
	Check (i2p::client::ChangeI2PControlPassword (
			   ambiguousState, directoryTarget.string (), "another password", iterations)
			== Change::Locked,
		"locked state refuses further changes");
	Check (std::filesystem::is_directory (directoryTarget), "ambiguous failure leaves target untouched");

	State existingState;
	existingState.credential = savedFile.credential;
	existingState.hasArtifact = true;
	std::filesystem::remove (path);
	std::filesystem::create_directory (path);
	Check (i2p::client::ChangeI2PControlPassword (existingState, path.string (), "next password", iterations)
			== Change::WriteAmbiguous,
		"replaced old artifact reports ambiguous failure");
	Check (existingState.locked, "replaced old artifact locks further changes");
	Check (existingState.credential.Equals (savedFile.credential), "replaced artifact retains old credential");
}

void TestDelegatedCredentialStorage ()
{
	using Credential = i2p::client::I2PControlCredential;
	using BootstrapStatus = i2p::client::I2PControlCredentialBootstrapStatus;
	using FileStatus = i2p::client::I2PControlCredentialFileStatus;
	using State = i2p::client::I2PControlCredentialState;
	using Change = i2p::client::I2PControlPasswordChangeStatus;
	namespace data = i2p::data;
	const auto iterations = Credential::MIN_ITERATIONS;
	const auto leaf = data::I2P_CONTROL_CREDENTIAL_LEAF;
	const auto marker = std::string (data::I2P_CONTROL_CREDENTIAL_ABSENT);
	const auto copyTo = [] (std::string_view source, std::span<char> output) -> size_t
	{
		if (source.size () > output.size ()) return 0;
		std::copy (source.begin (), source.end (), output.begin ());
		return source.size ();
	};
	i2p::data::ClearArtifactStorage ();
	TemporaryDirectory temporary ("openi2pd-i2pcontrol-delegated");
	const auto path = (temporary.path / "i2pcontrol.passwd").string ();
	Check (i2p::client::I2P_CONTROL_CREDENTIAL_LEAF == std::string_view (leaf),
		"client and storage use the same credential leaf");
	static_assert (i2p::client::I2PControlCredential::MAX_ARTIFACT_BYTES
		== i2p::data::I2P_CONTROL_CREDENTIAL_MAX);

	std::string observedName;
	// Delegated absence is the only input that consults legacy plaintext.
	{
		int calls = 0;
		data::InstallArtifactStorage ({}, {},
			[&] (std::string_view name, std::span<char> output) {
				observedName.assign (name);
				return copyTo (marker, output);
			});
		auto result = i2p::client::BootstrapI2PControlCredential (
			true, path,
			[&calls] (std::string & password) {
				++calls;
				password = "legacy password";
			},
			i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
		Check (result.status == BootstrapStatus::Ok, "delegated absence allows legacy migration");
		Check (!result.fromArtifact, "delegated absence does not claim an artifact");
		Check (calls == 1, "delegated absence consults legacy provider once");
		Check (result.credential.Verify ("legacy password"), "delegated legacy credential verifies");
		Check (observedName == leaf, "delegated read uses the fixed leaf");
		Check (!std::filesystem::exists (path), "delegated absence never touches local storage");
		data::ClearArtifactStorage ();
	}

	auto initial = Credential::Create ("initial password", iterations);
	Check (initial.has_value (), "delegated fixture credential created");
	if (!initial) return;
	std::string initialEncoded;
	Check (initial->Encode (initialEncoded), "delegated fixture encodes");
	{
		std::string encoded;
		auto fixture = Credential::Create ("artifact password", iterations);
		Check (fixture.has_value () && fixture->Encode (encoded), "delegated artifact fixture created");
		int calls = 0;
		observedName.clear ();
		data::InstallArtifactStorage ({}, {},
			[&] (std::string_view name, std::span<char> output) {
				observedName.assign (name);
				return copyTo (encoded, output);
			});
		auto result = i2p::client::BootstrapI2PControlCredential (
			true, path,
			[&calls] (std::string & password) {
				++calls;
				password = "legacy password";
			},
			i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
		Check (result.status == BootstrapStatus::Ok, "delegated present artifact bootstraps");
		Check (result.fromArtifact, "delegated present artifact is selected");
		Check (calls == 0, "delegated present artifact ignores legacy plaintext");
		Check (result.credential.Verify ("artifact password"), "delegated artifact credential verifies");
		Check (observedName == leaf, "delegated artifact read uses the fixed leaf");
		Check (!std::filesystem::exists (path), "delegated artifact read never touches local storage");
		data::ClearArtifactStorage ();
	}
	// Malformed artifact, worker refusal and a missing reader fail closed.
	for (const int mode : { 0, 1, 2 })
	{
		int calls = 0;
		const std::string malformed = "not a credential\n";
		if (mode == 0)
			data::InstallArtifactStorage ({}, {},
				[&] (std::string_view, std::span<char> output) { return copyTo (malformed, output); });
		else if (mode == 1)
			data::InstallArtifactStorage ({}, {},
				[&] (std::string_view name, std::span<char>) {
					observedName.assign (name);
					return size_t { 0 };
				});
		else
			data::InstallArtifactStorage ([] (auto, auto, auto) { return false; }, {}, {});
		auto result = i2p::client::BootstrapI2PControlCredential (
			true, path,
			[&calls] (std::string & password) {
				++calls;
				password = "legacy password";
			},
			i2p::client::I2P_CONTROL_DEFAULT_PASSWORD);
		Check (result.status == BootstrapStatus::InvalidArtifact,
			"delegated malformed or refused artifact fails closed");
		Check (calls == 0, "delegated invalid artifact does not read legacy plaintext");
		Check (!result.credential.IsValid (), "delegated invalid artifact returns no credential");
		Check (!std::filesystem::exists (path), "delegated invalid read does not touch local storage");
		data::ClearArtifactStorage ();
	}

	struct Store
	{
		bool present = false;
		bool writeResult = true;
		bool applyOnFailure = false;
		bool readerRefuses = false;
		int writes = 0;
		data::StorageArtifact kind = data::StorageArtifact::RouterInfoCache;
		std::string name;
		std::string artifact;
	};
	const auto installStore = [&] (Store & store)
	{
		data::InstallArtifactStorage (
			[&store] (data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
			{
				++store.writes;
				store.kind = kind;
				store.name.assign (name);
				const std::string encoded (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
				if (!store.writeResult)
				{
					if (store.applyOnFailure)
					{
						store.artifact = encoded;
						store.present = true;
					}
					return false;
				}
				store.artifact = encoded;
				store.present = true;
				return true;
			},
			[&store] (data::StorageArtifact, std::string_view) {
				store.present = false;
				store.artifact.clear ();
				return true;
			},
			[&] (std::string_view name, std::span<char> output) -> size_t {
				if (store.readerRefuses) return 0;
				observedName.assign (name);
				return store.present ? copyTo (store.artifact, output) : copyTo (marker, output);
			});
	};

	// Delegated success writes only the fixed typed artifact.
	{
		Store store;
		installStore (store);
		State state;
		state.credential = *initial;
		Check (i2p::client::ChangeI2PControlPassword (state, path, "changed password", iterations)
				== Change::Saved,
			"delegated password change saves artifact");
		Check (store.writes == 1 && store.kind == data::StorageArtifact::I2PControlCredential
				&& store.name == leaf,
			"delegated password change uses the fixed credential artifact");
		Check (state.hasArtifact && !state.locked, "delegated save publishes credential state");
		Check (state.credential.Verify ("changed password"), "delegated new password verifies");
		Check (!state.credential.Verify ("initial password"), "delegated old password stops verifying");
		Check (store.artifact.find ("changed password") == std::string::npos,
			"delegated artifact omits plaintext password");
		auto loaded = i2p::client::LoadDelegatedI2PControlCredential ();
		Check (loaded.status == FileStatus::Loaded && loaded.credential.Equals (state.credential),
			"delegated saved artifact reloads");
		Check (!std::filesystem::exists (path), "delegated save never touches local storage");
		data::ClearArtifactStorage ();
	}
	// A failed delegated write with an intact absent state stays unlocked.
	{
		Store store;
		store.writeResult = false;
		installStore (store);
		State state;
		state.credential = *initial;
		Check (i2p::client::ChangeI2PControlPassword (state, path, "changed password", iterations)
				== Change::WriteFailed,
			"delegated absent write failure reports failed");
		Check (!state.locked && !state.hasArtifact && state.credential.Equals (*initial),
			"delegated absent write failure retains prior credential");
		Check (store.writes == 1, "delegated failed write attempted the artifact");
		Check (!std::filesystem::exists (path), "delegated failed write never touches local storage");
		data::ClearArtifactStorage ();
	}
	// A failed delegated write keeps an intact old artifact unlocked.
	{
		Store store;
		store.present = true;
		store.artifact = initialEncoded;
		store.writeResult = false;
		installStore (store);
		State state;
		state.credential = *initial;
		state.hasArtifact = true;
		Check (i2p::client::ChangeI2PControlPassword (state, path, "changed password", iterations)
				== Change::WriteFailed,
			"delegated intact write failure reports failed");
		Check (!state.locked && state.hasArtifact && state.credential.Equals (*initial),
			"delegated intact write failure retains old credential");
		data::ClearArtifactStorage ();
	}
	// An applied or unverifiable failure locks both first-write and
	// replacement states.
	for (const int mode : { 0, 1, 2 })
	{
		Store store;
		store.present = mode != 0;
		store.artifact = initialEncoded;
		store.writeResult = false;
		store.applyOnFailure = mode != 2;
		store.readerRefuses = mode == 2;
		installStore (store);
		State state;
		state.credential = *initial;
		state.hasArtifact = mode == 1;
		Check (i2p::client::ChangeI2PControlPassword (state, path, "changed password", iterations)
				== Change::WriteAmbiguous,
			"delegated ambiguous write reports uncertain state");
		Check (state.locked && state.credential.Equals (*initial),
			"delegated ambiguous write locks further changes");
		Check (i2p::client::ChangeI2PControlPassword (state, path, "another password", iterations)
				== Change::Locked,
			"delegated locked state refuses further changes");
		data::ClearArtifactStorage ();
	}
	data::ClearArtifactStorage ();
}

void TestNoSecretLogging ()
{
	using Credential = i2p::client::I2PControlCredential;
	const std::string secret = "credential-log-secret-sentinel";
	auto & logger = i2p::log::Logger ();
	LogPrint (eLogWarning, "credential-log-capture-begin");
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	Check (!before.empty () && before.back ().text == "credential-log-capture-begin",
		"log capture marker recorded");
	if (before.empty ()) return;
	const uint64_t sequence = before.back ().sequence;
	auto credential = Credential::Create (secret, Credential::MIN_ITERATIONS);
	Check (credential.has_value (), "log fixture credential created");
	if (!credential) return;
	std::string encoded;
	Check (credential->Encode (encoded), "log fixture encodes");
	const auto fields = SplitArtifact (encoded);
	Check (credential->Verify (secret), "log fixture verifies");
	Check (!credential->Verify ("wrong-secret-sentinel"), "log fixture rejects wrong password");
	auto parsed = Credential::Parse ("malformed credential\n");
	Check (!parsed.has_value (), "log fixture rejects malformed artifact");
	for (const auto & record : logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
	{
		Check (record.text.find (secret) == std::string::npos, "password not logged");
		Check (record.text.find ("wrong-secret-sentinel") == std::string::npos,
			"rejected password not logged");
		Check (record.text.find (encoded) == std::string::npos, "artifact not logged");
		Check (record.text.find (fields[3]) == std::string::npos, "salt not logged");
		Check (record.text.find (fields[4]) == std::string::npos, "derived key not logged");
	}
}

void TestSettingsSavedResponse ()
{
	bool first = false;
	std::ostringstream saved;
	saved << "\"i2pcontrol.password\":null";
	i2p::client::AppendI2PControlSettingsSaved (saved, first, true);
	Check (saved.str () == "\"i2pcontrol.password\":null,\"SettingsSaved\":true",
		"saved password response keeps key and boolean");

	bool unchangedFirst = false;
	std::ostringstream unchanged;
	unchanged << "\"i2pcontrol.password\":null";
	i2p::client::AppendI2PControlSettingsSaved (unchanged, unchangedFirst, false);
	Check (unchanged.str () == "\"i2pcontrol.password\":null,\"SettingsSaved\":false",
		"unchanged password response keeps key and boolean");

	bool emptyFirst = true;
	std::ostringstream onlyStatus;
	i2p::client::AppendI2PControlSettingsSaved (onlyStatus, emptyFirst, true);
	Check (onlyStatus.str () == "\"SettingsSaved\":true", "first member has no leading comma");
}
}

int main ()
{
	TestPasswordValidation ();
	TestKdfRoundTrip ();
	TestStrictParser ();
	TestBootstrapPrecedence ();
	TestDefaultPasswordPolicy ();
	TestPasswordChange ();
	TestDelegatedCredentialStorage ();
	TestNoSecretLogging ();
	TestSettingsSavedResponse ();
	if (failures)
	{
		std::cerr << failures << " I2PControl credential checks failed" << std::endl;
		return 1;
	}
	std::cout << "I2PControl credential checks passed" << std::endl;
	return 0;
}
