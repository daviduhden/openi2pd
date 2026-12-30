/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TrafficChartView.
 *
 * Custom view with a fixed projection buffer for download and
 * upload rates. It draws the grid plus a solid download and dashed
 * upload series with theme colors, so the two remain distinguishable
 * without relying on hue, and never calls native code or performs I/O.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.util.AttributeSet;
import android.view.View;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.core.content.ContextCompat;

import com.google.android.material.color.MaterialColors;

/**
 * Compact, allocation-bounded traffic chart.
 *
 * <p>The view takes a copy of one bounded live window or archive page.
 * It never calls native code or performs I/O. Drawing is a canvas pass
 * over at most {@link #MAX_SAMPLES} points, independent of uptime.</p>
 */
public class TrafficChartView extends View {
    public static final int MAX_SAMPLES = TrafficWindow.POINTS;
    private final TrafficWindow window = new TrafficWindow();

    private final Paint gridPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint downloadPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint uploadPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint downloadFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint uploadFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path downloadPath = new Path();
    private final Path uploadPath = new Path();
    private final Path downloadFillPath = new Path();
    private final Path uploadFillPath = new Path();
    private final float density;

    public TrafficChartView(Context context) {
        this(context, null);
    }

    public TrafficChartView(Context context, @Nullable AttributeSet attrs) {
        this(context, attrs, 0);
    }

    public TrafficChartView(Context context, @Nullable AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        density = getResources().getDisplayMetrics().density;
        setSaveEnabled(false);
        setWillNotDraw(false);
        configurePaints();
    }

    private void configurePaints() {
        int gridColor = MaterialColors.getColor(this,
                com.google.android.material.R.attr.colorOutlineVariant,
                ContextCompat.getColor(getContext(), R.color.chart_grid));
        int downloadColor = MaterialColors.getColor(this, androidx.appcompat.R.attr.colorPrimary,
                ContextCompat.getColor(getContext(), R.color.chart_download));
        int uploadColor = MaterialColors.getColor(this,
                com.google.android.material.R.attr.colorSecondary,
                ContextCompat.getColor(getContext(), R.color.chart_upload));

        gridPaint.setColor(gridColor);
        gridPaint.setStyle(Paint.Style.STROKE);
        gridPaint.setStrokeWidth(dp(1f));

        downloadPaint.setColor(downloadColor);
        downloadPaint.setStyle(Paint.Style.STROKE);
        downloadPaint.setStrokeWidth(dp(2f));
        downloadPaint.setStrokeCap(Paint.Cap.ROUND);
        downloadPaint.setStrokeJoin(Paint.Join.ROUND);

        uploadPaint.setColor(uploadColor);
        uploadPaint.setStyle(Paint.Style.STROKE);
        uploadPaint.setStrokeWidth(dp(2f));
        uploadPaint.setStrokeCap(Paint.Cap.ROUND);
        uploadPaint.setStrokeJoin(Paint.Join.ROUND);
        // A dashed upload line keeps the two series distinguishable
        // without relying on color alone (grayscale, color-vision
        // deficiency).
        uploadPaint.setPathEffect(new DashPathEffect(new float[] {dp(6f), dp(4f)}, 0f));

        downloadFillPaint.setColor(downloadColor);
        downloadFillPaint.setStyle(Paint.Style.FILL);
        downloadFillPaint.setAlpha(38);

        uploadFillPaint.setColor(uploadColor);
        uploadFillPaint.setStyle(Paint.Style.FILL);
        uploadFillPaint.setAlpha(26);
    }

    /** Drop the displayed series when a status snapshot becomes unavailable. */
    public void clear() {
        setContentDescription(null);
        if (window.size == 0)
            return;
        window.begin(0);
        invalidate();
    }

    /** Replace a complete page, preserving missing samples as gaps. */
    TrafficWindow showPage(long[] received, long[] sent) {
        long previous = window.peak();
        window.page(received, sent);
        return refresh(previous);
    }

    /** A partial live window leaves the unobserved past empty. */
    TrafficWindow showLive(LiveTrafficHistory history, TrafficWindow.Range range) {
        long previous = window.peak();
        history.project(range, window);
        return refresh(previous);
    }

    /** A repeated observer delivery does not invalidate an identical plot. */
    private TrafficWindow refresh(long previousPeak) {
        if (window.changed || previousPeak != window.peak())
            invalidate();
        return window;
    }

    /** Count time slots, including gaps between observed samples. */
    public int getSampleCount() {
        return window.size;
    }

    /** Return a negative value when the page contains no measured rate. */
    public long getPeakBytesPerSecond() {
        return window.peak();
    }

    String rate(long value) {
        return value < 0 ? getContext().getString(R.string.value_unknown)
                         : UiFormat.rate(getContext(), value);
    }

    /** Text alternative based on the same raw observations as the displayed series. */
    String summary(boolean download, int expected) {
        var stats = (download ? window.down : window.up).observed;
        var context = getContext();
        return context.getString(R.string.traffic_series_summary,
                context.getString(download ? R.string.statistics_chart_download
                                           : R.string.statistics_chart_upload),
                rate(stats.mean()), rate(stats.peak), UiFormat.count(context, stats.count),
                UiFormat.count(context, expected));
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        super.onDraw(canvas);

        float margin = downloadPaint.getStrokeWidth();
        float left = getPaddingLeft() + margin;
        float top = getPaddingTop() + margin;
        float right = getWidth() - getPaddingRight() - margin;
        float bottom = getHeight() - getPaddingBottom() - margin;
        if (right <= left || bottom <= top) {
            return;
        }

        for (int line = 0; line <= 4; line++) {
            float y = top + (bottom - top) * line / 4f;
            canvas.drawLine(left, y, right, y, gridPaint);
        }

        if (window.size == 0) {
            return;
        }

        long maximum = Math.max(1L, window.peak());
        buildPath(
                downloadPath, downloadFillPath, window.down, maximum, left, top, right, bottom);
        buildPath(uploadPath, uploadFillPath, window.up, maximum, left, top, right, bottom);

        canvas.drawPath(downloadFillPath, downloadFillPaint);
        canvas.drawPath(uploadFillPath, uploadFillPaint);
        canvas.drawPath(downloadPath, downloadPaint);
        canvas.drawPath(uploadPath, uploadPaint);
    }

    private void buildPath(@NonNull Path line, @NonNull Path fill, TrafficWindow.Series series,
            long maximum, float left, float top, float right, float bottom) {
        line.reset();
        fill.reset();

        float plotWidth = right - left;
        float plotHeight = bottom - top;

        boolean open = false;
        float lastX = left;
        for (int point = 0; point < window.size; point++) {
            float x = window.size <= 1 ? right : left + plotWidth * point / (window.size - 1f);
            long value = series.means[point];
            // Even a single missing second breaks the line at both edges
            // of a partial point. Its measured mean is still a visible dot.
            if (!series.complete[point]) {
                if (open) {
                    fill.lineTo(lastX, bottom);
                    fill.close();
                }
                open = false;
                if (value < 0)
                    continue;
            }
            lastX = x;
            float ratio = (float) Math.min(1.0d, value / (double) maximum);
            float y = bottom - plotHeight * ratio;
            if (!open) {
                // An isolated sample is a point, never a full-width rate.
                line.moveTo(Math.max(left, x - 0.5f), y);
                line.lineTo(Math.min(right, x + 0.5f), y);
                if (!series.complete[point])
                    continue;
                open = true;
                fill.moveTo(x, bottom);
                fill.lineTo(x, y);
            } else {
                line.lineTo(x, y);
                fill.lineTo(x, y);
            }
        }
        if (open) {
            fill.lineTo(lastX, bottom);
            fill.close();
        }
    }

    @NonNull
    @Override
    public CharSequence getAccessibilityClassName() {
        return android.widget.ImageView.class.getName();
    }

    private float dp(float value) {
        return value * density;
    }
}
