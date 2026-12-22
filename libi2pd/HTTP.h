/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HTTP.
 *
 * HTTP/1.x message model and incremental parsers: URL splitting and
 * query encoding, case-insensitive header maps, request/response
 * headers with incomplete-input reporting, chunked transfer merging,
 * gzip detection and basic authorization. Parsing is bounded by the
 * supplied buffer and is shared by reseed and client proxy code.
 *
 */

#ifndef HTTP_H__
#define HTTP_H__

#include <cstring>
#include <map>
#include <list>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
#include <boost/algorithm/string/predicate.hpp>

namespace i2p
{
namespace http
{
	constexpr std::string_view CRLF = "\r\n"; /**< HTTP line terminator */
	constexpr std::string_view HTTP_EOH = "\r\n\r\n"; /**< HTTP end-of-headers mark */

	// case-insensitive comparator for HTTP header names (RFC 7230)
	struct CaseInsensitiveLess
	{
		using is_transparent = void;

		bool operator() (std::string_view a, std::string_view b) const
		{
			return boost::ilexicographical_compare (a, b);
		}
	};

	struct URL final
	{
		std::string schema;
		std::string user;
		std::string pass;
		std::string host;
		unsigned short int port;
		std::string path;
		bool hasquery;
		std::string query;
		std::string frag;
		bool ipv6;

		URL ()
			: schema ("")
			, user ("")
			, pass ("")
			, host ("")
			, port (0)
			, path ("")
			, hasquery (false)
			, query ("")
			, frag ("")
			, ipv6 (false) { };
		URL (std::string_view url)
			: URL ()
		{
			parse (url);
		};
		URL (const URL &) = default;
		URL (URL &&) = default;
		URL & operator= (const URL &) = default;

		/*
		 * @brief Tries to parse url from string
		 * @param str NUL-terminated only when len is zero; then strlen
		 *            is used.
		 * @return true on success, false on an empty or malformed URL,
		 *         including a zero or non-numeric explicit port.
		 * On a fresh URL, absent fields stay empty.
		 */
		bool parse (const char * str, std::size_t len = 0);
		bool parse (std::string_view url);

		/*
		 * Parse query part of url to a key/value map without percent
		 * decoding; repeated keys keep the first value (params.clear()
		 * runs first). An empty key or valueless parameter is allowed.
		 */
		bool parse_query (std::map<std::string, std::string> & params) const;

		/// Encode params as `key=value&...` without escaping; empty
		/// params leaves the query unchanged.
		void create_query (const std::map<std::string, std::string> & params);

		/*
		 * Serialize URL structure. Emit scheme://user@host:port only
		 * when schema is non-empty and requestTargetOnly is false; an
		 * empty relative target becomes "/". Keep the query even when
		 * empty if hasquery is true.
		 */
		std::string to_string (bool requestTargetOnly = false) const;

		/// Case-sensitive `.i2p` host suffix test; no name validation.
		bool is_i2p () const;
	};

	struct HTTPMsg
	{
		std::map<std::string, std::string, CaseInsensitiveLess> headers;

		/// Insert or replace an existing header; without replace an
		/// existing value is kept.
		void add_header (const char * name, const std::string & value, bool replace = false);
		void add_header (const char * name, const char * value, bool replace = false);
		void del_header (const char * name);
		std::string get_header (const std::string & name) const;

		/// Parse the declared Content-Length as a complete decimal
		/// value. @return The length, or -1 when absent, malformed or
		/// above the 64 MiB local cap.
		long int content_length () const;
	};

	struct HTTPReq
	{
		std::list<std::pair<std::string, std::string>> headers;
		std::string version;
		std::string method;
		std::string uri;

		HTTPReq ()
			: version ("HTTP/1.0")
			, method ("GET")
			, uri ("/") { };

		/*
		 * Parse the complete header block of a request. The method must
		 * be in the supported allowlist and the version HTTP/1.0 or
		 * HTTP/1.1; header names are validated as tokens and duplicate
		 * headers are kept in order.
		 * @return -1 on error, 0 when the terminator is not present,
		 *         or the header size including terminator.
		 */
		int parse (const char * buf, size_t len);
		int parse (std::string_view buf);

		/* @brief Serialize HTTP request to string */
		std::string to_string () const;
		void write (std::ostream & o) const;

		void AddHeader (const std::string & name, const std::string & value);
		/// Replace the first case-insensitive match only.
		void UpdateHeader (const std::string & name, const std::string & value);
		/// Remove every header whose name starts with @a name, except
		/// an exact case-insensitive match for @a exempt.
		void RemoveHeader (
			const std::string & name, const std::string & exempt);
		void RemoveHeader (const std::string & name) { RemoveHeader (name, ""); };
		std::string GetHeader (std::string_view name) const;
		size_t GetNumHeaders (std::string_view name) const;
		size_t GetNumHeaders () const { return headers.size (); };
	};

	struct HTTPRes : HTTPMsg
	{
		std::string version;
		std::string status;
		unsigned short int code;
		/*
		 * @brief Simplifies response generation
		 *
		 * If this variable is set, on @a to_string() call:
		 *   * Content-Length header will be added if missing,
		 *   * contents of @a body will be included in generated response
		 */
		std::string body;

		HTTPRes ()
			: version ("HTTP/1.1")
			, status ("OK")
			, code (200)
		{
		}

		/*
		 * Parse the complete header block of a response.
		 * @return -1 on error, 0 when the terminator is not present,
		 *         or the header size including terminator.
		 */
		int parse (const char * buf, size_t len);
		int parse (const std::string_view buf);

		/*
		 * Serialize the response, mutating headers and status as
		 * needed: add Date for HTTP/1.1 when missing, replace status
		 * "OK" with the code text when code is not 200, and add
		 * Content-Length when a non-empty body has none. Append a
		 * non-empty body after the header terminator.
		 */
		std::string to_string ();

		/* True when Transfer-Encoding contains a case-insensitive
		 * comma-separated "chunked" token with whitespace trimmed. */
		bool is_chunked () const;

		/// True when Content-Encoding has a gzip token, or x-i2p-gzip
		/// when includingI2PGzip is true. Tokens are trimmed and
		/// matched case-insensitively.
		bool is_gzipped (bool includingI2PGzip = true) const;
	};

	/*
	 * @brief returns HTTP status string by integer code
	 * @param code HTTP code [100, 599]
	 * @return Immutable string with status, or "Unknown Status"
	 */
	std::string_view HTTPCodeToStatus (int code);

	/*
	 * Decode %XX escapes without treating '+' as space. A %00 escape
	 * is preserved as text when @a null is false; invalid or truncated
	 * escapes are preserved literally without duplicating prefix text.
	 */
	std::string UrlDecode (std::string_view url, bool null = false);

	/*
	 * Write the data of a chunked body to @a out until the zero-length
	 * chunk. Ignore chunk extensions after ';' and trailing whitespace
	 * on the size line; cap each chunk at 10 MiB and check the decoded
	 * length before reading. There is no total output cap. Return false
	 * on a malformed size, an oversized/short chunk or an output stream
	 * error; the input position is left after the final zero chunk
	 * (trailers are not consumed).
	 */
	bool MergeChunkedResponse (std::istream & in, std::ostream & out);

	/// Build `Basic base64(user:pass)`, or empty when both inputs are
	/// empty. Inputs are not validated or escaped.
	std::string CreateBasicAuthorizationString (const std::string & user, const std::string & pass);

} // http
} // i2p

#endif /* HTTP_H__ */
