/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: activity appearance and screen capture preferences.
 */
package dev.uhden.i2pd.router;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.SharedPreferences;
import android.view.WindowManager;

import androidx.appcompat.app.AppCompatDelegate;

import com.google.android.material.color.DynamicColors;

import java.util.IdentityHashMap;
import java.util.Map;

/**
 * UI-process preferences. They belong to the presentation file, independent
 * of the router configuration, run state and first-run marker. Apply only
 * the requested resources to each new activity before inflating its views.
 */
final class UiAppearance {
    static final String THEME = "ui_theme";
    static final String DYNAMIC = "ui_dynamic_colors";
    static final String CONTRAST = "ui_high_contrast";
    static final String REDUCE_MOTION = "ui_reduce_motion";
    static final String PROTECT = "ui_protect_screen";

    private UiAppearance() {
    }

    enum Theme {
        SYSTEM("system"), LIGHT("light"), DARK("dark"), OLED("oled");

        final String key;

        Theme(String key) {
            this.key = key;
        }

        void apply(AppCompatDelegate delegate) {
            switch (this) {
            case SYSTEM -> delegate.setLocalNightMode(AppCompatDelegate.MODE_NIGHT_FOLLOW_SYSTEM);
            case LIGHT -> delegate.setLocalNightMode(AppCompatDelegate.MODE_NIGHT_NO);
            case DARK, OLED -> delegate.setLocalNightMode(AppCompatDelegate.MODE_NIGHT_YES);
            }
        }

        static Theme from(Object stored) {
            for (var theme : values())
                if (theme.key.equals(stored))
                    return theme;
            return SYSTEM;
        }
    }

    record Choices(Theme theme, boolean dynamic, boolean contrast, boolean reduceMotion,
            boolean protect) {
        static Choices from(Map<String, ?> values) {
            // Honor an existing motion or capture restriction even if its type is damaged.
            return new Choices(Theme.from(values.get(THEME)), Boolean.TRUE.equals(values.get(DYNAMIC)),
                    Boolean.TRUE.equals(values.get(CONTRAST)),
                    values.containsKey(REDUCE_MOTION) && !Boolean.FALSE.equals(values.get(REDUCE_MOTION)),
                    values.containsKey(PROTECT) && !Boolean.FALSE.equals(values.get(PROTECT)));
        }

        boolean useDynamic(boolean available) {
            return dynamic && available && !contrast;
        }

        boolean motionEnabled(boolean systemEnabled) {
            return systemEnabled && !reduceMotion;
        }
    }

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences(SetupPolicy.PRESENTATION_PREFERENCES,
                Context.MODE_PRIVATE);
    }

    static Choices read(Context context) {
        return Choices.from(preferences(context).getAll());
    }

    static void prepare(MainActivity activity) {
        var choices = read(activity);
        var theme = activity.getTheme();
        if (choices.contrast()) {
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_HighContrast, true);
        } else if (choices.useDynamic(DynamicColors.isDynamicColorAvailable())) {
            DynamicColors.applyToActivityIfAvailable(activity);
            // Keep the primary action and identity surface recognizable. Secondary
            // controls and the rest of the surface palette follow the wallpaper.
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_BrandAccent, true);
        }
        if (choices.theme() == Theme.OLED)
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_Oled, true);
        if (!choices.motionEnabled(ValueAnimator.areAnimatorsEnabled()))
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_ReducedMotion, true);
    }

    // Read one cached value when an action or a new window needs it.
    private static boolean restricted(Context context, String key) {
        try {
            return preferences(context).getBoolean(key, false);
        } catch (ClassCastException malformed) {
            return true;
        }
    }

    static boolean motionEnabled(Context context) {
        return ValueAnimator.areAnimatorsEnabled() && !restricted(context, REDUCE_MOTION);
    }

    static boolean protectedScreen(Context context) {
        return restricted(context, PROTECT);
    }

    static void protect(MainActivity activity) {
        if (protectedScreen(activity))
            activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
    }

    // Outgoing and incoming fragments may share the activity window for
    // several frames. Each view holds one claim. Preserve a flag originally
    // set by the user or a different window policy when the last one leaves.
    static final class PrivateViews {
        private final IdentityHashMap<Object, Boolean> owners = new IdentityHashMap<>();
        private final boolean original;

        PrivateViews(boolean original) {
            this.original = original;
        }

        void acquire(Object owner) {
            owners.put(owner, Boolean.TRUE);
        }

        boolean release(Object owner) {
            return owners.remove(owner) != null && owners.isEmpty();
        }

        boolean mayClear(boolean preference) {
            return !original && !preference && owners.isEmpty();
        }
    }

    /** Claim an activity window on the main thread before rendering private content. */
    static void acquirePrivate(Activity activity, Object owner) {
        var window = activity.getWindow();
        var root = window.getDecorView();
        int flag = WindowManager.LayoutParams.FLAG_SECURE;
        var views = (PrivateViews) root.getTag(R.id.private_views);
        if (views == null) {
            views = new PrivateViews((window.getAttributes().flags & flag) != 0);
            root.setTag(R.id.private_views, views);
        }
        views.acquire(owner);
        window.addFlags(flag);
    }

    /** Release the same owner when its fragment view is destroyed. */
    static void releasePrivate(Activity activity, Object owner) {
        var window = activity.getWindow();
        var root = window.getDecorView();
        var views = (PrivateViews) root.getTag(R.id.private_views);
        if (views == null || !views.release(owner))
            return;
        root.setTag(R.id.private_views, null);
        if (views.mayClear(protectedScreen(activity)))
            window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE);
    }

    // Material wraps the host in one or more themed contexts. A feature such
    // as Mail can protect that host independently of the global preference.
    private static boolean secureHost(Context context) {
        while (context instanceof ContextWrapper wrapper) {
            if (context instanceof Activity activity)
                return (activity.getWindow().getAttributes().flags
                        & WindowManager.LayoutParams.FLAG_SECURE) != 0;
            context = wrapper.getBaseContext();
        }
        return false;
    }

    /** A dialog owns a separate window. Apply policy before its first frame. */
    static void protect(Dialog dialog) {
        if (protectedScreen(dialog.getContext()) || secureHost(dialog.getContext()))
            java.util.Objects.requireNonNull(dialog.getWindow())
                    .addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        if (!motionEnabled(dialog.getContext()))
            java.util.Objects.requireNonNull(dialog.getWindow()).setWindowAnimations(0);
    }

    static boolean changeTheme(MainActivity activity, Object value) {
        var next = Theme.from(value);
        if (!next.key.equals(value))
            return false;
        var previous = read(activity).theme();
        if (previous != next) {
            preferences(activity).edit().putString(THEME, next.key).apply();
            // Dark and OLED share a night configuration. A change of overlay
            // alone will not make AppCompat recreate the existing views.
            if (previous == Theme.OLED || next == Theme.OLED)
                activity.recreate();
            else
                next.apply(activity.getDelegate());
        }
        return true;
    }

    static boolean changeSwitch(MainActivity activity, String key, Object value) {
        if (!(value instanceof Boolean enabled))
            return false;
        var old = read(activity);
        boolean previous;
        switch (key) {
        case DYNAMIC -> {
            if (old.contrast() || !DynamicColors.isDynamicColorAvailable())
                return false;
            previous = old.dynamic();
        }
        case CONTRAST -> previous = old.contrast();
        case REDUCE_MOTION -> previous = old.reduceMotion();
        case PROTECT -> previous = old.protect();
        default -> {
            return false;
        }
        }
        if (enabled == previous)
            return true;
        preferences(activity).edit().putBoolean(key, enabled).apply();
        if (PROTECT.equals(key) && enabled) {
            protect(activity);
        } else {
            // Replace the window when opting out. Never clear a flag owned
            // by another screen or by a policy outside this preference.
            activity.recreate();
        }
        return true;
    }
}
