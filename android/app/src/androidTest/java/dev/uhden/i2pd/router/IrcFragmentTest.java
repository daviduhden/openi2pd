/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.os.SystemClock;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.textclassifier.TextClassifier;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

import androidx.lifecycle.Lifecycle;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import com.google.android.material.card.MaterialCardView;
import com.google.android.material.checkbox.MaterialCheckBox;
import com.google.android.material.navigation.NavigationBarView;
import com.google.android.material.textfield.TextInputLayout;

import java.io.IOException;
import java.nio.channels.SocketChannel;
import java.util.Arrays;
import java.util.Collections;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.Test;
import org.junit.runner.RunWith;

/** Synthetic UI only. These fixtures never connect to IRC or start a router. */
@RunWith(AndroidJUnit4.class)
public final class IrcFragmentTest {
    private static Context themed(String tag) {
        Context base = ApplicationProvider.getApplicationContext();
        var config = new Configuration(base.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(tag));
        config.fontScale = 2f;
        return new ContextThemeWrapper(
                base.createConfigurationContext(config), R.style.Theme_OpenI2Pd);
    }

    private static EditText field(View root, int id) {
        TextInputLayout box = root.findViewById(id);
        var edit = box.getEditText();
        assertNotNull(edit);
        assertFalse(edit.isSaveEnabled());
        assertFalse(edit.isSaveFromParentEnabled());
        assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                edit.getImportantForAutofill());
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            assertEquals(View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS,
                    edit.getImportantForContentCapture());
        assertTrue((edit.getImeOptions() & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) != 0);
        assertTrue((edit.getImeOptions() & EditorInfo.IME_FLAG_NO_EXTRACT_UI) != 0);
        assertSame(TextClassifier.NO_OP, edit.getTextClassifier());
        return edit;
    }

    private static void measure(View root, int widthDp) {
        float density = root.getResources().getDisplayMetrics().density;
        int width = Math.round(density * widthDp);
        int height = Math.round(density * 280);
        // The second pass observes the updated sidebar width.
        for (int pass = 0; pass < 2; ++pass) {
            root.requestLayout();
            root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, width, height);
        }
    }

    @Test
    @UiThreadTest
    public void translatedSetupValidatesTheRouteSeparatelyAndConsumesConsent() {
        Context english = themed("en");
        for (String tag : new String[] {"en", "es-ES", "ru-RU", "zh-CN"}) {
            var context = themed(tag);
            if (!tag.equals("en"))
                for (int id : new int[] {R.string.irc_title, R.string.irc_consent,
                             R.string.irc_privacy, R.string.irc_bad_route, R.string.irc_refused})
                    assertNotEquals(english.getString(id), context.getString(id));
            var form = new IrcForm(new FrameLayout(context));
            measure(form.root, 320);
            int touch = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
            for (int id : new int[] {R.id.irc_tunnel, R.id.irc_connect, R.id.irc_allow_plain}) {
                var button = form.root.findViewById(id);
                assertTrue(button.isFocusable());
                assertTrue(button.getMeasuredHeight() >= touch);
                assertTrue(button.getMeasuredWidth() >= touch);
            }
            assertNull(form.route());
            var destination = field(form.root, R.id.irc_destination);
            destination.setText("chat.example.i2p");
            assertEquals(new ApplicationRoute("irc", 16669, 6667, "chat.example.i2p"), form.route());
            var remote = field(form.root, R.id.irc_remote);
            remote.setText("０");
            assertNull(form.route());
            remote.setText("0");
            assertEquals(0, form.route().remote());
            var nick = field(form.root, R.id.irc_nick);
            nick.setText("Finch");
            var channel = field(form.root, R.id.irc_channel);
            channel.setText("#花园");
            MaterialCheckBox consent = form.root.findViewById(R.id.irc_allow_plain);
            assertFalse(consent.isChecked());
            consent.setChecked(true);
            int[] checks = {0};
            IrcForm.Connect probe = (route, alias, room, plain) -> {
                assertEquals(0, route.remote());
                assertEquals("Finch", alias);
                assertEquals("#花园", room);
                assertEquals(checks[0] == 0, plain);
                ++checks[0];
            };
            form.connect(probe);
            assertFalse(consent.isChecked());
            form.connect(probe);
            assertEquals(2, checks[0]);
            form.clear();
            assertEquals(0, nick.length() + channel.length() + destination.length());
        }
        assertEquals(english.getString(R.string.irc_privacy),
                themed("zh-Hant").getString(R.string.irc_privacy));
    }

    private static IrcClient.Snapshot snapshot(long selection, boolean refused) {
        return new IrcClient.Snapshot(selection, IrcClient.Phase.ONLINE, "Finch", "#garden",
                "Garden", false, Collections.singletonList("#garden"), Collections.emptyList(),
                Collections.singletonList(new IrcClient.Member("Robin", "@")),
                Arrays.asList(new IrcClient.Event(1L, IrcClient.Kind.MESSAGE, "Robin", "#garden",
                                      "Finch, hello", "", ""),
                        new IrcClient.Event(2L, IrcClient.Kind.NOTICE, "Finch", "#garden",
                                "Flowers", "", "")),
                Collections.singletonList("server-time"), false, refused);
    }

    private static final class LocalActions implements IrcViews.Actions {
        int submitted;
        long selection;
        boolean accepting;

        @Override
        public boolean ready() {
            return true;
        }

        @Override
        public boolean submit(IrcClient.Snapshot view, String line) {
            ++submitted;
            selection = view.selection();
            return accepting;
        }

        @Override
        public void disconnect() {}

        @Override
        public void backToChat(boolean enabled) {}
    }

    @Test
    @UiThreadTest
    public void resizeKeepsDraftButSelectionChangeClearsAllEditors() {
        var context = themed("ru");
        var views = new IrcViews(new FrameLayout(context), "chat.example.i2p", "Finch",
                false, new LocalActions());
        views.changed(snapshot(1, false));
        var root = views.root;
        var directory = root.findViewById(R.id.irc_directory);
        var chat = root.findViewById(R.id.irc_conversation);
        var draft = field(root, R.id.irc_message);
        var command = field(root, R.id.irc_command);
        var filter = field(root, R.id.irc_filter);
        draft.setText("草稿");
        command.setText("/names");
        measure(root, 320);
        assertEquals(View.GONE, directory.getVisibility());
        assertEquals(View.VISIBLE, chat.getVisibility());
        measure(root, 1280);
        assertEquals(View.VISIBLE, directory.getVisibility());
        assertEquals(View.VISIBLE, chat.getVisibility());
        assertTrue(directory.getWidth() > 0 && chat.getWidth() > 0);
        assertTrue(directory.getRight() <= chat.getLeft());
        assertEquals("草稿", draft.getText().toString());
        assertSame(draft, field(root, R.id.irc_message));
        filter.setText("flower");
        views.changed(snapshot(1, true));
        assertEquals(2, draft.length());
        TextView status = root.findViewById(R.id.irc_chat_notice);
        assertEquals(context.getString(R.string.irc_refused), status.getText().toString());
        views.changed(snapshot(2, false));
        assertEquals(0, draft.length() + command.length() + filter.length());
        assertEquals(context.getString(R.string.irc_discarded), status.getText().toString());
        views.clear();
        assertEquals(0, root.getChildCount());
    }

    @Test
    @UiThreadTest
    public void mentionIsReadableWithoutColorAndRecycledErrorsHideDetails() {
        var context = themed("zh-CN");
        var card = (MaterialCardView) LayoutInflater.from(context)
                .inflate(R.layout.irc_event, new FrameLayout(context), false);
        IrcForm.protect(card);
        IrcViews.renderEvent(card, snapshot(1, false).events().get(0), "Finch");
        assertTrue(card.isScreenReaderFocusable());
        String label = card.getContentDescription().toString();
        assertTrue(label.contains(context.getString(R.string.irc_mentioned)));
        assertTrue(label.contains("Robin") && label.contains("hello"));
        IrcViews.renderEvent(card, new IrcClient.Event(3L, IrcClient.Kind.ERROR,
                "", "", "untrusted", "", ""), "Finch");
        String error = card.getContentDescription().toString();
        assertFalse(error.contains("hello") || error.contains("untrusted"));
        assertTrue(error.contains(context.getString(R.string.irc_hidden)));
    }

    private static ActivityScenario<MainActivity> stopped() {
        Context context = ApplicationProvider.getApplicationContext();
        assertTrue(context.getSharedPreferences("router_state", Context.MODE_PRIVATE).edit()
                        .putBoolean("should_run", false).putString("run_phase", "stopped").commit());
        assertTrue(context.getSharedPreferences(SetupPolicy.PRESENTATION_PREFERENCES,
                        Context.MODE_PRIVATE).edit().remove("pending_autostart")
                        .putInt(SetupPolicy.PREF_SETUP_VERSION, SetupPolicy.CURRENT_SETUP_VERSION)
                        .commit());
        var automation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        if (Build.VERSION.SDK_INT >= 33)
            automation.grantRuntimePermission(
                    context.getPackageName(), Manifest.permission.POST_NOTIFICATIONS);
        if (Build.VERSION.SDK_INT >= 37)
            automation.grantRuntimePermission(
                    context.getPackageName(), "android.permission.ACCESS_LOCAL_NETWORK");
        return ActivityScenario.launch(MainActivity.class);
    }

    @Test
    public void moreHonorsOptionalBuildAndNeverRestoresPrivateSetup() {
        var old = new AtomicReference<EditText>();
        try (var scenario = stopped()) {
            scenario.onActivity(activity -> {
                NavigationBarView bar = activity.findViewById(R.id.nav_bottom);
                if (bar == null)
                    bar = activity.findViewById(R.id.nav_rail);
                bar.setSelectedItemId(R.id.nav_more);
                var tool = activity.findViewById(R.id.nav_irc);
                assertEquals(BuildConfig.WITH_IRC, tool.isShown());
                if (!BuildConfig.WITH_IRC)
                    return;
                assertTrue(tool.performClick());
                activity.getSupportFragmentManager().executePendingTransactions();
                assertTrue((activity.getWindow().getAttributes().flags
                        & WindowManager.LayoutParams.FLAG_SECURE) != 0);
                var root = activity.findViewById(R.id.fragment_container);
                old.set(field(root, R.id.irc_nick));
                old.get().setText("Finch");
                root.<MaterialCheckBox>findViewById(R.id.irc_allow_plain).setChecked(true);
            });
            if (!BuildConfig.WITH_IRC)
                return;
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            scenario.onActivity(activity -> {
                assertEquals(0, old.get().length());
                var root = activity.findViewById(R.id.fragment_container);
                assertFalse(root.<MaterialCheckBox>findViewById(R.id.irc_allow_plain).isChecked());
                field(root, R.id.irc_nick).setText("Robin");
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                var root = activity.findViewById(R.id.fragment_container);
                assertEquals(0, field(root, R.id.irc_nick).length());
                assertNotNull(root.findViewById(R.id.irc_connect));
                assertNull(root.findViewById(R.id.irc_history));
            });
        }
    }

    @Test
    public void rejectedChannelCloseRunsInsteadOfLeakingTheDescriptor() throws Exception {
        var entered = new CountDownLatch(1);
        var release = new CountDownLatch(1);
        IrcClient.STOP.execute(() -> {
            entered.countDown();
            try {
                release.await(5, TimeUnit.SECONDS);
            } catch (InterruptedException stopped) {
                Thread.currentThread().interrupt();
            }
        });
        assertTrue(entered.await(5, TimeUnit.SECONDS));
        SocketChannel[] channels = new SocketChannel[4];
        try {
            for (int i = 0; i < channels.length; ++i)
                channels[i] = SocketChannel.open();
            for (SocketChannel channel : channels)
                IrcClient.closeLater(channel);
            release.countDown();
            long deadline = SystemClock.elapsedRealtime() + 5_000L;
            boolean allClosed;
            do {
                allClosed = true;
                for (SocketChannel channel : channels)
                    allClosed &= !channel.isOpen();
                if (allClosed)
                    break;
                SystemClock.sleep(10L);
            } while (SystemClock.elapsedRealtime() < deadline);
            assertTrue("a rejected channel close was discarded", allClosed);
        } finally {
            release.countDown();
            for (SocketChannel channel : channels)
                if (channel != null)
                    try {
                        channel.close();
                    } catch (IOException ignored) {
                        // Best-effort fixture cleanup.
                    }
        }
    }

    @Test
    public void localSearchAndRejectedInputNeverReachTheTransport() {
        try (var scenario = stopped()) {
            scenario.onActivity(activity -> {
                var parent = new FrameLayout(activity);
                var actions = new LocalActions();
                UiAppearance.acquirePrivate(activity, parent);
                activity.addContentView(parent, new ViewGroup.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
                var views = new IrcViews(parent, "chat.example.i2p", "Finch", false, actions);
                parent.addView(views.root);
                try {
                    views.changed(snapshot(3, false));
                    var root = views.root;
                    var send = root.findViewById(R.id.irc_send);
                    var draft = field(root, R.id.irc_message);
                    draft.setText("/join #other");
                    assertTrue(send.performClick());
                    assertEquals(0, actions.submitted);
                    assertEquals(0, draft.length());
                    assertTrue(root.findViewById(R.id.irc_search).performClick());
                    var filter = field(root, R.id.irc_filter);
                    filter.setText("FLOWERS");
                    RecyclerView history = root.findViewById(R.id.irc_history);
                    assertEquals(1, history.getAdapter().getItemCount());
                    filter.setText("unmatched");
                    assertEquals(0, history.getAdapter().getItemCount());
                    assertEquals(0, actions.submitted);
                    assertTrue(root.findViewById(R.id.irc_search).performClick());
                    assertEquals(0, filter.length());
                    assertEquals(2, history.getAdapter().getItemCount());
                    draft.setText("Hello");
                    assertTrue(send.performClick());
                    assertEquals(1, actions.submitted);
                    assertEquals(5, draft.length());
                    actions.accepting = true;
                    assertTrue(send.performClick());
                    assertEquals(2, actions.submitted);
                    assertEquals(3L, actions.selection);
                    assertEquals(0, draft.length());
                } finally {
                    views.clear();
                    ((ViewGroup) parent.getParent()).removeView(parent);
                    UiAppearance.releasePrivate(activity, parent);
                }
            });
        }
    }
}
