/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: selection and search across changing terminal snapshots.
 */
#include "tui/Navigation.h"
#include <cassert>
#include <string>
#include <vector>

namespace
{
using namespace i2p::tui::ui;

void FilterAuthority ()
{
	Table table;
	table.Update ({ { "a", "Service", "busy", 0 }, { "b", "Service", "ready", 1 } }, 1, true);
	bool lost = false;
	const auto original = table.SavePreview (View::Services, lost);
	assert (table.FilterWithTarget ("Service", lost) && !lost);
	assert (table.FilterWithTarget ("ready", lost) && lost && table.Id () == "b");
	const auto replacement = table.SavePreview (View::Services, lost);
	assert (table.FilterWithTarget ("offline", lost) && lost && !table.Selected ());
	assert (table.FilterWithTarget ({ }, lost) && lost && table.Selected ());
	assert (table.RestorePreview (replacement, true) && replacement.location.projection.lost);
	assert (table.RestorePreview (original, true) && !original.location.projection.lost);
	assert (table.Id () == "a");
}

void FilteredRegion ()
{
	std::vector<Row> rows { { "a", "One", "ready", 0 }, { "b", "Two", "busy", 1 },
		{ "c", "Three", "ready", 2 } };
	Table table;
	table.Update (rows, 2, true);
	assert (table.SetFilter ("ready") && table.Count () == 2);
	table.BeginRegion (Mode::VisualLine);
	table.Select (1);
	rows.back ().detail = "ready now";
	table.Update (rows, 1, true);
	assert (table.SelectionMode () == Mode::VisualLine && table.MarkedCount () == 2);

	// All source IDs and both endpoints stay put. A third object
	// enters the displayed range solely because its status changed.
	rows[1].detail = "READY";
	table.Update (rows, 2, true);
	assert (table.Count () == 3 && table.Id () == "c" && table.Index () == 2);
	assert (table.SelectionMode () == Mode::Navigation && !table.MarkedCount ());
	table.Toggle ();
	assert (table.MarkedCount () == 1 && table.Marked (2) && !table.Marked (1));

	table.BeginRegion (Mode::Mark);
	table.Select (0);
	table.Update (rows, 2, false);
	assert (table.Count () == 2 && table.Id () == "a");
	assert (table.SelectionMode () == Mode::Navigation && table.MarkedCount () == 1);
	assert (table.Marked (1) && table.At (1).source == 2);
}

void LocalizedReference ()
{
	Table table;
	table.Update ({ { "open-help", ":help  Ayuda", "M-x open-help", 0 },
		{ "open-service-manager", ":services  Службы", "M-x open-service-manager", 1 },
		{ "open-tunnel-list", ":tunnels  隧道", "M-x open-tunnel-list", 2 } }, 1, true);
	assert (table.Find ("ayuda", false) && table.MatchCount () == 1 && table.Id () == "open-help");
	assert (table.Find ("службы", false) && table.Id () == "open-service-manager");
	assert (table.Find ("隧道", false) && table.Id () == "open-tunnel-list");
	assert (table.SetFilter ("open-service") && table.Count () == 1 && table.Id () == "open-service-manager");
	assert (table.SetFilter ("help") && table.Count () == 1);
}

void CancelPreview ()
{
	Table table;
	const std::vector<Row> rows { { "a", "First", "blue job one", 0 }, { "b", "Second", "blue job two", 1 },
		{ "c", "Third", "blue job three", 2 }, { "d", "Fourth", "red job four", 3 } };
	table.Update (rows, 2, true);
	assert (table.SetFilter ("blue"));
	table.Toggle ();
	table.Select (2);
	table.Toggle ();
	table.BeginRegion (Mode::Visual);
	table.Select (0);
	table.Exchange ();
	assert (table.Find ("job", true) && table.MatchCount () == 3 && table.MatchNumber () == 3);
	assert (table.Move ({ Action::PanRight }));
	const auto preview = table.SavePreview (View::Peers);
	const auto bookmark = table.Save (View::Peers);
	assert (table.SetFilter ("two") && !table.MarkedCount () && table.MatchCount () == 1);

	// A second edit starts from the original marks even if the first
	// preview hid them all. An accepted filter keeps only visible marks.
	assert (table.RestorePreview (preview, false));
	assert (table.SelectionMode () == Mode::Navigation && table.MarkedCount () == 2);
	assert (table.SetFilter ("three") && table.MarkedCount () == 1);
	assert (table.RestorePreview (preview, false));
	assert (table.SetFilter ("missing") && !table.Selected ());
	assert (!table.MatchNumber () && !table.MatchCount () && !table.MarkedCount ());
	assert (table.RestorePreview (preview, true));
	assert (table.Id () == "c" && table.Top () == 1 && table.Pan () == 8);
	assert (table.Filter () == "blue" && table.Search () == "job" && table.Reverse ());
	assert (table.MatchCount () == 3 && table.MatchNumber () == 3);
	assert (table.SelectionMode () == Mode::Visual && table.MarkedCount () == 3);
	table.Exchange ();
	assert (table.Id () == "a");
	table.CancelRegion ();
	assert (table.Marked (0) && !table.Marked (1) && table.Marked (2));

	const auto search = table.SavePreview (View::Peers);
	assert (table.Find ("two", false) && table.MatchNumber () == 1);
	assert (table.RestorePreview (search, true));
	assert (table.Id () == "a" && table.Reverse () && table.MatchCount () == 3);
	assert (table.RepeatSearch (false, 1) && table.Id () == "c");
	table.ClearMarks ();
	assert (table.Restore (bookmark) && !table.MarkedCount ());
}

void ChangedDuringPreview ()
{
	std::vector<Row> rows { { "a", "One", "ready", 0 }, { "b", "Two", "busy", 1 },
		{ "c", "Three", "ready", 2 } };
	Table table;
	table.Update (rows, 4, true);
	assert (table.SetFilter ("ready") && table.Find ("ready", false));
	table.Toggle ();
	table.BeginRegion (Mode::Mark);
	table.Select (1);
	const auto preview = table.SavePreview (View::Services);
	assert (table.SetFilter ("busy"));
	rows[1].detail = "ready";
	table.Update (rows, 4, true);
	assert (table.RestorePreview (preview, true));
	assert (table.Id () == "c" && table.MatchNumber () == 3 && table.MatchCount () == 3);
	assert (table.SelectionMode () == Mode::Navigation && table.MarkedCount () == 1);
	assert (table.Marked (0) && !table.Marked (1));

	rows.erase (rows.begin ());
	table.Update (rows, 4, true);
	assert (table.RestorePreview (preview, true));
	assert (!table.MarkedCount () && table.MatchCount () == 2 && table.MatchNumber () == 2);
	rows.pop_back ();
	table.Update (rows, 4, true);
	assert (!table.RestorePreview (preview, true));
	assert (table.Id () == "b" && !table.MarkedCount () && table.SelectionMode () == Mode::Navigation);
}

void LocalOrder ()
{
	std::vector<Row> rows { { "ru", "Ёлка", "item", 91 }, { "es", "Árbol", "item", 15 },
		{ "zh", "节点", "item", 53 }, { "es2", "árbol", "item", 67 }, { "x", "A", "other", 11 } };
	Table table;
	table.Update (rows, 2, true);
	assert (table.Order () == SortOrder::Server && table.SetFilter ("item"));
	assert (table.Find ("item", false) && table.MatchNumber () == 1);
	table.Toggle ();
	table.BeginRegion (Mode::VisualLine);
	assert (table.CycleSort () == SortOrder::Ascending);
	assert (table.SelectionMode () == Mode::Navigation && table.Id () == "ru" && table.Index () == 2);
	assert (table.MatchNumber () == 3 && table.MatchCount () == 4 && table.Marked (2));
	assert (table.At (0).id == "es" && table.At (1).id == "es2" && table.At (3).id == "zh");
	assert (table.Selected ()->source == 91 && table.At (1).source == 67);
	const auto sorted = table.Save (View::Peers);

	assert (table.CycleSort () == SortOrder::Descending);
	assert (table.At (0).id == "zh" && table.Id () == "ru" && table.MatchNumber () == 2);
	assert (table.At (2).id == "es" && table.At (3).id == "es2");
	assert (table.CycleSort () == SortOrder::Server);
	assert (table.Index () == 0 && table.Marked (0) && table.MatchNumber () == 1);
	assert (table.At (1).id == "es" && table.At (2).id == "zh" && table.At (3).id == "es2");
	assert (table.Restore (sorted) && table.Order () == SortOrder::Ascending && table.Index () == 2);

	table.BeginRegion (Mode::Mark);
	table.Select (3);
	rows[0].label = "A";
	table.Update (rows, 2, true);
	assert (table.SelectionMode () == Mode::Navigation && table.Id () == "zh");
	assert (table.At (0).id == "ru" && table.Marked (0) && table.MatchNumber () == 4);
	assert (table.SetFilter ("none") && !table.Count ());
	assert (table.CycleSort () == SortOrder::Descending && !table.Selected ());
	assert (table.SetFilter ({ }) && table.Count () == 5 && table.At (0).id == "zh");
}

void ClearLocalProjection ()
{
	std::vector<Row> rows { { "a", "One", "blue", 0 }, { "b", "Two", "red", 1 }, { "c", "Three", "blue", 2 } };
	Table table;
	table.Update (rows, 2, true);
	assert (table.SetFilter ("Two") && table.Find ("Two", true));
	table.Toggle ();
	assert (table.Filter () == "Two" && table.Search () == "Two" && table.Reverse ());
	assert (table.MarkedCount () == 1 && table.MatchCount () == 1);
	table.ClearProjection ();
	assert (table.Filter ().empty () && table.Search ().empty () && !table.Reverse ());
	assert (!table.MatchCount () && !table.MarkedCount () && table.Count () == 3);
	assert (table.SetFilter ("missing") && !table.Selected ());
	table.ClearProjection ();
	assert (table.Count () == 3 && table.Id () == "a" && table.Filter ().empty ());
}

void CopySelection ()
{
	std::vector<Row> rows { { "a", "One", std::string (4096, 'a'), 0 }, { "b", "Two", "b", 1 } };
	Table table;
	table.Update (rows, 2, true);
	assert (table.Copy () == rows.front ().detail);
	table.BeginRegion (Mode::VisualLine);
	table.Select (1);
	assert (!table.Copy ());
	rows.front ().detail.resize (4094);
	table.Update (rows, 2, true);
	assert (table.Copy () == rows.front ().detail + " b");
	rows.back ().detail = "b\n";
	table.Update (rows, 2, true);
	assert (!table.Copy ());
	table.BeginRegion (Mode::Navigation);
	assert (!table.MarkedCount ());
	assert (!table.Copy ());
}
}

int main ()
{
	FilterAuthority ();
	FilteredRegion ();
	LocalizedReference ();
	CancelPreview ();
	ChangedDuringPreview ();
	LocalOrder ();
	ClearLocalProjection ();
	CopySelection ();
	return 0;
}
