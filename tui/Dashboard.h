/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local dashboard preferences.
 */
#ifndef I2PD_TUI_DASHBOARD_H
#define I2PD_TUI_DASHBOARD_H

#include <string>
#include <string_view>

namespace i2p::tui
{
/// Optional groups only. Network and signing status are outside
/// the vocabulary. The console owns the order across refreshes.
class Dashboard
{
public:
	static constexpr std::string_view Defaults = "RBPTLC";

	/// Replace the visible group order. An omitted ID is hidden.
	/// Zero restores defaults. Invalid input preserves the old order.
	bool Set (std::string_view ids)
	{
		if (ids == "0") ids = Defaults;
		if (ids.empty () || ids.size () > Defaults.size ()) return false;
		for (size_t i = 0; i < ids.size (); ++i)
			if (Defaults.find (ids[i]) == Defaults.npos || ids.find (ids[i]) != i) return false;
		m_Order.assign (ids);
		return true;
	}

	/// Borrow until the next successful edit.
	const std::string & Order () const { return m_Order; }

private:
	std::string m_Order { Defaults };
};
}
#endif
