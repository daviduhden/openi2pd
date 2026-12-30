/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/**
 * Window geometry in physical pixels. Insets and folds are expressed in
 * the same window coordinates. The navigation and toolbar offsets use
 * logical start, so an RTL device can use the same resource layouts.
 */
record UiPanes(Frame frame, int listWidth, int detailGap, int contentInset, int toolbarInset) {
    /** A tool has the same layout for every back-stack origin. */
    enum Screen { SETUP, ROOT, MORE, TOOL }

    record Frame(int left, int top, int right, int bottom) {
        /** The IME can outlast the size for which it was reported. */
        Frame inset(int leftInset, int topInset, int rightInset, int bottomInset) {
            int x = Math.min(right, left + leftInset);
            int y = Math.min(bottom, top + topInset);
            return new Frame(x, y, Math.max(x, right - rightInset),
                    Math.max(y, bottom - bottomInset));
        }
    }

    /** A separating fold can be zero pixels wide. */
    record Fold(boolean vertical, int start, int end) {}

    record Size(int list, int detail, int foldedList, int foldedDetail, int clearance) {}

    private record Band(int start, int end) {
        int length() {
            return end - start;
        }
    }

    private static ArrayList<Band> bands(int start, int end, boolean vertical,
            List<Fold> folds, int clearance) {
        var cuts = new ArrayList<Fold>();
        for (Fold fold : folds) {
            if (fold.vertical() == vertical && fold.start() <= fold.end()
                    && fold.end() > start && fold.start() < end)
                cuts.add(fold);
        }
        cuts.sort(Comparator.comparingInt(Fold::start));
        var usable = new ArrayList<Band>();
        int next = start;
        for (Fold cut : cuts) {
            int before = Math.max(start, cut.start()) - clearance;
            if (before > next)
                usable.add(new Band(next, before));
            next = Math.max(next, Math.min(end, cut.end()) + clearance);
        }
        if (next < end)
            usable.add(new Band(next, end));
        // A transient IME or resize can leave only the safety margin
        // or no pixels at all. Never draw across the actual hinge.
        if (usable.isEmpty()) {
            if (clearance > 0 && start < end)
                return bands(start, end, vertical, cuts, 0);
            usable.add(new Band(start, start));
        }
        return usable;
    }

    private static Band largest(List<Band> regions) {
        Band result = regions.get(0);
        for (Band candidate : regions) {
            if (candidate.length() > result.length())
                result = candidate;
        }
        return result;
    }

    /**
     * Reserve both sides of a book fold only when the rail and detail
     * each have room. A narrow start region can hold just the rail. On
     * a flat display a tool and its list share space when both fit.
     */
    static UiPanes measure(Frame safe, List<Fold> folds, Size size, int rail,
            boolean rtl, Screen screen) {
        Band row = largest(bands(safe.top(), safe.bottom(), false, folds, size.clearance()));
        var columns = bands(safe.left(), safe.right(), true, folds, size.clearance());
        Band single = largest(columns);

        if (screen != Screen.SETUP && rail > 0) {
            int best = 0;
            UiPanes spread = null;
            for (int i = 1; i < columns.size(); i++) {
                Band left = columns.get(i - 1);
                Band right = columns.get(i);
                Band start = rtl ? right : left;
                Band end = rtl ? left : right;
                if (start.length() < rail || end.length() < size.foldedDetail())
                    continue;

                int space = start.length() - rail;
                boolean showList = screen != Screen.MORE && space >= size.foldedList();
                int usable = end.length() + (showList ? space : 0);
                if (usable <= best || usable < single.length() - rail)
                    continue;

                int gap = right.start() - left.end();
                var frame = new Frame(left.start(), row.start(), right.end(), row.end());
                spread = new UiPanes(frame, showList ? space : 0, showList ? gap : 0,
                        showList ? 0 : space + gap, start.length() + gap);
                best = usable;
            }
            if (spread != null)
                return spread;
        }

        boolean split = screen == Screen.TOOL
                && single.length() - rail >= size.list() + size.detail();
        var frame = new Frame(single.start(), row.start(), single.end(), row.end());
        return new UiPanes(frame, split ? size.list() : 0, 0, 0, 0);
    }
}
