/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.os.Build;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.textclassifier.TextClassifier;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;

import com.google.android.material.checkbox.MaterialCheckBox;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

/** One connection form. No endpoint, draft or consent goes into saved state. */
final class IrcForm {
    final ScrollView root;
    private final Field destination, local, remote, nick, channel;
    private final MaterialCheckBox consent;

    interface Connect {
        void start(ApplicationRoute route, String nick, String channel, boolean allowPlain);
    }

    IrcForm(ViewGroup parent) {
        root = (ScrollView) LayoutInflater.from(parent.getContext())
                .inflate(R.layout.irc_connect, parent, false);
        root.setSmoothScrollingEnabled(UiAppearance.motionEnabled(parent.getContext()));
        destination = new Field(root, R.id.irc_destination, 67, false);
        local = new Field(root, R.id.irc_local, 5, true);
        remote = new Field(root, R.id.irc_remote, 5, true);
        nick = new Field(root, R.id.irc_nick, IrcPresentation.NICK, false);
        channel = new Field(root, R.id.irc_channel, IrcPresentation.CHANNEL, false);
        consent = root.findViewById(R.id.irc_allow_plain);
        local.input.setText(UiFormat.numericInput(16669));
        remote.input.setText(UiFormat.numericInput(6667));
        protect(root);
    }

    /** Apply after inflation, including to Material input containers. */
    static void protect(View view) {
        view.setSaveEnabled(false);
        view.setSaveFromParentEnabled(false);
        view.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            view.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
        if (view instanceof TextView text) {
            text.setAutoLinkMask(0);
            text.setLinksClickable(false);
            text.setTextClassifier(TextClassifier.NO_OP);
        }
        if (view instanceof ViewGroup group)
            for (int i = 0; i < group.getChildCount(); ++i)
                protect(group.getChildAt(i));
    }

    static final class Field {
        final TextInputLayout box;
        final TextInputEditText input;

        Field(View root, @IdRes int id, int limit, boolean numeric) {
            box = root.findViewById(id);
            box.setHintMaxLines(4);
            box.setHintAnimationEnabled(UiAppearance.motionEnabled(root.getContext()));
            input = UiFactory.technicalField(box, limit, numeric);
            input.setImeOptions(input.getImeOptions() | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            box.addView(input);
        }

        String value() {
            var text = input.getText();
            return text == null ? "" : text.toString();
        }

        void error(@StringRes int message) {
            box.setError(box.getContext().getText(message));
            input.requestFocus();
        }

        void clear() {
            box.setError(null);
            input.setText(null);
        }
    }

    ApplicationRoute route() {
        destination.box.setError(null);
        local.box.setError(null);
        remote.box.setError(null);
        String host = destination.value();
        int listener = IrcPresentation.port(local.value(), 1024);
        int service = IrcPresentation.port(remote.value(), 0);
        if (!ApplicationRoute.validDestination(host))
            destination.error(R.string.irc_bad_host);
        else if (listener < 0)
            local.error(R.string.irc_bad_local);
        else if (service < 0)
            remote.error(R.string.irc_bad_remote);
        else
            return new ApplicationRoute("irc", listener, service, host);
        return null;
    }

    void connect(Connect action) {
        ApplicationRoute route = route();
        if (route == null)
            return;
        nick.box.setError(null);
        channel.box.setError(null);
        String alias = nick.value();
        String room = channel.value();
        if (!IrcPresentation.peer(alias))
            nick.error(R.string.irc_bad_nick);
        else if (!room.isEmpty() && !IrcPresentation.channel(room))
            channel.error(R.string.irc_bad_channel);
        else {
            boolean direct = consent.isChecked();
            consent.setChecked(false);
            action.start(route, alias, room, direct);
        }
    }

    void outcome(@StringRes int message) {
        TextView status = root.findViewById(R.id.irc_outcome);
        status.setText(message);
        status.setVisibility(View.VISIBLE);
        root.clearFocus();
        root.scrollTo(0, 0);
    }

    void clear() {
        destination.clear();
        local.clear();
        remote.clear();
        nick.clear();
        channel.clear();
        consent.setChecked(false);
    }
}
