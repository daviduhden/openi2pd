/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: deterministic 3x3 identicon Canvas view.
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

/*
 * Draws only validated RuntimeAdminPolicy.IdentityIcon records with
 * local Paint/Path/Canvas primitives. The geometry follows the native
 * renderer's 60x60 view-box: 3x3 blocks, per-block inversion, optional
 * complementary outline and grid coordinates 0..4. No embedded
 * browser, vector document, markup or remote image is used. The side
 * is capped to five touch targets and scaled down to the available
 * width.
 */
final class IdenticonView extends View {
    private static final float VIEW_BOX = 60f;
    private static final float BLOCK = 20f;
    private static final float UNIT = 5f;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint outline = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private RuntimeAdminPolicy.IdentityIcon icon;

    IdenticonView(Context context) {
        super(context);
        fill.setStyle(Paint.Style.FILL);
        outline.setStyle(Paint.Style.STROKE);
        outline.setStrokeWidth(1f);
        outline.setStrokeJoin(Paint.Join.MITER);
        outline.setStrokeCap(Paint.Cap.BUTT);
    }

    void setIcon(RuntimeAdminPolicy.IdentityIcon value) {
        icon = value;
        invalidate();
    }

    private int preferredSide() {
        return getResources().getDimensionPixelSize(R.dimen.touch_target) * 5;
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int desired = preferredSide();
        setMeasuredDimension(
                resolveSize(desired, widthMeasureSpec), resolveSize(desired, heightMeasureSpec));
    }

    private static int opaque(int rgb) {
        return 0xff000000 | (rgb & 0x00ffffff);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (icon == null || icon.patches().size() != 9)
            return;
        int side = Math.min(Math.min(getWidth(), getHeight()), preferredSide());
        if (side <= 0)
            return;
        float scale = side / VIEW_BOX;
        float left = (getWidth() - side) / 2f;
        float top = (getHeight() - side) / 2f;
        canvas.save();
        canvas.translate(left, top);
        canvas.scale(scale, scale);
        fill.setColor(opaque(icon.background()));
        canvas.drawRect(0f, 0f, VIEW_BOX, VIEW_BOX, fill);
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                var patch = icon.patches().get(row * 3 + column);
                float originX = column * BLOCK;
                float originY = row * BLOCK;
                int background = patch.invert() ? icon.foreground() : icon.background();
                int foreground = patch.invert() ? icon.background() : icon.foreground();
                fill.setColor(opaque(background));
                canvas.drawRect(originX, originY, originX + BLOCK, originY + BLOCK, fill);
                path.reset();
                for (int i = 0; i < patch.vertices().size(); ++i) {
                    var point = patch.vertices().get(i);
                    float x = originX + point.x() * UNIT;
                    float y = originY + point.y() * UNIT;
                    if (i == 0)
                        path.moveTo(x, y);
                    else
                        path.lineTo(x, y);
                }
                path.close();
                if (patch.stroked()) {
                    outline.setColor(opaque(icon.strokeColor()));
                    canvas.drawPath(path, outline);
                }
                fill.setColor(opaque(foreground));
                canvas.drawPath(path, fill);
            }
        }
        canvas.restore();
    }
}
