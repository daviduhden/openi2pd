/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private mail form and session lifetime.
 */
package dev.uhden.i2pd.router;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.isAssignableFrom;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.textclassifier.TextClassifier;

import androidx.lifecycle.Lifecycle;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.textfield.TextInputEditText;

import java.util.concurrent.atomic.AtomicReference;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

/** Opens local reviews only. No submit, router start or document grant. */
@RunWith(AndroidJUnit4.class)
public final class MailLifecycleTest {
    @Before
    public void keepRouterStopped() {
        Context context = ApplicationProvider.getApplicationContext();
        assertTrue(context.getSharedPreferences("router_state", Context.MODE_PRIVATE).edit()
                        .putBoolean("should_run", false)
                        .putString("run_phase", "stopped")
                        .commit());
        assertTrue(context.getSharedPreferences(SetupPolicy.PRESENTATION_PREFERENCES,
                        Context.MODE_PRIVATE).edit()
                        .remove("pending_autostart")
                        .putInt(SetupPolicy.PREF_SETUP_VERSION, SetupPolicy.CURRENT_SETUP_VERSION)
                        .commit());
        var automation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        if (Build.VERSION.SDK_INT >= 33)
            automation.grantRuntimePermission(
                    context.getPackageName(), Manifest.permission.POST_NOTIFICATIONS);
        if (Build.VERSION.SDK_INT >= 37)
            automation.grantRuntimePermission(
                    context.getPackageName(), "android.permission.ACCESS_LOCAL_NETWORK");
    }

    private static <T extends View> T find(View root, Class<T> type, String label) {
        if (root.getVisibility() != View.VISIBLE)
            return null;
        if (type.isInstance(root)) {
            CharSequence actual = root instanceof TextInputEditText input
                    ? input.getHint() : ((MaterialButton) root).getText();
            if (label.equals(String.valueOf(actual)))
                return type.cast(root);
        }
        if (root instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); ++i) {
                var match = find(group.getChildAt(i), type, label);
                if (match != null)
                    return match;
            }
        }
        return null;
    }

    private static void tap(View root, int id) {
        var button = find(root, MaterialButton.class, root.getContext().getString(id));
        assertNotNull(button);
        assertTrue(button.isFocusable());
        assertTrue(button.performClick());
    }

    private static TextInputEditText input(View root, int id) {
        var field = find(root, TextInputEditText.class, root.getContext().getString(id));
        assertNotNull(field);
        assertFalse(field.isSaveEnabled());
        assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                field.getImportantForAutofill());
        assertTrue((field.getImeOptions() & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0);
        assertTrue(field.getTextClassifier() == TextClassifier.NO_OP);
        return field;
    }

    private static View welcome(MainActivity activity, MailFragment mail) {
        activity.getSupportFragmentManager().beginTransaction()
                .replace(R.id.fragment_container, mail, "mail-private").commitNow();
        assertTrue((activity.getWindow().getAttributes().flags
                & WindowManager.LayoutParams.FLAG_SECURE) != 0);
        View root = mail.requireView();
        assertFalse(root.isSaveEnabled());
        assertNotNull(root.findViewById(R.id.mail_tunnels));
        assertNotNull(root.findViewById(R.id.mail_begin));
        assertSame(root.findViewById(R.id.mail_tunnels),
                find(root, MaterialButton.class, activity.getString(R.string.app_mail_routes)));
        assertSame(root.findViewById(R.id.mail_begin),
                find(root, MaterialButton.class, activity.getString(R.string.mail_enable)));
        return root;
    }

    private static View open(MainActivity activity, MailFragment mail) {
        View root = welcome(activity, mail);
        tap(root, R.string.mail_enable);
        input(root, R.string.mail_account).setText("fixture");
        tap(root, R.string.mail_open);
        return root;
    }

    @Test
    public void unopenedAccountAndOldButtonsRetireWithTheirView() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var mail = new MailFragment();
                var window = activity.getWindow();
                int secure = WindowManager.LayoutParams.FLAG_SECURE;
                int original = window.getAttributes().flags & secure;
                View root = welcome(activity, mail);
                View begin = root.findViewById(R.id.mail_begin);
                assertNotNull(begin);
                assertTrue(begin.performClick());
                var field = input(root, R.string.mail_account);
                field.setText("fixture");
                var manager = activity.getSupportFragmentManager();
                manager.beginTransaction().detach(mail).commitNow();
                assertEquals(0, field.length());
                assertEquals(original, window.getAttributes().flags & secure);
                manager.beginTransaction().attach(mail).commitNow();
                assertTrue(begin.performClick());
                assertNotNull(mail.requireView().findViewById(R.id.mail_begin));
                assertTrue((window.getAttributes().flags & secure) != 0);
            });
        }
    }

    @Test
    public void draftsMoveIntoAnEmptyEditorAndRetireWithTheView() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var mail = new MailFragment();
                View root = open(activity, mail);
                tap(root, R.string.mail_compose);
                var body = input(root, R.string.mail_body);
                var blind = input(root, R.string.mail_bcc);
                input(root, R.string.mail_subject).setText("synthetic");
                body.setText("text");
                blind.setText("other");
                tap(root, R.string.mail_save_draft);
                assertEquals(0, body.length());
                assertEquals(0, blind.length());
                var draft = find(root, MaterialButton.class,
                        activity.getString(R.string.mail_draft, 1, "synthetic"));
                assertNotNull(draft);
                assertTrue(draft.performClick());
                assertEquals(4, body.length());
                assertEquals(5, blind.length());
                var manager = activity.getSupportFragmentManager();
                manager.beginTransaction().detach(mail).commitNow();
                assertEquals(0, body.length());
                assertEquals(0, blind.length());
                manager.beginTransaction().attach(mail).commitNow();
                assertNotNull(find(mail.requireView(), MaterialButton.class,
                        activity.getString(R.string.mail_enable)));
            });
        }
    }

    @Test
    public void freeingOneSlotKeepsTheUnsavedDraft() {
        var owner = new AtomicReference<MailFragment>();
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var mail = new MailFragment();
                owner.set(mail);
                View root = open(activity, mail);
                for (int i = 0; i < MailDraft.CAPACITY; ++i) {
                    tap(root, R.string.mail_compose);
                    input(root, R.string.mail_subject).setText("draft " + i);
                    tap(root, R.string.mail_save_draft);
                }
                tap(root, R.string.mail_compose);
                var subject = input(root, R.string.mail_subject);
                subject.setText("pending");
                tap(root, R.string.mail_save_draft);
                assertEquals(7, subject.length());
                tap(root, R.string.mail_drafts);
                var remove = find(root, MaterialButton.class,
                        activity.getString(R.string.mail_discard_saved, 1));
                assertNotNull(remove);
                assertTrue(remove.performClick());
            });
            onView(withId(android.R.id.button1)).inRoot(isDialog()).perform(click());
            scenario.onActivity(activity -> {
                View root = owner.get().requireView();
                tap(root, R.string.mail_compose);
                var subject = input(root, R.string.mail_subject);
                assertEquals(7, subject.length());
                tap(root, R.string.mail_save_draft);
                assertEquals(0, subject.length());
                assertNotNull(find(root, MaterialButton.class, activity.getString(
                        R.string.mail_draft, MailDraft.CAPACITY, "pending")));
            });
        }
    }

    @Test
    public void stoppingRevokesTheSecurePasswordWindowWithoutSubmitting() {
        var field = new AtomicReference<TextInputEditText>();
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> tap(open(activity, new MailFragment()), R.string.mail_read));
            onView(isAssignableFrom(TextInputEditText.class)).inRoot(isDialog()).check((view, error) -> {
                assertNotNull(view);
                var secret = (TextInputEditText) view;
                var params = (WindowManager.LayoutParams) secret.getRootView().getLayoutParams();
                assertTrue((params.flags & WindowManager.LayoutParams.FLAG_SECURE) != 0);
                assertFalse(secret.isSaveEnabled());
                assertFalse(secret.isLongClickable());
                secret.setText(new char[] {'x'}, 0, 1);
                field.set(secret);
            });
            scenario.moveToState(Lifecycle.State.CREATED);
            InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
                assertEquals(0, field.get().length());
                assertFalse(field.get().isAttachedToWindow());
            });
        }
    }
}
