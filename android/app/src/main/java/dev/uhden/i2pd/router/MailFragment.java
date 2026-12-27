/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputFilter;
import android.text.InputType;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textview.MaterialTextView;

import java.io.IOException;
import java.lang.ref.WeakReference;
import java.util.Arrays;

/**
 * Transient client screen. No mail state is saved or sent to the router
 * service.
 *
 * <p>Credentials and message content exist only in view fields and
 * byte arrays for the lifetime of this screen; nothing is persisted or
 * added to saved state. The activity window and password dialog carry
 * {@code FLAG_SECURE}, fields disable suggestions/autofill and content
 * capture, and teardown clears buffers and restores the window flag
 * only when this fragment added it. Picker results are bound to the
 * view token and a single active task; {@link #onStop()} cancels that
 * task and reports the interruption instead of silently succeeding.</p>
 */
public final class MailFragment extends Fragment {
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    private UiDialogEpoch.Token pending;
    private Uri selected;
    private boolean selectingExport;
    private boolean secureAdded;
    private MailTask active;
    @StringRes private int interrupted;
    private LinearLayout column;
    private TextView status, message;
    private TextInputEditText name, number, recipient, subject, body;
    private View save, remove;
    private byte[] attached, received;
    private final androidx.activity.result.ActivityResultLauncher<String[]> select =
            registerForActivityResult(
                    new ActivityResultContracts.OpenDocument(), uri -> picked(uri, false));
    private final androidx.activity.result.ActivityResultLauncher<String> create =
            registerForActivityResult(new ActivityResultContracts.CreateDocument("text/plain"),
                    uri -> picked(uri, true));

    /*
     * Install screenshot protection for the lifetime of this view and
     * build the transient form. View fields are intentionally not saved
     * across recreation.
     */
    @Override
    @NonNull
    public View onCreateView(
            @NonNull LayoutInflater inflater, @Nullable ViewGroup parent, @Nullable Bundle saved) {
        dialogs.openView();
        var window = requireActivity().getWindow();
        int flag = WindowManager.LayoutParams.FLAG_SECURE;
        secureAdded = (window.getAttributes().flags & flag) == 0;
        window.addFlags(flag);
        var layout = UiFactory.scrollingColumn(requireContext());
        column = layout.content();
        column.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        if (android.os.Build.VERSION.SDK_INT >= 30)
            column.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
        column.setSaveFromParentEnabled(false);
        var notice = new MaterialTextView(requireContext());
        notice.setText(R.string.mail_notice);
        column.addView(notice);
        var token = dialogs.token();
        button(R.string.mail_enable, () -> {
            if (ready(token))
                enable(token);
        });
        return layout.scroll();
    }

    private boolean ready(UiDialogEpoch.Token token) {
        return dialogs.maySubmit(token, column != null && isAdded() && isResumed(),
                active != null || pending != null);
    }

    private View button(@StringRes int label, Runnable action) {
        var view = UiFactory.button(requireContext());
        view.setText(label);
        view.setOnClickListener(v -> action.run());
        column.addView(view);
        return view;
    }

    private TextInputEditText field(@StringRes int hint, int limit, int flags) {
        var input = new TextInputEditText(requireContext());
        input.setHint(hint);
        input.setSaveEnabled(false);
        input.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        if (android.os.Build.VERSION.SDK_INT >= 30)
            input.setImportantForContentCapture(View.IMPORTANT_FOR_CONTENT_CAPTURE_NO);
        input.setImeOptions(
                EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        input.setInputType(flags);
        input.setFilters(new InputFilter[] {new InputFilter.LengthFilter(limit)});
        return input;
    }

    private void enable(UiDialogEpoch.Token token) {
        column.removeAllViews();
        int text = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        status = new MaterialTextView(requireContext());
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        column.addView(status);
        name = field(R.string.mail_account, 64, text);
        number = field(R.string.mail_number, 9, InputType.TYPE_CLASS_NUMBER);
        column.addView(name);
        column.addView(number);
        button(R.string.mail_read, () -> authorize(token, MailClient.Service.READ));
        message = new MaterialTextView(requireContext());
        message.setSaveEnabled(false);
        column.addView(message);
        save = button(R.string.mail_save, () -> picker(token, true));
        save.setVisibility(View.GONE);
        recipient = field(R.string.mail_to, 64, text);
        subject = field(R.string.mail_subject, 45, text);
        body = field(R.string.mail_body, 16384, text | InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        column.addView(recipient);
        column.addView(subject);
        column.addView(body);
        button(R.string.mail_attach, () -> picker(token, false));
        remove = button(R.string.mail_remove, () -> {
            if (ready(token))
                attachment(null);
        });
        attachment(null);
        button(R.string.mail_send, () -> authorize(token, MailClient.Service.SEND));
    }

    private void attachment(byte[] bytes) {
        attached = bytes;
        remove.setVisibility(bytes == null ? View.GONE : View.VISIBLE);
    }

    private static String value(TextInputEditText field) {
        var text = field.getText();
        return text == null ? "" : text.toString();
    }

    /*
     * Validate local operands, ask for the password in a secure dialog,
     * and submit one password-authenticated operation. Both plaintext
     * and encoded password buffers are cleared; the EditText is cleared
     * in finally even on validation or start failure.
     */
    private void authorize(UiDialogEpoch.Token token, MailClient.Service service) {
        if (!ready(token))
            return;
        String user = value(name), to = value(recipient), title = value(subject),
               draft = value(body);
        String index = value(number);
        boolean send = service == MailClient.Service.SEND;
        byte[] file = send ? attached : null;
        if (!MailMessage.account(user) || (!send && !index.matches("[0-9]{0,9}"))
                || (send && (!MailMessage.account(to) || title.isEmpty() || draft.isEmpty()))) {
            status.setText(R.string.mail_failed);
            return;
        }
        var secret = field(R.string.mail_password, 129,
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        secret.setLongClickable(false);
        int prompt = file == null ? R.string.mail_confirm : R.string.mail_confirm_file;
        var builder =
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(send ? R.string.mail_send : R.string.mail_read)
                        .setMessage(send ? getString(prompt, to)
                                         : getString(R.string.mail_account_confirm, user))
                        .setView(secret)
                        .setNegativeButton(android.R.string.cancel, null)
                        .setPositiveButton(
                                send ? R.string.mail_send : R.string.mail_read, (dialog, which) -> {
                                    var editable = secret.getText();
                                    if (!ready(token) || editable == null)
                                        return;
                                    try {
                                        var model = new ViewModelProvider(requireActivity())
                                                            .get(RouterViewModel.class);
                                        if (!send) {
                                            received = null;
                                            save.setVisibility(View.GONE);
                                            message.setText(null);
                                        }
                                        byte[] bytes = MailClient.password(editable);
                                        int failure = send ? R.string.mail_uncertain
                                                           : R.string.mail_failed;
                                        if (!start(token, failure, task -> {
                                                try (var client = new MailClient(task)) {
                                                    task.connect(client, model, service);
                                                    if (send) {
                                                        client.submit(user, bytes, to, title, draft,
                                                                file);
                                                        return new Notice(R.string.mail_sent);
                                                    }
                                                    return new Loaded(client.read(user, bytes,
                                                            index.isEmpty()
                                                                    ? 0
                                                                    : Integer.parseInt(index)));
                                                } finally {
                                                    Arrays.fill(bytes, (byte) 0);
                                                }
                                            }))
                                            Arrays.fill(bytes, (byte) 0);
                                    } catch (IOException ignored) {
                                        status.setText(R.string.mail_failed);
                                    } finally {
                                        editable.clear();
                                    }
                                });
        show(token, builder, secret);
    }

    /*
     * Register one dialog with the view epoch before showing it so a
     * replacement or teardown dismisses it and revokes old callbacks.
     * Secure dialogs carry FLAG_SECURE; dismissal clears secret input.
     */
    private void show(UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder,
            TextInputEditText secret) {
        if (!ready(token))
            return;
        var dialog = builder.create();
        var window = dialog.getWindow();
        if (window == null)
            return;
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null)
            return;
        dialog.setOnDismissListener(ignored -> {
            if (secret != null)
                secret.setText(null);
            dialogs.dismissed(registration);
        });
        dialog.show();
    }

    /*
     * Remember which view and direction opened the picker. The result
     * and resume path consume it once so a recreated view cannot act on
     * a stale selection or export a message it never loaded.
     */
    private void picker(UiDialogEpoch.Token token, boolean export) {
        if (!ready(token) || (export && received == null))
            return;
        pending = token;
        selectingExport = export;
        try {
            if (export)
                create.launch("attachment.txt");
            else
                select.launch(new String[] {"text/plain"});
        } catch (RuntimeException ignored) {
            pending = null;
            status.setText(R.string.mail_failed);
        }
    }

    private void picked(Uri uri, boolean export) {
        if (pending == null || selectingExport != export)
            return;
        if (uri == null) {
            pending = null;
            return;
        }
        selected = uri;
        showPicked();
    }

    @Override
    public void onResume() {
        super.onResume();
        showPicked();
    }

    private void showPicked() {
        if (selected == null || pending == null || !isResumed())
            return;
        var token = pending;
        Uri uri = selected;
        boolean export = selectingExport;
        pending = null;
        selected = null;
        if (ready(token)) {
            byte[] file = export ? received : null;
            if (export && file == null)
                return;
            var context = requireContext().getApplicationContext();
            show(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setMessage(export ? R.string.mail_confirm_save
                                               : R.string.mail_confirm_attach)
                            .setNegativeButton(android.R.string.cancel, null)
                            .setPositiveButton(android.R.string.ok,
                                    (dialog, which) -> {
                                        if (ready(token))
                                            start(token, R.string.mail_failed, task -> {
                                                byte[] data = task.document(context, uri, file);
                                                return export ? new Notice(R.string.mail_saved)
                                                              : new Added(data);
                                            });
                                    }),
                    null);
        }
    }

    private sealed interface Outcome permits Notice, Loaded, Added {}
    private record Notice(@StringRes int label) implements Outcome {}
    private record Loaded(MailMessage mail) implements Outcome {}
    private record Added(byte[] data) implements Outcome {}
    private interface Work {
        Outcome perform(MailTask task) throws IOException;
    }

    private void editing(boolean enabled) {
        for (int i = 0; i < column.getChildCount(); ++i)
            column.getChildAt(i).setEnabled(enabled);
    }

    /*
     * Start one bounded MailTask and disable the form. The result is
     * posted to main with a weak fragment reference and accepted only
     * while the same task and view token are current. A failed lane
     * admission restores the form and reports the failure.
     */
    private boolean start(UiDialogEpoch.Token token, @StringRes int failure, Work work) {
        var task = new MailTask();
        var owner = new WeakReference<>(this);
        interrupted = failure;
        active = task;
        status.setText(R.string.mail_busy);
        editing(false);
        boolean started = task.start(() -> {
            Outcome outcome;
            try {
                outcome = work.perform(task);
                task.check();
            } catch (IOException | RuntimeException ignored) {
                outcome = new Notice(failure);
            }
            Outcome result = outcome;
            MAIN.post(() -> deliver(owner, token, task, result));
        }, () -> deliver(owner, token, task, new Notice(failure)));
        if (!started) {
            editing(true);
            active = null;
            status.setText(R.string.mail_failed);
        }
        return started;
    }

    private static void deliver(WeakReference<MailFragment> ref, UiDialogEpoch.Token token,
            MailTask task, Outcome result) {
        MailFragment screen = ref.get();
        if (screen == null || screen.active != task || !screen.dialogs.isCurrent(token))
            return;
        screen.active = null;
        screen.editing(true);
        screen.render(result);
    }

    private void render(Outcome result) {
        switch (result) {
        case Notice notice -> {
            int label = notice.label();
            status.setText(label);
            if (label == R.string.mail_sent) {
                body.setText(null);
                subject.setText(null);
                attachment(null);
            }
        }
        case Loaded loaded -> {
            MailMessage mail = loaded.mail();
            received = mail == null ? null : mail.attachment;
            save.setVisibility(received == null ? View.GONE : View.VISIBLE);
            message.setText(mail == null ? getString(R.string.mail_empty)
                                         : getString(R.string.mail_received, mail.from,
                                                   mail.subject, mail.body));
            status.setText(null);
        }
        case Added added -> {
            attachment(added.data());
            status.setText(R.string.mail_attached);
        }
        }
    }

    /*
     * Leaving the screen cancels any active network/provider task and
     * reports an interrupted outcome; a late success cannot update the
     * detached view because the view epoch is also retired on destroy.
     */
    @Override
    public void onStop() {
        if (active != null) {
            active.cancel();
            active = null;
            if (column != null)
                editing(true);
            if (status != null)
                status.setText(interrupted);
        }
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        dialogs.retireView();
        if (active != null)
            active.cancel();
        active = null;
        pending = null;
        selected = null;
        attached = received = null;
        name = number = recipient = subject = body = null;
        message = status = null;
        save = remove = null;
        column = null;
        if (secureAdded)
            requireActivity().getWindow().clearFlags(WindowManager.LayoutParams.FLAG_SECURE);
        super.onDestroyView();
    }
}
