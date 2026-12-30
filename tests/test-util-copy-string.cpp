/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test bounded string copy.
 *
 * Exercises bounded copies into C strings and I2P string fields.
 */

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "util.h"

namespace
{
bool Check (bool condition, const char * message)
{
	if (!condition) std::cerr << "copy-string: " << message << std::endl;
	return condition;
}
}

int main ()
{
	std::uint8_t wire[] { 0xff, 0xff, 0xff };
	using i2p::util::Mapping;
	Mapping options { { "flag", "TrUe" }, { "off", "FaLSe" }, { "number", "-8" }, { "empty", "" },
		{ "tail", "0invalid" }, { "space", "1 " }, { "large", "4294967296000" },
		{ "nul", std::string ("0\0", 2) }, { "label", "private" } };
	for (const auto * name : { "empty", "tail", "space", "large", "nul", "label", "absent" })
	{
		bool flag = true;
		int number = 17;
		if (!Check (!options.Get (name, flag) && flag && !options.Get (name, number) && number == 17,
				"failed conversions must not publish a prefix or replace defaults"))
			return 1;
	}
	bool flag = false;
	int number = 0;
	if (!Check (options.Get ("flag", flag) && flag && options.Get ("off", flag) && !flag
				&& options.Get ("number", flag) && flag && options.Get ("number", number) && number == -8,
			"complete mixed-case boolean and integer options"))
		return 1;
	Mapping destination { { "replaced", "value" } };
	destination = options;
	if (!Check (!destination.Contains ("replaced") && destination["label"] == "private", "replace option set"))
		return 1;
	destination = std::move (options);
	destination.CleanUp ();
	if (!Check (destination.IsEmpty () && !destination.FromBuffer (nullptr, 2)
				&& !destination.FromBuffer (1, nullptr, 1) && Mapping::ExtractString (nullptr, 1).empty (),
			"cleared and absent mappings must be safe to inspect"))
		return 1;
	// A full Mapping preflight must not serialize a prefix that drops
	// the last option, even with ample output space.
	std::vector<uint8_t> largeWire (65538, 0x7f);
	const std::string maxValue (255, 'x');
	for (int i = 0; i < 256; ++i) destination.Insert (std::to_string (i), maxValue);
	if (!Check (!destination.EncodedSize () && !destination.ToBufferExact (largeWire)
				&& largeWire.front () == 0x7f && largeWire.back () == 0x7f,
			"oversized mapping must fail before writing"))
		return 1;
	const auto partial = destination.ToBuffer (largeWire.data (), largeWire.size ());
	if (!Check (partial >= 2 && partial <= 65537 && largeWire[partial] == 0x7f
				&& partial == 2u + 256u * largeWire[0] + largeWire[1],
			"legacy mapping prefix must describe complete entries"))
		return 1;
	if (!Check (Mapping::WriteString ({ }, wire, sizeof (wire)) == 1 && wire[0] == 0 && wire[1] == 0xff,
			"an empty view writes only a zero length"))
		return 1;
	if (!Check (Mapping::WriteString ("xy", wire, 2) == 2 && wire[0] == 1 && wire[1] == 'x' && wire[2] == 0xff,
			"the length excludes a truncated suffix"))
		return 1;

	char buffer[8];
	std::memset (buffer, 'X', sizeof (buffer));

	if (!Check (i2p::util::CopyString (nullptr, 0, "abc") == 3, "null/zero capacity must report length")) return 1;
	if (!Check (i2p::util::CopyString (buffer, 0, "abc") == 3 && buffer[0] == 'X', "zero capacity must not write"))
		return 1;
	if (!Check (i2p::util::CopyString (buffer, sizeof (buffer), "abc") == 3 && std::strcmp (buffer, "abc") == 0,
			"fits and terminates"))
		return 1;
	if (!Check (
			i2p::util::CopyString (buffer, sizeof (buffer), "0123456789") == 10 && std::strcmp (buffer, "0123456") == 0,
			"truncates to capacity minus terminator"))
		return 1;
	if (!Check (i2p::util::CopyString (buffer, 1, "abc") == 3 && buffer[0] == '\0',
			"capacity one writes only the terminator"))
		return 1;

	const std::string binary { 'a', '\0', 'b' };
	if (!Check (i2p::util::CopyString (buffer, sizeof (buffer), binary) == 3 && buffer[0] == 'a' && buffer[1] == '\0'
				&& buffer[2] == 'b',
			"preserves embedded bytes"))
		return 1;

	return 0;
}
