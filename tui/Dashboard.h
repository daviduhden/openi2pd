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

	/// Reserve a scrollable row even on a six-line terminal.
	/// Any unpinned alert rows lead the scrollable status list.
	static constexpr int PinnedAlerts (int rows, int available, bool restart)
	{
		const int budget = available - (restart ? 2 : 1);
		return budget <= 0 ? 0 : (rows < budget ? rows : budget);
	}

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
