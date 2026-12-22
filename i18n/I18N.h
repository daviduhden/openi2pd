/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I18N.
 *
 * Declares the Locale container (string table, plural table and plural
 * formula), the translation helpers, and current-language accessors
 * used by configuration, daemon and TUI code.
 *
 */

#ifndef __I18N_H__
#define __I18N_H__

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <map>
#include <utility>
#include <functional>
#include <vector>

namespace i2p
{
namespace i18n
{
	typedef std::map<std::string_view, std::string_view> LocaleStrings;
	class Locale
	{
	public:
		Locale (const std::string & language, const bool & rtl, const LocaleStrings & strings,
			const std::map<std::string, std::vector<std::string>> & plurals, std::function<int (int)> formula)
			: m_Language (language)
			, m_RTL (rtl)
			, m_Strings (strings)
			, m_Plurals (plurals)
			, m_Formula (formula) { };

		/// Internal catalog name for administrative views ("english",
		/// "spanish", ...). The normalized tag is GetLanguageTag().
		std::string GetLanguage () const { return m_Language; }

		/// True when the catalog writes right-to-left text.
		bool GetRTL () const { return m_RTL; }

		/// Return the catalog translation, or borrow @a arg unchanged
		/// when the key is absent. The returned view is valid while
		/// this Locale and the caller's input storage remain alive.
		std::string_view GetString (std::string_view arg) const
		{
			const auto it = m_Strings.find (arg);
			if (it == m_Strings.end ())
			{
				return arg;
			}
			else
			{
				return it->second;
			}
		}

		/// Select a plural form for English singular @a arg and plural
		/// @a arg2, using @a arg2 as the catalog key. Counts 1 and -1
		/// fall back to the singular; an out-of-range formula result
		/// clamps to form zero, and an empty table falls back to English.
		std::string GetPlural (const std::string & arg, const std::string & arg2, int n) const
		{
			const auto it = m_Plurals.find (arg2);
			if (it == m_Plurals.end ()) // not found, fallback to english
			{
				return n == 1 || n == -1 ? arg : arg2;
			}
			else
			{
				int form = m_Formula (n);
				if (form < 0 || static_cast<std::size_t> (form) >= it->second.size ()) form = 0;
				return it->second.empty () ? (n == 1 || n == -1 ? arg : arg2) : it->second[form];
			}
		}

	private:
		const std::string m_Language;
		const bool m_RTL;
		const LocaleStrings m_Strings;
		const std::map<std::string, std::vector<std::string>> m_Plurals;
		std::function<int (int)> m_Formula;
	};

	/*
	 * Select the active UI language. Accepts BCP-47/locale tags such as
	 * `en`, `es`, `ru`, `zh-Hans`, `zh_CN` and `es_ES`; an empty tag
	 * consults LC_ALL/LC_MESSAGES/LANG. Unknown or unsupported languages
	 * fall back to English.
	 *
	 * POSIX encoding suffixes are ignored. Chinese script subtags are
	 * matched exactly; unsupported Traditional Chinese uses English.
	 *
	 * Concurrent readers retain an immutable selection for each lookup.
	 * LC_NUMERIC is pinned to C during initialization.
	 * Initialize before other threads use the process C numeric locale;
	 * later switches do not mutate that process-global locale again.
	 */
	void SetLanguage (const std::string & tag);
	/* Active normalized tag; first use also resolves the environment. */
	std::string GetLanguageTag ();
	/// Return a static catalog view, or borrow arg unchanged on fallback.
	///
	/// Unknown input must outlive the view; no user text is copied.
	std::string_view translate (std::string_view arg);
	std::string translate (const std::string & arg, const std::string & arg2, int n);

	namespace detail
	{
		// Format a translated catalog string with snprintf. With no
		// arguments the format is returned verbatim; a negative sizing
		// result or a write mismatch returns an empty string. The caller
		// must pass the exact argument types the catalog contract
		// checked; no escaping or truncation is added here.
		template <typename... TArgs> std::string FormatPrintf (std::string_view format, TArgs &&... args)
		{
			if constexpr (sizeof...(TArgs) == 0)
				return std::string (format);
			else
			{
				const std::string formatString (format);
				const int required = std::snprintf (nullptr, 0, formatString.c_str (), std::forward<TArgs> (args)...);
				if (required < 0) return { };
				std::vector<char> buffer (static_cast<std::size_t> (required) + 1);
				const int written = std::snprintf (
					buffer.data (), buffer.size (), formatString.c_str (), std::forward<TArgs> (args)...);
				if (written < 0 || written > required) return { };
				return std::string (buffer.data (), static_cast<std::size_t> (written));
			}
		}
	} // detail

	/*
	 * @brief Get translation of string
	 * @param arg String with message
	 * @return Borrowed catalog view; an unknown key borrows @a arg.
	 */
	template <typename TValue> std::string_view tr (TValue && arg)
	{
		return i2p::i18n::translate (std::forward<TValue> (arg));
	}

	/*
	 * @brief Get translation of string and format it
	 * @param arg String with message
	 * @param args Format arguments matching the checked printf contract
	 * @return Formatted translation, or an empty string on format error.
	 */
	template <typename TValue, typename... TArgs> std::string tr (TValue && arg, TArgs &&... args)
	{
		return i2p::i18n::detail::FormatPrintf (
			i2p::i18n::translate (std::forward<TValue> (arg)), std::forward<TArgs> (args)...);
	}

	/*
	 * @brief Get translation of string with plural forms
	 * @param arg English singular key and fallback
	 * @param arg2 English plural key and catalog lookup key
	 * @param n Integer count used to select the form
	 * @return Selected translation, or English fallback when absent.
	 */
	template <typename TValue, typename TValue2> std::string ntr (TValue && arg, TValue2 && arg2, int n)
	{
		return i2p::i18n::translate (std::forward<TValue> (arg), std::forward<TValue2> (arg2), std::forward<int> (n));
	}

	/*
	 * @brief Get translation of string with plural forms and format it
	 * @param arg English singular key and fallback
	 * @param arg2 English plural key and catalog lookup key
	 * @param n Integer count used to select the form
	 * @param args Format arguments matching the checked printf contract
	 * @return Formatted translation, or an empty string on format error.
	 */
	template <typename TValue, typename TValue2, typename... TArgs>
	std::string ntr (TValue && arg, TValue2 && arg2, int n, TArgs &&... args)
	{
		return i2p::i18n::detail::FormatPrintf (
			i2p::i18n::translate (std::forward<TValue> (arg), std::forward<TValue2> (arg2), std::forward<int> (n)),
			std::forward<TArgs> (args)...);
	}
} // i18n
} // i2p

// Preserve the historical unqualified helpers while exposing the
// namespace used by standalone UI consumers. Both names expose the same
// overloads.
using i2p::i18n::ntr;
using i2p::i18n::tr;

#endif // __I18N_H__
