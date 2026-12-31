/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailViews.actions;
import static dev.uhden.i2pd.router.MailViews.field;
import static dev.uhden.i2pd.router.MailViews.label;
import static dev.uhden.i2pd.router.MailViews.value;

import android.content.DialogInterface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;

import java.io.IOException;
import java.lang.ref.WeakReference;
import java.util.ArrayList;

/**
 * Transient client screen. No mail state is saved or sent to the router
 * service.
 *
 * <p>One account owns the editor, saved drafts and inbox for the
 * lifetime of this view. Only a confirmed document export writes
 * content outside the app. A worker can outlive a canceled request.
 * It owns its password and export buffers until it returns.</p>
 */
public final class MailFragment extends Fragment {
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    private AlertDialog review;
    private UiDialogEpoch.Token pending;
    private MailViews.Selection selected;
    private boolean selectingExport;
    private MailTask active;
    private ScrollView scroll;
    private LinearLayout column, reader, mailbox, composer, editor, draftsPanel, rows, details;
    private TextView status, attachmentInfo;
    private TextInputEditText accountField, number, recipient, cc, bcc, subject, body;
    private View attach, inspect, remove, unlock, cancel;
    private String account;
    private MailInbox inbox;
    private MailMessage received;
    private byte[] attached;
    private final ArrayList<MailDraft> drafts = new ArrayList<>();
    private boolean locked;
    private final androidx.activity.result.ActivityResultLauncher<String[]> select =
            registerForActivityResult(new MailViews.OpenText(), choice -> picked(choice, false));
    private final androidx.activity.result.ActivityResultLauncher<String> create =
            registerForActivityResult(new MailViews.CreateText(), choice -> picked(choice, true));

    /*
     * Install screenshot protection for the lifetime of this view and
     * build the transient form. View fields are intentionally not saved
     * across recreation.
     */
    @Override
    @NonNull
    public View onCreateView(
            @NonNull LayoutInflater inflater, @Nullable ViewGroup parent, @Nullable Bundle saved) {
        UiAppearance.acquirePrivate(requireActivity(), this);
        var layout = UiFactory.scrollingColumn(requireContext());
        column = layout.content();
        scroll = layout.scroll();
        MailViews.protect(scroll);
        MailViews.protect(column);
        welcome();
        return scroll;
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle saved) {
        super.onViewCreated(view, saved);
        var model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        model.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            if (!Boolean.TRUE.equals(connected))
                routerChanged();
        });
        UiTransientDialogs.watchRouter(this, model, this::routerChanged);
    }

    private void routerChanged() {
        if (account == null)
            return;
        dialogs.dismissDialogs();
        if (active != null && active.kind != MailTask.Kind.EXPORT
                && active.kind != MailTask.Kind.IMPORT)
            stopTask();
        forgetInbox();
    }

    private boolean ready(UiDialogEpoch.Token token) {
        return dialogs.maySubmit(token, column != null && isAdded() && isResumed() && !isStateSaved(),
                active != null || pending != null);
    }

    private View button(ViewGroup parent, @StringRes int title, Runnable action) {
        return button(parent, getString(title), action);
    }

    private View button(ViewGroup parent, String title, Runnable action) {
        var view = UiFactory.button(requireContext());
        view.setText(title);
        bind(view, action);
        parent.addView(view);
        return view;
    }

    private void bind(View view, Runnable action) {
        var token = dialogs.token();
        MailViews.protect(view);
        view.setOnClickListener(v -> {
            if (ready(token) && v.isShown() && v.isEnabled() && v.isAttachedToWindow())
                action.run();
        });
    }

    private void welcome() {
        dialogs.openView();
        column.removeAllViews();
        var intro = getLayoutInflater().inflate(R.layout.mail_welcome, column, false);
        MailViews.protect(intro);
        column.addView(intro);
        bind(intro.findViewById(R.id.mail_tunnels),
                () -> ApplicationTunnels.show(this, ApplicationTunnels.Profile.MAIL));
        bind(intro.findViewById(R.id.mail_begin), () -> {
            column.removeAllViews();
            var form = MailViews.card(column, R.string.mail_title);
            var name = field(form, R.string.mail_account, 64);
            accountField = name;
            var warning = label(form, "");
            warning.setVisibility(View.GONE);
            warning.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            var controls = actions(form);
            button(controls, R.string.mail_open, () -> {
                String user = value(name);
                if (!MailMessage.account(user)) {
                    warning.setVisibility(View.VISIBLE);
                    warning.setText(R.string.mail_invalid_account);
                    name.requestFocus();
                    return;
                }
                name.setText(null);
                accountField = null;
                open(user);
            });
            button(controls, R.string.action_cancel, () -> {
                name.setText(null);
                accountField = null;
                welcome();
            });
        });
    }

    private void open(String user) {
        account = user;
        column.removeAllViews();
        var heading = UiFactory.heading(requireContext(), "");
        MailViews.protect(heading);
        heading.setText(getString(R.string.mail_identity, user));
        column.addView(heading);
        var tabs = actions(column);
        button(tabs, R.string.mail_inbox, () -> display(reader));
        button(tabs, R.string.mail_compose, () -> display(composer));
        button(tabs, R.string.mail_drafts, this::showDrafts);
        button(tabs, R.string.mail_close, () -> confirm(R.string.mail_close_confirm, () -> {
            release();
            welcome();
        }));
        status = label(column, "");
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        var stop = UiFactory.outlinedButton(requireContext());
        stop.setText(R.string.action_cancel);
        stop.setVisibility(View.GONE);
        cancel = stop;
        column.addView(stop);
        reader = MailViews.column(requireContext());
        composer = MailViews.column(requireContext());
        draftsPanel = MailViews.column(requireContext());
        column.addView(reader);
        column.addView(composer);
        column.addView(draftsPanel);
        mailbox = MailViews.column(requireContext());
        reader.addView(mailbox);
        var form = MailViews.card(mailbox, R.string.mail_inbox);
        button(form, R.string.mail_refresh, () -> browse(null, 0));
        number = field(form, R.string.mail_number, 4);
        button(form, R.string.mail_read, () -> {
            try {
                read(MailInbox.index(value(number)));
            } catch (IOException invalid) {
                notice(R.string.mail_invalid_number);
            }
        });
        rows = MailViews.column(requireContext());
        details = MailViews.column(requireContext());
        mailbox.addView(rows);
        reader.addView(details);
        buildEditor();
        display(reader);
    }

    private void display(LinearLayout selected) {
        reader.setVisibility(selected == reader ? View.VISIBLE : View.GONE);
        composer.setVisibility(selected == composer ? View.VISIBLE : View.GONE);
        draftsPanel.setVisibility(selected == draftsPanel ? View.VISIBLE : View.GONE);
        scroll.scrollTo(0, 0);
    }

    // The form may be several screens tall at large font sizes.
    private void notice(@StringRes int message) {
        status.setText(message);
        scroll.scrollTo(0, 0);
    }

    private void buildEditor() {
        unlock = button(composer, R.string.mail_unlock, () -> confirm(R.string.mail_unlock_confirm,
                () -> {
                    lock(false);
                    status.setText(null);
                }));
        editor = MailViews.card(composer, R.string.mail_compose);
        label(editor, getString(R.string.mail_recipients));
        recipient = field(editor, R.string.mail_to, MailMessage.ADDRESS_LIMIT);
        cc = field(editor, R.string.mail_cc, MailMessage.ADDRESS_LIMIT);
        bcc = field(editor, R.string.mail_bcc, MailMessage.ADDRESS_LIMIT);
        subject = field(editor, R.string.mail_subject, MailMessage.SUBJECT_LIMIT);
        body = field(editor, R.string.mail_body, MailMessage.BODY_LIMIT);
        attachmentInfo = label(editor, "");
        var files = actions(editor);
        attach = button(files, R.string.mail_attach, () -> picker(dialogs.token(), false));
        inspect = button(files, R.string.mail_preview_attachment, () -> previewAttachment(attached));
        remove = button(files, R.string.mail_remove, () -> attachment(null));
        var tools = actions(editor);
        button(tools, R.string.mail_save_draft, this::store);
        button(tools, R.string.mail_discard,
                () -> confirm(R.string.mail_discard_confirm, this::clearEditor));
        button(editor, R.string.mail_send, this::submit);
        attachment(null);
        lock(false);
    }

    private void lock(boolean value) {
        locked = value;
        unlock.setVisibility(value ? View.VISIBLE : View.GONE);
        MailViews.editing(editor, !value);
    }

    private void attachment(byte[] bytes) {
        MailMessage.wipe(attached);
        attached = bytes;
        attach.setVisibility(bytes == null ? View.VISIBLE : View.GONE);
        remove.setVisibility(bytes == null ? View.GONE : View.VISIBLE);
        inspect.setVisibility(remove.getVisibility());
        attachmentInfo.setVisibility(remove.getVisibility());
        attachmentInfo.setText(bytes == null ? "" : getString(R.string.mail_file, bytes.length));
    }

    // Both import and MIME decoding validate the original UTF-8 bytes.
    // Preview only that private copy. Line endings change for display
    // without modifying the bytes submitted or exported.
    private void previewAttachment(byte[] bytes) {
        if (bytes == null)
            return;
        var token = dialogs.token();
        String text;
        try {
            text = MailMessage.validate(bytes);
        } catch (IOException invalid) {
            notice(R.string.mail_failed);
            return;
        }
        int pages = MailMessage.pageCount(text);
        var layout = UiFactory.scrollingColumn(requireContext());
        var form = layout.content();
        MailViews.protect(layout.scroll());
        MailViews.protect(form);
        label(form, getString(R.string.mail_file, bytes.length));
        if (pages == 1) {
            label(form, text);
        } else {
            var position = label(form, "");
            position.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            var controls = actions(form);
            var content = label(form, "");
            class Pages {
                private int index;
                private final View previous = button(controls, R.string.mail_previous,
                        () -> display(index - 1));
                private final View next = button(controls, R.string.mail_next,
                        () -> display(index + 1));

                void display(int page) {
                    if (page < 0 || page >= pages)
                        return;
                    index = page;
                    previous.setEnabled(index > 0);
                    next.setEnabled(index + 1 < pages);
                    content.setText(MailMessage.page(text, index));
                    position.setText(getString(R.string.mail_page, index + 1, pages));
                    layout.scroll().scrollTo(0, 0);
                }
            }
            new Pages().display(0);
        }
        show(token, UiFactory.review(requireContext()).setTitle(R.string.mail_preview_attachment)
                .setView(layout.scroll()).setPositiveButton(android.R.string.ok, null), null);
    }

    private MailDraft current() {
        return new MailDraft(account, value(recipient), value(cc), value(bcc), value(subject),
                value(body), attached);
    }

    private void clearEditor() {
        recipient.setText(null);
        cc.setText(null);
        bcc.setText(null);
        subject.setText(null);
        body.setText(null);
        attachment(null);
        status.setText(null);
    }

    private void store() {
        var draft = current();
        if (locked || draft.empty() || !draft.fits()) {
            notice(R.string.mail_invalid_draft);
            return;
        }
        if (drafts.size() >= MailDraft.CAPACITY) {
            notice(R.string.mail_drafts_full);
            return;
        }
        drafts.add(draft);
        attached = null; // Ownership moved to the stored draft.
        clearEditor();
        showDrafts();
    }

    private void edit(MailDraft draft) {
        recipient.setText(draft.to());
        cc.setText(draft.cc());
        bcc.setText(draft.bcc());
        subject.setText(draft.title());
        body.setText(draft.body());
        attachment(draft.file());
        draftsPanel.removeAllViews();
        display(composer);
    }

    private boolean editorAvailable() {
        if (locked || !current().empty()) {
            notice(locked ? R.string.mail_uncertain : R.string.mail_editor_busy);
            return false;
        }
        return true;
    }

    // Two drafts may have identical contents. A delayed click must
    // still identify the same object in the same slot.
    private boolean takeDraft(int slot, MailDraft expected) {
        if (slot >= drafts.size() || drafts.get(slot) != expected)
            return false;
        drafts.remove(slot);
        return true;
    }

    private void showDrafts() {
        draftsPanel.removeAllViews();
        var list = MailViews.card(draftsPanel, R.string.mail_drafts);
        label(list, getString(drafts.isEmpty() ? R.string.mail_drafts_empty
                                              : R.string.mail_drafts_notice));
        for (int i = 0; i < drafts.size(); ++i) {
            int slot = i;
            var draft = drafts.get(i);
            String title = DisplayText.sanitize(draft.title(), 120);
            var row = actions(list);
            button(row, getString(R.string.mail_draft, i + 1, title), () -> {
                if (editorAvailable() && takeDraft(slot, draft))
                    edit(draft);
            });
            button(row, getString(R.string.mail_discard_saved, i + 1), () ->
                    confirm(getString(R.string.mail_discard_saved_confirm, slot + 1, title), () -> {
                        if (!takeDraft(slot, draft))
                            return;
                        MailMessage.wipe(draft.file());
                        if (!locked)
                            status.setText(null);
                        showDrafts();
                    }));
        }
        display(draftsPanel);
    }

    private void browse(MailInbox previous, int end) {
        authorize(MailTask.Kind.LIST, previous, end, null, null);
    }

    private void read(int index) {
        if (index != 0 && inbox != null) {
            if (index > inbox.rows.size()) {
                notice(R.string.mail_invalid_number);
                return;
            }
            if (!inbox.rows.get(index - 1).readable()) {
                notice(R.string.mail_size_limit);
                return;
            }
        }
        authorize(MailTask.Kind.READ, index == 0 ? null : inbox, index, null, null);
    }

    private void forgetInbox() {
        inbox = null;
        rows.removeAllViews();
        number.setText(null);
    }

    private void showInbox(MailInbox page) {
        forgetInbox();
        inbox = page;
        if (page.rows.isEmpty()) {
            status.setText(R.string.mail_empty);
            return;
        }
        status.setText(getString(R.string.mail_range, page.first(), page.last, page.rows.size()));
        if (!page.stable())
            label(rows, getString(R.string.mail_numbers_only));
        var navigation = actions(rows);
        if (page.last < page.rows.size())
            button(navigation, R.string.mail_newer,
                    () -> browse(page, Math.min(page.rows.size(), page.last + MailInbox.PAGE)));
        if (page.first() > 1)
            button(navigation, R.string.mail_older, () -> browse(page, page.first() - 1));
        for (int i = page.last; i >= page.first(); --i) {
            var row = page.rows.get(i - 1);
            String description = getString(R.string.mail_row, row.number(), row.size());
            var preview = row.preview();
            if (preview != null)
                description = getString(R.string.mail_preview, description,
                        DisplayText.bound(preview.from(), 100), DisplayText.bound(preview.subject(), 180));
            if (!row.readable()) {
                label(rows, getString(R.string.mail_unavailable, description));
            } else if (!page.stable()) {
                label(rows, description);
            } else {
                button(rows, description, () -> {
                    if (inbox == page)
                        read(row.number());
                });
            }
        }
        display(reader);
    }

    private void clearMessage() {
        if (received != null)
            MailMessage.wipe(received.attachment);
        received = null;
        details.removeAllViews();
        mailbox.setVisibility(View.VISIBLE);
    }

    private void showMessage(int page) {
        mailbox.setVisibility(View.GONE);
        details.removeAllViews();
        var message = received;
        var navigation = actions(details);
        button(navigation, R.string.mail_back, this::clearMessage);
        button(navigation, R.string.mail_reply, () -> quote(true));
        button(navigation, R.string.mail_reply_all, () -> quoteAll());
        button(navigation, R.string.mail_forward, () -> quote(false));
        if (message.attachment != null) {
            label(details, getString(R.string.mail_file, message.attachment.length));
            var files = actions(details);
            button(files, R.string.mail_preview_attachment, () -> previewAttachment(message.attachment));
            button(files, R.string.mail_save, () -> picker(dialogs.token(), true));
        }
        // A small page bounds layout even for newline-heavy input.
        int pages = message.pageCount();
        if (pages > 1) {
            label(details, getString(R.string.mail_page, page + 1, pages));
            var controls = actions(details);
            if (page > 0)
                button(controls, R.string.mail_previous, () -> showMessage(page - 1));
            if (page + 1 < pages)
                button(controls, R.string.mail_next, () -> showMessage(page + 1));
        }
        label(details, getString(R.string.mail_received, message.from, message.subject,
                message.page(page)));
        display(reader);
    }

    private void quote(boolean reply) {
        if (!editorAvailable())
            return;
        try {
            edit(MailDraft.quote(account, received, reply));
            status.setText(R.string.mail_review_reply);
        } catch (IOException invalid) {
            notice(R.string.mail_quote_limit);
        }
    }

    private void quoteAll() {
        if (!editorAvailable())
            return;
        try {
            edit(MailDraft.quoteAll(account, received));
            status.setText(R.string.mail_review_reply);
        } catch (IOException invalid) {
            notice(R.string.mail_quote_limit);
        }
    }

    private void submit() {
        if (locked)
            return;
        var draft = current();
        try {
            authorize(MailTask.Kind.SEND, null, 0, draft, draft.prepare());
        } catch (IOException invalid) {
            notice(R.string.mail_invalid_send);
        }
    }

    private boolean owns(UiDialogEpoch.Token token, DialogInterface source) {
        return ready(token) && review != null && source == review && review.isShowing();
    }

    private void confirm(@StringRes int prompt, Runnable action) {
        confirm(getString(prompt), action);
    }

    private void confirm(String prompt, Runnable action) {
        var token = dialogs.token();
        show(token, UiFactory.review(requireContext()).setMessage(prompt)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(android.R.string.ok, (dialog, which) -> {
                    if (owns(token, dialog))
                        action.run();
                }), null);
    }

    // Review the same frozen envelope that the worker will send.
    // No password, message, UIDL or mail account crosses Binder.
    private void authorize(MailTask.Kind kind, MailInbox prior, int index, MailDraft draft,
            MailMessage.Submission submission) {
        var token = dialogs.token();
        String user = account;
        int title = switch (kind) {
        case SEND -> R.string.mail_send;
        case LIST -> R.string.mail_refresh;
        case READ -> R.string.mail_read;
        default -> throw new IllegalArgumentException();
        };
        var layout = UiFactory.scrollingColumn(requireContext());
        var form = layout.content();
        MailViews.protect(layout.scroll());
        MailViews.protect(form);
        if (submission != null) {
            label(form, getString(R.string.mail_review, submission.sender, submission.to,
                    submission.cc, submission.bcc, draft.title()));
            label(form, draft.file() == null ? getString(R.string.mail_no_file)
                                            : getString(R.string.mail_file, draft.file().length));
            label(form, draft.body());
        } else {
            label(form, getString(R.string.mail_account_confirm, user));
            if (kind == MailTask.Kind.READ) {
                if (index == 0)
                    label(form, getString(R.string.mail_latest));
                else
                    label(form, getString(prior != null && prior.stable()
                                    ? R.string.mail_selected : R.string.mail_by_number, index));
            }
        }
        var secret = field(form, R.string.mail_password, 128);
        var builder = UiFactory.review(requireContext())
                .setTitle(title)
                .setView(layout.scroll())
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(title, (dialog, which) -> {
                    var editable = secret.getText();
                    if (!owns(token, dialog) || editable == null || !secret.isAttachedToWindow()
                            || !user.equals(account) || (prior != null && prior != inbox)
                            || (draft != null && (locked || !draft.equals(current()))))
                        return;
                    try {
                        var model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
                        byte[] bytes = MailClient.password(editable);
                        boolean admitted = false;
                        try {
                            admitted = start(token, kind, task -> exchange(task, model, user, bytes,
                                    prior, index, submission));
                        } finally {
                            if (!admitted)
                                MailMessage.wipe(bytes);
                        }
                    } catch (IOException ignored) {
                        notice(R.string.mail_invalid_password);
                    } finally {
                        editable.clear();
                    }
                });
        show(token, builder, secret);
    }

    // The worker borrows no views. A failed socket close can still
    // invalidate a just-read attachment, even after a complete QUIT.
    private static Outcome exchange(MailTask task, RouterViewModel model, String user,
            byte[] password, MailInbox prior, int index, MailMessage.Submission submission)
            throws IOException {
        MailMessage message = null;
        try (var client = new MailClient()) {
            var service = task.kind == MailTask.Kind.SEND
                    ? MailClient.Service.SEND : MailClient.Service.READ;
            var wire = task.connect(client, model, service, prior == null ? null : prior.ticket);
            if (submission != null) {
                task.submission.submit(wire, submission, password);
                return outcome(task);
            }
            if (task.kind == MailTask.Kind.LIST)
                return new Listed(MailInbox.list(wire, user, password, prior, index));
            message = MailInbox.read(wire, user, password, index, prior);
            return new Loaded(message);
        } catch (IOException | RuntimeException error) {
            if (message != null)
                MailMessage.wipe(message.attachment);
            throw error;
        } finally {
            MailMessage.wipe(password);
        }
    }

    /*
     * Register one dialog with the view epoch before showing it so a
     * replacement or teardown dismisses it and revokes old callbacks.
     * Dialogs carry FLAG_SECURE and clear secret input on dismissal.
     */
    private void show(UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder,
            TextInputEditText secret) {
        if (!ready(token))
            return;
        var dialog = builder.create();
        var window = dialog.getWindow();
        if (window == null)
            return;
        UiAppearance.protect(dialog);
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        MailViews.protect(window.getDecorView());
        var registration = dialogs.replace(token, () -> {
            if (review == dialog)
                review = null;
            // Clear input synchronously before Android posts onDismiss.
            if (secret != null && secret.getText() != null)
                secret.getText().clear();
            dialog.dismiss();
        });
        if (registration == null)
            return;
        review = dialog;
        dialog.setOnDismissListener(ignored -> {
            if (review == dialog)
                review = null;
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
        if (!ready(token) || (export && (received == null || received.attachment == null))
                || (!export && (locked || attached != null)))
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
            notice(R.string.mail_failed);
        }
    }

    private void picked(MailViews.Selection choice, boolean export) {
        if (pending == null || selected != null || selectingExport != export)
            return;
        if (choice == MailViews.NoDocument.CANCELED) {
            pending = null;
            return;
        }
        selected = choice;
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
        var choice = selected;
        boolean export = selectingExport;
        pending = null;
        selected = null;
        if (!ready(token))
            return;
        if (!(choice instanceof MailViews.Document document)) {
            notice(R.string.mail_document_refused);
            return;
        }
        Uri uri = document.uri();
        var source = received;
        var context = requireContext().getApplicationContext();
        String prompt = getString(export ? R.string.mail_confirm_save : R.string.mail_confirm_attach)
                + "\n\n" + getString(R.string.mail_document_provider, uri.getAuthority());
        confirm(prompt, () -> {
            if (!export && !locked && attached == null) {
                start(token, MailTask.Kind.IMPORT,
                        task -> new Added(task.document(context, uri, null)));
            } else if (export && source != null && received == source && source.attachment != null) {
                // A canceled writer can outlive the displayed message.
                byte[] copy = source.attachment.clone();
                boolean admitted = false;
                try {
                    admitted = start(token, MailTask.Kind.EXPORT, task -> {
                        try {
                            task.document(context, uri, copy);
                            return new Notice(R.string.mail_saved);
                        } finally {
                            MailMessage.wipe(copy);
                        }
                    });
                } finally {
                    if (!admitted)
                        MailMessage.wipe(copy);
                }
            }
        });
    }

    private sealed interface Outcome permits Notice, Loaded, Listed, Added {}
    private record Notice(@StringRes int label) implements Outcome {}
    private record Loaded(MailMessage mail) implements Outcome {}
    private record Listed(MailInbox inbox) implements Outcome {}
    private record Added(byte[] data) implements Outcome {}
    private interface Work {
        Outcome perform(MailTask task) throws IOException;
    }

    private void editing(boolean enabled) {
        MailViews.editing(column, enabled);
        if (enabled && locked)
            lock(true);
        if (enabled)
            cancel.setOnClickListener(null);
        cancel.setEnabled(true);
        cancel.setVisibility(enabled ? View.GONE : View.VISIBLE);
    }

    // Transport closure, cancellation and timeout all consult the
    // same receipt, even if the worker has not posted its result.
    private static Notice outcome(MailTask task) {
        int label = switch (task.kind) {
        case SEND -> switch (task.submission.finish()) {
            case ACCEPTED -> R.string.mail_sent;
            case UNKNOWN -> R.string.mail_uncertain;
            case REJECTED -> R.string.mail_rejected;
            case READY, NOT_SENT -> R.string.mail_not_sent;
        };
        case EXPORT -> R.string.mail_export_unknown;
        case READ, LIST -> R.string.mail_refresh_required;
        case IMPORT -> R.string.mail_failed;
        };
        return new Notice(label);
    }

    private static void discard(Outcome result) {
        if (result instanceof Loaded loaded && loaded.mail() != null)
            MailMessage.wipe(loaded.mail().attachment);
        if (result instanceof Added added)
            MailMessage.wipe(added.data());
    }

    /*
     * Start one bounded MailTask and disable the form. The result is
     * posted to main with a weak fragment reference and accepted only
     * while the same task and view token are current. A failed lane
     * admission restores the form and reports the failure.
     */
    private boolean start(UiDialogEpoch.Token token, MailTask.Kind kind, Work work) {
        if (!ready(token))
            return false;
        var task = new MailTask(kind);
        var owner = new WeakReference<>(this);
        active = task;
        cancel.setOnClickListener(v -> {
            if (active == task && dialogs.isCurrent(token))
                stopTask();
        });
        editing(false);
        notice(R.string.mail_busy);
        boolean started = task.start(() -> {
            Outcome candidate = null;
            try {
                candidate = work.perform(task);
                task.check();
            } catch (IOException | RuntimeException ignored) {
                discard(candidate);
                candidate = outcome(task);
            }
            Outcome result = candidate;
            if (!MAIN.post(() -> deliver(owner, token, task, result)))
                discard(result);
        }, () -> deliver(owner, token, task, outcome(task)));
        if (!started) {
            editing(true);
            active = null;
            notice(R.string.mail_failed);
        }
        return started;
    }

    private static void deliver(WeakReference<MailFragment> ref, UiDialogEpoch.Token token,
            MailTask task, Outcome result) {
        MailFragment screen = ref.get();
        if (screen == null || screen.active != task || !screen.dialogs.isCurrent(token)) {
            discard(result);
            return;
        }
        screen.active = null;
        screen.editing(true);
        screen.render(result);
    }

    private void render(Outcome result) {
        switch (result) {
        case Notice notice -> {
            int label = notice.label();
            if (label == R.string.mail_sent)
                clearEditor();
            else if (label == R.string.mail_uncertain)
                lock(true);
            else if (label == R.string.mail_refresh_required)
                forgetInbox();
            notice(label);
        }
        case Listed listed -> showInbox(listed.inbox());
        case Loaded loaded -> {
            clearMessage();
            received = loaded.mail();
            if (received == null) {
                forgetInbox();
                status.setText(R.string.mail_empty);
            } else {
                status.setText(null);
                showMessage(0);
            }
        }
        case Added added -> {
            attachment(added.data());
            notice(R.string.mail_attached);
        }
        }
    }

    private void stopTask() {
        var task = active;
        if (task == null)
            return;
        active = null;
        task.cancel();
        editing(true);
        render(outcome(task));
    }

    /*
     * Leaving the screen cancels active work and preserves the last
     * known submission outcome. Retiring the view epoch on destroy
     * prevents late results from reaching the detached view.
     */
    @Override
    public void onStop() {
        dialogs.dismissDialogs();
        stopTask();
        super.onStop();
    }

    private void release() {
        dialogs.retireView();
        if (active != null)
            active.cancel();
        active = null;
        pending = null;
        selected = null;
        if (accountField != null) {
            accountField.setText(null);
            accountField = null;
        }
        if (account != null) {
            clearMessage();
            forgetInbox();
            clearEditor();
            for (var draft : drafts)
                MailMessage.wipe(draft.file());
            drafts.clear();
        }
        account = null;
        locked = false;
        reader = mailbox = composer = editor = draftsPanel = rows = details = null;
        number = recipient = cc = bcc = subject = body = null;
        attachmentInfo = status = null;
        attach = inspect = remove = cancel = unlock = null;
        column.removeAllViews();
    }

    @Override
    public void onDestroyView() {
        release();
        column = null;
        scroll = null;
        UiAppearance.releasePrivate(requireActivity(), this);
        super.onDestroyView();
    }
}
