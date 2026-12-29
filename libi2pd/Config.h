/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Config.
 *
 * Declares the Boost.Program_options-based configuration layer for
 * command-line and configuration-file options. Callers initialize the
 * option set, parse inputs, finalize defaults, then read or update
 * typed values by name.
 *
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

/*
 * Functions to parse and store i2pd parameters
 *
 * General usage flow:
 *   Init() -- early as possible
 *   ParseCmdline() -- somewhere close to main()
 *   ParseConfig()  -- after detecting path to config
 *   Finalize()     -- right after all Parse*() functions called
 *   GetOption()    -- may be called after Finalize()
 */

namespace i2p
{
namespace config
{
	extern boost::program_options::variables_map m_Options;
	inline constexpr std::uint32_t DEFAULT_TRANSPORT_BURST_KIB = 256;

	/// Parse a positive numeric router limit in KB/s. Class letters
	/// are handled separately. Reject sub-unit and oversized rates.
	std::optional<int> ParseBandwidthLimit (std::string_view text) noexcept;

	enum class RouterTransport
	{
		NTCP2,
		SSU2
	};

	/// An empty option explicitly selects direct transport. An invalid
	/// option produces no plan and must stop startup before any traffic.
	struct TransportProxy
	{
		enum class Kind
		{
			Direct,
			Socks,
			Http
		};
		Kind kind = Kind::Direct;
		std::string host, user, password;
		std::uint16_t port = 0;

		static std::optional<TransportProxy> Parse (RouterTransport transport, std::string_view value);
		static std::optional<TransportProxy> Read (RouterTransport transport);
	};

	/// Apply the same effective publication policy on initial creation,
	/// address changes and recovery from a firewalled state.
	bool PublishTransport (RouterTransport transport);

	/// Bounds for addressbook.updateintervalhours, in hours.
	inline constexpr int ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MIN = 1;
	inline constexpr int ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MAX = 168;
	inline constexpr int ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT = 12;

	/// True when the configured subscription update interval is in range.
	bool IsValidAddressBookUpdateIntervalHours (int hours) noexcept;

	/// Read the bounded address-book subscription update interval in hours.
	/// Missing or invalid values fall back to the documented default so an
	/// embedder that skipped parsing cannot create a busy loop.
	int GetAddressBookUpdateIntervalHours ();

	/*
	 * @brief Initialize list of acceptable parameters
	 *
	 * Should be called before any Parse* functions.
	 */
	void Init ();

	/// Informational command-line request answered without starting a
	/// router, proxy or other service.
	enum class CmdlineOutcome
	{
		/// No informational flag: the caller continues with startup.
		Proceed,
		/// ``version`` was given: print the version banner.
		Version,
		/// ``help`` or ``h`` was given: print the banner and the option
		/// table.
		Help
	};

	/*
	 * @brief Answer a command-line request for version or help text.
	 * @param outcome request to render, never @c CmdlineOutcome::Proceed
	 * @return 0 after the response was published, non-zero when @a outcome
	 *         is @c CmdlineOutcome::Proceed (a caller error)
	 *
	 * The text is rendered from the same option table that ParseCmdline()
	 * parses, so the two entry points cannot drift apart, and it is
	 * published with one synchronous write. On Windows the router is a
	 * GUI-subsystem executable: the inherited standard-output handle (a
	 * pipe from a test driver or a shell redirection) is used as is, the
	 * inherited standard-error handle is the fallback, and a start with
	 * neither publishes nothing. No console is attached or allocated and
	 * no dialog is opened, so a headless caller must not rely on reading
	 * the text and uses the exit status.
	 *
	 * This function does not change configuration state and never starts
	 * a service, so it is safe to call before any daemon initialization.
	 */
	int PublishInformationalResponse (CmdlineOutcome outcome);

	/*
	 * @brief Detect a version or help request before startup.
	 * @param argc Cmdline arguments count, should be passed from main().
	 * @param argv Cmdline parameters array, should be passed from main()
	 * @return the requested informational response, or
	 *         @c CmdlineOutcome::Proceed
	 *
	 * The probe shares the option table and the parser style with
	 * ParseCmdline(), but it stores into a local option map and reports
	 * nothing. A malformed, unknown or otherwise rejected command line
	 * therefore returns Proceed and the normal parse produces the
	 * platform-appropriate diagnostic. An entry point uses this to answer
	 * ``--version``/``--help`` before it installs any console, locale,
	 * GUI or service state. Windows converts its authoritative command
	 * line into UTF-8 arguments before using this same classifier.
	 * Init() registers the table and clears previous process options;
	 * invoke the classifier before startup configuration has been parsed.
	 */
	CmdlineOutcome ClassifyInformationalRequest (int argc, char * argv[]);

	/*
	 * @brief Parse cmdline parameters, and show help if requested
	 * @param argc Cmdline arguments count, should be passed from main().
	 * @param argv Cmdline parameters array, should be passed from main()
	 * @param ignoreUnknown Select embedded parsing. Accept unregistered
	 * arguments from the host, suppress help and version responses and
	 * throw std::invalid_argument on a parse or credential policy error.
	 * The standalone behavior below only applies when this flag is false.
	 *
	 * If --help is given in parameters, shows its list with description
	 * and terminates the program with exitcode 0.
	 *
	 * An informational request is answered through
	 * PublishInformationalResponse() and terminated with std::_Exit():
	 * nothing has been acquired at that point, so exit-time teardown of
	 * router globals would only be able to wait on state this process
	 * never started.
	 *
	 * In case of parameter misuse boost throws an exception.
	 * We internally handle type boost::program_options::unknown_option,
	 * and then terminate the program with exitcode 1. Proxy credential
	 * options on the command line are refused the same way.
	 *
	 * Other exceptions will be passed to higher level.
	 */
	void ParseCmdline (int argc, char * argv[], bool ignoreUnknown = false);

	/*
	 * @brief Load and parse given config file
	 * @param path Path to config file; an empty path is a no-op.
	 *
	 * If opening the file fails or a line is malformed, print a
	 * generic diagnostic (rejected operands can carry credentials) and
	 * terminate the program.
	 */
	void ParseConfig (const std::string & path);

	/// Load an explicitly requested --conf for an embedded host. Refuse
	/// unsupported worker policies before opening the data directory.
	/// File errors and invalid options throw without echoing operands.
	void ParseEmbeddedConfig ();

	/*
	 * @brief Notify option consumers and enforce startup policy.
	 * @throws std::invalid_argument for an invalid transport proxy, a
	 * disabled SU3 verifier or an out-of-range subscription interval.
	 */
	void Finalize ();

	/*
	 * @brief Accessor to parameters by name
	 * @param name Name of the requested parameter
	 * @param value Variable where to store option; set to a
	 *              default-constructed value when absent
	 * @return this function returns false if parameter not found
	 *
	 * Example: uint16_t port; GetOption("sam.port", port);
	 */
	template <typename T> bool GetOption (const char * name, T & value)
	{
		if (!m_Options.count (name))
		{
			value = T ();
			return false;
		}
		value = m_Options[name].as<T> ();
		return true;
	}

	template <typename T> bool GetOption (const std::string & name, T & value)
	{
		return GetOption (name.c_str (), value);
	}

	/// Read the raw burst limit before applying budget clamps.
	/// Embedders may omit registration of the CLI defaults.
	inline std::uint32_t TransportBurstKiB ()
	{
		std::uint32_t value;
		return GetOption ("transport.burstkib", value) ? value : DEFAULT_TRANSPORT_BURST_KIB;
	}

	bool GetOptionAsAny (const char * name, boost::any & value);
	bool GetOptionAsAny (const std::string & name, boost::any & value);

	/*
	 * @brief Set value of given parameter and notify all consumers
	 * @param name Name of settable parameter
	 * @param value New parameter value
	 * @return true if value set up successful, false otherwise
	 *
	 * Example: uint16_t port = 2827; SetOption("bob.port", port);
	 * Calls notify() on the whole option map, so validation callbacks
	 * may throw; an unknown name returns false without touching it.
	 */
	template <typename T> bool SetOption (const char * name, const T & value)
	{
		if (!m_Options.count (name)) return false;
		m_Options.at (name).value () = value;
		notify (m_Options);
		return true;
	}

	/*
	 * @brief Check is value explicitly given or default
	 * @param name Name of checked parameter
	 * @return true if value set to default, false otherwise
	 * @throws const char * when @a name is not a registered option
	 */
	bool IsDefault (const char * name);
}
}

#endif // CONFIG_H
