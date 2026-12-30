/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: responsive grid for bounded groups of cards or actions.
 */
package dev.uhden.i2pd.router;

import android.content.Context;
import android.util.AttributeSet;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;

/**
 * Places visible children in reading order without reparenting them.
 * The available width comes from the pane after rail and inset layout.
 * A scaled text measure gives translated labels more room at larger
 * font sizes. Every row takes the height of its tallest wrapped child.
 *
 * <p>Use in a vertically scrolling column for small sets of views. This
 * container supplies the gaps and child widths. Child order remains the
 * logical keyboard and accessibility order across resize and edits.</p>
 */
public final class AdaptiveGrid extends ViewGroup {
    private final int gap;
    private final int minimumCell;
    private int columns = 1;

    public AdaptiveGrid(Context context, AttributeSet attrs) {
        super(context, attrs);
        gap = getResources().getDimensionPixelSize(R.dimen.margin_small);
        float body = TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_SP, 16f, getResources().getDisplayMetrics());
        var attributes = context.obtainStyledAttributes(attrs, R.styleable.AdaptiveGrid);
        try {
            int minimum = attributes.getDimensionPixelSize(
                    R.styleable.AdaptiveGrid_minimumPaneWidth, 0);
            // A whole panel needs room for legends and actions at 200% font scale.
            int textWidth = Math.round((minimum > 0 ? 14f : 9.5f) * body);
            minimumCell = Math.max(1, Math.max(minimum, textWidth));
        } finally {
            attributes.recycle();
        }
    }

    @Override
    protected LayoutParams generateDefaultLayoutParams() {
        return new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
    }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        int padding = getPaddingLeft() + getPaddingRight();
        int width = MeasureSpec.getMode(widthSpec) == MeasureSpec.UNSPECIFIED
                ? minimumCell + padding
                : MeasureSpec.getSize(widthSpec);
        int available = Math.max(0, width - padding);
        columns = Math.max(1, Math.min(3, (available + gap) / (minimumCell + gap)));
        int height = getPaddingTop() + getPaddingBottom();
        boolean first = true;
        int next = 0;
        while (next < getChildCount()) {
            int begin = next;
            int cells = 0;
            while (next < getChildCount() && cells < columns) {
                if (getChildAt(next++).getVisibility() != GONE)
                    ++cells;
            }
            if (cells == 0)
                break;
            int cellWidth = (available - (cells - 1) * gap) / cells;
            int cellSpec = MeasureSpec.makeMeasureSpec(cellWidth, MeasureSpec.EXACTLY);
            int rowHeight = 0;
            for (int i = begin; i < next; ++i) {
                View child = getChildAt(i);
                if (child.getVisibility() == GONE)
                    continue;
                child.measure(cellSpec, MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                rowHeight = Math.max(rowHeight, child.getMeasuredHeight());
            }
            for (int i = begin; i < next; ++i) {
                View child = getChildAt(i);
                if (child.getVisibility() != GONE && child.getMeasuredHeight() != rowHeight)
                    child.measure(cellSpec,
                            MeasureSpec.makeMeasureSpec(rowHeight, MeasureSpec.EXACTLY));
            }
            height += rowHeight + (first ? 0 : gap);
            first = false;
        }
        setMeasuredDimension(resolveSize(width, widthSpec), resolveSize(height, heightSpec));
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        boolean rtl = getLayoutDirection() == LAYOUT_DIRECTION_RTL;
        int y = getPaddingTop();
        int cell = 0;
        for (int i = 0; i < getChildCount(); ++i) {
            View child = getChildAt(i);
            if (child.getVisibility() == GONE)
                continue;
            int width = child.getMeasuredWidth();
            int offset = cell * (width + gap);
            int x = rtl ? right - left - getPaddingRight() - offset - width
                        : getPaddingLeft() + offset;
            child.layout(x, y, x + width, y + child.getMeasuredHeight());
            if (++cell == columns) {
                y += child.getMeasuredHeight() + gap;
                cell = 0;
            }
        }
    }
}
