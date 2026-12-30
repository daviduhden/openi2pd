/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.core.graphics.Insets;
import androidx.core.util.Consumer;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.window.java.layout.WindowInfoTrackerCallbackAdapter;
import androidx.window.layout.FoldingFeature;
import androidx.window.layout.WindowInfoTracker;
import androidx.window.layout.WindowLayoutInfo;

import java.util.ArrayList;

/**
 * Adapts the activity shell on the main thread. A change of posture
 * never commits a fragment transaction or restarts a router observer.
 */
final class UiWindowLayout {
    private final Activity activity;
    private final WindowInfoTrackerCallbackAdapter tracker;
    private final View root;
    private final View bar;
    private final View banner;
    private final View rail;
    private final View divider;
    private final View content;
    private final View list;
    private final View detail;
    private final int bannerMargin;
    private final UiPanes.Size size;
    private final int[] location = new int[2];
    private final ArrayList<UiPanes.Fold> folds = new ArrayList<>();
    private Insets insets = Insets.NONE;
    private Consumer<WindowLayoutInfo> observer;
    private UiPanes.Screen screen = UiPanes.Screen.ROOT;

    UiWindowLayout(Activity activity) {
        this.activity = activity;
        tracker = new WindowInfoTrackerCallbackAdapter(WindowInfoTracker.getOrCreate(activity));
        root = activity.findViewById(R.id.main_coordinator);
        bar = activity.findViewById(R.id.app_bar);
        banner = activity.findViewById(R.id.service_banner);
        rail = activity.findViewById(R.id.nav_rail);
        divider = activity.findViewById(R.id.nav_rail_divider);
        content = activity.findViewById(R.id.navigation_content);
        list = activity.findViewById(R.id.more_list);
        detail = activity.findViewById(R.id.fragment_container);
        bannerMargin = ((MarginLayoutParams) banner.getLayoutParams()).getMarginStart();

        var resources = activity.getResources();
        size = new UiPanes.Size(resources.getDimensionPixelSize(R.dimen.navigation_list_width),
                resources.getDimensionPixelSize(R.dimen.navigation_detail_width),
                resources.getDimensionPixelSize(R.dimen.navigation_folded_list_width),
                resources.getDimensionPixelSize(R.dimen.navigation_folded_detail_width),
                resources.getDimensionPixelSize(R.dimen.margin_small));

        // Recompute from the original insets on every pass. The IME
        // and fold can move without a configuration change.
        ViewCompat.setOnApplyWindowInsetsListener(root, (view, window) -> {
            insets = window.getInsets(WindowInsetsCompat.Type.systemBars()
                    | WindowInsetsCompat.Type.displayCutout() | WindowInsetsCompat.Type.ime());
            layout();
            return WindowInsetsCompat.CONSUMED;
        });
        View.OnLayoutChangeListener changed =
                (view, l, t, r, b, oldLeft, oldTop, oldRight, oldBottom) -> layout();
        root.addOnLayoutChangeListener(changed);
        if (rail != null)
            rail.addOnLayoutChangeListener(changed);
        if (divider != null)
            divider.addOnLayoutChangeListener(changed);
        ViewCompat.requestApplyInsets(root);
    }

    void start() {
        if (observer != null)
            return;
        // We may have moved to another display while stopped. The
        // new registration need not emit a layout on that display.
        if (!folds.isEmpty()) {
            folds.clear();
            layout();
        }
        // A callback queued at stop can arrive after the next start.
        observer = new Consumer<>() {
            @Override
            public void accept(WindowLayoutInfo info) {
                if (observer != this)
                    return;
                folds.clear();
                for (var feature : info.getDisplayFeatures()) {
                    if (!(feature instanceof FoldingFeature fold)
                            || (!fold.isSeparating()
                                    && fold.getOcclusionType() != FoldingFeature.OcclusionType.FULL))
                        continue;
                    var bounds = fold.getBounds();
                    if (fold.getOrientation() == FoldingFeature.Orientation.VERTICAL)
                        folds.add(new UiPanes.Fold(true, bounds.left, bounds.right));
                    else
                        folds.add(new UiPanes.Fold(false, bounds.top, bounds.bottom));
                }
                layout();
            }
        };
        tracker.addWindowLayoutInfoListener(activity, activity.getMainExecutor(), observer);
    }

    void stop() {
        var current = observer;
        observer = null;
        if (current != null)
            tracker.removeWindowLayoutInfoListener(current);
    }

    void show(UiPanes.Screen screen) {
        this.screen = screen;
        layout();
    }

    private static void setStart(View view, int offset) {
        var params = (MarginLayoutParams) view.getLayoutParams();
        if (params.getMarginStart() != offset) {
            params.setMarginStart(offset);
            view.setLayoutParams(params);
        }
    }

    private void layout() {
        int width = root.getWidth();
        int height = root.getHeight();
        root.getLocationInWindow(location);
        int x = location[0];
        int y = location[1];
        var safe = new UiPanes.Frame(x, y, x + width, y + height)
                .inset(insets.left, insets.top, insets.right, insets.bottom);
        int occupied = rail == null ? 0
                : rail.getWidth() + (divider == null ? 0 : divider.getWidth());
        var panes = UiPanes.measure(safe, folds, size, occupied,
                root.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL, screen);
        var frame = panes.frame();
        root.setPadding(frame.left() - x, frame.top() - y, x + width - frame.right(),
                y + height - frame.bottom());
        setStart(bar, panes.toolbarInset());
        setStart(banner, bannerMargin + panes.toolbarInset());
        setStart(detail, panes.detailGap());
        if (content.getPaddingStart() != panes.contentInset())
            content.setPaddingRelative(panes.contentInset(), 0, 0, 0);

        boolean split = panes.listWidth() > 0;
        int target = split ? panes.listWidth() : ViewGroup.LayoutParams.MATCH_PARENT;
        var params = list.getLayoutParams();
        if (params.width != target) {
            params.width = target;
            list.setLayoutParams(params);
        }
        boolean listOnly = screen == UiPanes.Screen.MORE;
        boolean moveFocus = !listOnly && !split && list.hasFocus();
        list.setVisibility(listOnly || split ? View.VISIBLE : View.GONE);
        detail.setVisibility(listOnly ? View.GONE : View.VISIBLE);
        if (moveFocus && !content.isInTouchMode())
            detail.requestFocus(View.FOCUS_FORWARD);
    }
}
