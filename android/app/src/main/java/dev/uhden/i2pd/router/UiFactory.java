/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: shared Material 3 view factory.
 *
 * The programmatic screens (torrents, address book and runtime admin)
 * build their rows in Java. Centralizing the touch-target, padding,
 * typography and state semantics here keeps them from drifting away
 * from the XML screens, which already use {@code @dimen/touch_target}
 * and logical (RTL-aware) padding.
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.content.DialogInterface;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.text.InputFilter;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;

import androidx.annotation.AttrRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.content.ContextCompat;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.Lifecycle;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.button.MaterialButtonGroup;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.loadingindicator.LoadingIndicator;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;
import com.google.android.material.textview.MaterialTextView;

import java.util.function.IntConsumer;

/*
 * Shared Material Views construction for programmatic screens. Callers
 * create and update these views on the Android main thread and retain
 * them only for the owning Fragment's view lifecycle.
 */
final class UiFactory {
    private UiFactory() {
    }

    // Activity results can arrive at STARTED, before onResume. A
    // stopped or state-saved fragment cannot open a new review.
    static boolean canPresent(Fragment owner) {
        return owner.isAdded() && !owner.isStateSaved()
                && owner.getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED);
    }

    /**
     * Keep an extra Unicode code point so a pasted value over the
     * protocol limit still fails validation. Ask the keyboard for
     * digits without installing a filter that rewrites pasted text.
     */
    static TextInputEditText technicalField(TextInputLayout box, int limit, boolean numeric) {
        // Material opts the container into autofill during construction.
        // Apply the same exclusion to the container and its input.
        box.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        var field = new TextInputEditText(box.getContext());
        field.setSingleLine(true);
        field.setSaveEnabled(false);
        field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            box.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
            field.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
        }
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        if (numeric)
            field.setRawInputType(InputType.TYPE_CLASS_NUMBER);
        field.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        field.setFilters(new InputFilter[] {new InputFilter.LengthFilter(limit + 2)});
        return field;
    }

    /** A labelled, bounded field container and its input. */
    record Field(TextInputLayout layout, TextInputEditText input) {}

    static Field field(Context context, @StringRes int hint, int limit, boolean numeric) {
        return field(context, context.getString(hint), limit, numeric);
    }

    static Field field(Context context, CharSequence hint, int limit, boolean numeric) {
        TextInputLayout layout = new TextInputLayout(context);
        layout.setHint(hint);
        var input = technicalField(layout, limit, numeric);
        layout.addView(input);
        return new Field(layout, input);
    }

    /** Show an inline field error without changing the submitted value. */
    static void setFieldError(Field field, @Nullable CharSequence message) {
        if (field != null)
            field.layout().setError(message);
    }

    static void clearFieldError(Field field) {
        setFieldError(field, null);
    }

    /**
     * Single-choice buttons inside a real MaterialButtonGroup. The group
     * lays out the controls and tracks selection; a checked-state stroke,
     * shape change and check icon keep the choice visible without relying
     * on color alone, while reduced motion disables the size-change spring.
     */
    record ChoiceGroup(MaterialButtonGroup group, MaterialButton[] buttons) {}

    private static void showChoiceCheck(MaterialButton button, boolean checked) {
        if (checked)
            button.setIconResource(R.drawable.ic_check);
        else
            button.setIcon(null);
    }

    static ChoiceGroup choiceGroup(
            Context context, CharSequence[] labels, int selected, @Nullable IntConsumer onSelected) {
        MaterialButtonGroup group = new MaterialButtonGroup(context);
        group.setOrientation(LinearLayout.VERTICAL);
        MaterialButton[] buttons = new MaterialButton[labels.length];
        int checked = labels.length == 0 ? -1 : Math.max(0, Math.min(selected, labels.length - 1));
        int[] current = {checked};
        for (int i = 0; i < labels.length; ++i) {
            MaterialButton button = outlinedButton(context);
            button.setText(labels[i]);
            button.setCheckable(true);
            button.setChecked(i == checked);
            showChoiceCheck(button, i == checked);
            final int index = i;
            button.setOnClickListener(view -> {
                if (current[0] == index) {
                    button.setChecked(true);
                    showChoiceCheck(button, true);
                    return;
                }
                current[0] = index;
                for (int j = 0; j < buttons.length; ++j)
                    if (buttons[j] != null) {
                        buttons[j].setChecked(j == index);
                        showChoiceCheck(buttons[j], j == index);
                    }
                if (onSelected != null)
                    onSelected.accept(index);
            });
            buttons[i] = button;
            button.setLayoutParams(new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            group.addView(button);
        }
        return new ChoiceGroup(group, buttons);
    }

    // Whitespace at the cutoff must not turn a truncated prefix into
    // a valid target. Leave overlong text intact for the caller's check.
    static String trimmed(String text, int limit) {
        if (text == null)
            return "";
        return text.length() > limit ? text : text.trim();
    }

    // AppCompat posts button clicks to the main queue. A dismissal
    // can win before that callback, even within the same view session.
    @Nullable
    private static DialogInterface.OnClickListener visible(
            @Nullable DialogInterface.OnClickListener action) {
        if (action == null)
            return null;
        return (source, which) -> {
            if (source instanceof android.app.Dialog dialog && dialog.isShowing())
                action.onClick(source, which);
        };
    }

    /**
     * Builders for address book and administration reviews. Their
     * owners still check the view token, apply the window policy and
     * register the window before showing it.
     */
    static MaterialAlertDialogBuilder review(Context context) {
        return new MaterialAlertDialogBuilder(context) {
            @NonNull
            @Override
            public MaterialAlertDialogBuilder setPositiveButton(
                    @StringRes int id, @Nullable DialogInterface.OnClickListener action) {
                return super.setPositiveButton(id, visible(action));
            }

            @NonNull
            @Override
            public MaterialAlertDialogBuilder setPositiveButton(@Nullable CharSequence text,
                    @Nullable DialogInterface.OnClickListener action) {
                return super.setPositiveButton(text, visible(action));
            }

            @NonNull
            @Override
            public MaterialAlertDialogBuilder setNeutralButton(
                    @StringRes int id, @Nullable DialogInterface.OnClickListener action) {
                return super.setNeutralButton(id, visible(action));
            }

            @NonNull
            @Override
            public MaterialAlertDialogBuilder setItems(@Nullable CharSequence[] items,
                    @Nullable DialogInterface.OnClickListener action) {
                return super.setItems(items, visible(action));
            }

            @NonNull
            @Override
            public MaterialAlertDialogBuilder setSingleChoiceItems(@Nullable CharSequence[] items,
                    int selected, @Nullable DialogInterface.OnClickListener action) {
                return super.setSingleChoiceItems(items, selected, visible(action));
            }
        };
    }

    /** Apply capture policy to both create() and the builder's convenience show(). */
    static MaterialAlertDialogBuilder dialog(Context context) {
        return new MaterialAlertDialogBuilder(context) {
            @Override
            public androidx.appcompat.app.AlertDialog create() {
                var dialog = super.create();
                UiAppearance.protect(dialog);
                return dialog;
            }
        };
    }

    /*
     * Scroll container plus its centred, width-capped column. The
     * programmatic screens previously duplicated this block with a
     * hard-coded 16dp inset and no width cap, so they stretched edge to
     * edge on a tablet while the XML screens did not.
     */
    record Column(ScrollView scroll, LinearLayout content) {}

    static Column scrollingColumn(Context context) {
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        scroll.setSmoothScrollingEnabled(UiAppearance.motionEnabled(context));
        LinearLayout content = new MaxWidthLinearLayout(context);
        content.setOrientation(LinearLayout.VERTICAL);
        int inset = context.getResources().getDimensionPixelSize(R.dimen.screen_padding);
        content.setPaddingRelative(inset, inset, inset,
                context.getResources().getDimensionPixelSize(R.dimen.screen_padding_bottom));
        scroll.addView(content,
                new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL));
        return new Column(scroll, content);
    }

    /** A single high-emphasis action for a screen or task. */
    static MaterialButton primaryButton(Context context) {
        return button(context, com.google.android.material.R.attr.materialButtonStyle);
    }

    /** Tonal controls for repeated actions and multi-line rows. */
    static MaterialButton button(Context context) {
        return button(context, com.google.android.material.R.attr.materialButtonTonalStyle);
    }

    static MaterialButton outlinedButton(Context context) {
        return button(context, com.google.android.material.R.attr.materialButtonOutlinedStyle);
    }

    static MaterialButton textButton(Context context) {
        return button(context, androidx.appcompat.R.attr.borderlessButtonStyle);
    }

    /** Destructive filled action using the theme's error and on-error roles. */
    static MaterialButton dangerButton(Context context) {
        MaterialButton button = primaryButton(context);
        applyDanger(button, false);
        return button;
    }

    /** Destructive tonal action using error-container roles. */
    static MaterialButton dangerTonalButton(Context context) {
        MaterialButton button = button(context);
        applyDanger(button, true);
        return button;
    }

    /** Destructive outlined action for secondary/destructive rows. */
    static MaterialButton dangerOutlinedButton(Context context) {
        MaterialButton button = outlinedButton(context);
        Context styled = button.getContext();
        var text = ContextCompat.getColorStateList(
                styled, R.color.danger_outlined_button_text);
        button.setTextColor(text);
        button.setIconTint(text);
        button.setStrokeColor(ContextCompat.getColorStateList(
                styled, R.color.danger_outlined_button_stroke));
        return button;
    }

    private static void applyDanger(MaterialButton button, boolean tonal) {
        Context context = button.getContext();
        button.setBackgroundTintList(ContextCompat.getColorStateList(context,
                tonal ? R.color.danger_tonal_button_background
                      : R.color.danger_button_background));
        var text = ContextCompat.getColorStateList(context,
                tonal ? R.color.danger_tonal_button_text : R.color.danger_button_text);
        button.setTextColor(text);
        button.setIconTint(text);
        button.setStrokeColor(ContextCompat.getColorStateList(context,
                tonal ? R.color.danger_tonal_button_stroke : R.color.danger_button_stroke));
    }

    // Let the same theme attributes supply shape, state colors, typography
    // and logical padding in XML and Java. Fixed radii mask pressed shapes.
    private static MaterialButton button(Context context, @AttrRes int style) {
        MaterialButton button = new MaterialButton(context, null, style);
        int target = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
        button.setMinHeight(Math.max(target, button.getMinHeight()));
        button.setMinWidth(Math.max(target, button.getMinWidth()));
        button.setSingleLine(false);
        button.setEllipsize(null);
        return button;
    }

    static MaterialTextView heading(Context context, CharSequence title) {
        var heading = new MaterialTextView(context);
        heading.setTextAppearance(R.style.TextAppearance_OpenI2Pd_SectionTitle);
        heading.setAccessibilityHeading(true);
        heading.setText(title);
        heading.setPaddingRelative(0, 0, 0,
                context.getResources().getDimensionPixelSize(R.dimen.margin_small));
        return heading;
    }

    /** A section heading with leading vertical separation from the previous block. */
    static MaterialTextView sectionHeading(Context context, CharSequence title) {
        var heading = heading(context, title);
        int top = context.getResources().getDimensionPixelSize(R.dimen.section_spacing);
        heading.setPaddingRelative(0, top, 0,
                context.getResources().getDimensionPixelSize(R.dimen.margin_small));
        return heading;
    }

    static MaterialTextView body(Context context, CharSequence text) {
        var body = new MaterialTextView(context);
        body.setTextAppearance(R.style.TextAppearance_OpenI2Pd_Body);
        body.setText(text);
        return body;
    }

    /** Supporting copy uses the secondary text role without announcing updates. */
    static MaterialTextView supportingText(Context context, CharSequence text) {
        var supporting = new MaterialTextView(context);
        supporting.setTextAppearance(R.style.TextAppearance_OpenI2Pd_Supporting);
        supporting.setText(text);
        return supporting;
    }

    /** Inline error copy using the theme's error foreground role. */
    static MaterialTextView errorText(Context context, CharSequence text) {
        var error = new MaterialTextView(context);
        error.setTextAppearance(R.style.TextAppearance_OpenI2Pd_Error);
        error.setText(text);
        return error;
    }

    /** Polite live-region status text for programmatic screens. */
    static MaterialTextView statusText(Context context, CharSequence text) {
        var status = new MaterialTextView(context);
        status.setTextAppearance(R.style.TextAppearance_OpenI2Pd_Body);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setText(text);
        return status;
    }

    static MaterialTextView emptyState(Context context, CharSequence text) {
        return emptyState(context, text, 0);
    }

    /** Empty state with a decorative leading icon; the message stays authoritative. */
    static MaterialTextView emptyState(
            Context context, CharSequence text, @DrawableRes int iconRes) {
        var empty = new MaterialTextView(context);
        empty.setTextAppearance(R.style.TextAppearance_OpenI2Pd_EmptyState);
        empty.setGravity(Gravity.CENTER);
        int inset = context.getResources().getDimensionPixelSize(R.dimen.margin_medium);
        empty.setPaddingRelative(inset, inset, inset, inset);
        empty.setScreenReaderFocusable(true);
        if (iconRes != 0) {
            Drawable icon = AppCompatResources.getDrawable(context, iconRes);
            if (icon != null) {
                Drawable tinted = DrawableCompat.wrap(icon.mutate());
                DrawableCompat.setTint(tinted,
                        MaterialColors.getColor(context,
                                com.google.android.material.R.attr.colorOnSurfaceVariant,
                                ContextCompat.getColor(
                                        context, R.color.brand_on_surface_variant)));
                int iconSize =
                        context.getResources().getDimensionPixelSize(R.dimen.empty_state_icon_size);
                tinted.setBounds(0, 0, iconSize, iconSize);
                empty.setCompoundDrawablesRelative(null, tinted, null, null);
                empty.setCompoundDrawablePadding(
                        context.getResources().getDimensionPixelSize(R.dimen.margin_small));
            }
        }
        empty.setText(text);
        return empty;
    }

    /**
     * Progress row with an accessible text label. Reduced-motion users
     * keep the loading text without an indeterminate animation.
     */
    static LinearLayout loadingRow(Context context, CharSequence message) {
        LinearLayout row = new LinearLayout(context);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int size = context.getResources().getDimensionPixelSize(R.dimen.progress_indicator_size);
        LoadingIndicator progress = new LoadingIndicator(context);
        progress.setIndicatorSize(size);
        progress.setContainerWidth(size);
        progress.setContainerHeight(size);
        progress.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        progress.setVisibility(UiAppearance.motionEnabled(context) ? View.VISIBLE : View.GONE);
        LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(size, size);
        progressParams.setMarginEnd(
                context.getResources().getDimensionPixelSize(R.dimen.margin_small));
        row.addView(progress, progressParams);
        var text = statusText(context, message);
        text.setLayoutParams(
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        row.addView(text);
        return row;
    }

    /** The caller supplies one child and owns its individual actions. */
    static MaterialCardView card(Context context) {
        var card = new MaterialCardView(context);
        int inset = context.getResources().getDimensionPixelSize(R.dimen.card_content_padding);
        card.setContentPadding(inset, inset, inset, inset);
        return card;
    }

    /*
     * A multi-line row exposes its localized summary once. A state
     * description would be a second announcement of the same words.
     */
    static void applyRowSemantics(View view, CharSequence description) {
        view.setContentDescription(description);
        view.setScreenReaderFocusable(true);
    }
}
