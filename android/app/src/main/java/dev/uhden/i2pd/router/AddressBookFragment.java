/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: AddressBookFragment.
 *
 * Native Material address-book list, add-or-replace dialogs and
 * subscription source administration. The screen talks only through
 * RouterViewModel's worker-backed JNI bridge; it never reads
 * address-book files, key material or storage paths.
 */

package dev.uhden.i2pd.router;

import android.os.Bundle;
import android.content.DialogInterface;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.checkbox.MaterialCheckBox;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;

/**
 * Bounded address-book administration; no files or native handles reach
 * the UI.
 *
 * <p>Every read and mutation is a request to {@link RouterViewModel},
 * which owns the worker hop into the daemon-owned administrative queue;
 * this fragment never touches native code, address-book files, key
 * material or storage paths, and the returned strings are treated as
 * untrusted display text.</p>
 *
 * <p><b>Lifecycle and async results.</b> All work runs on the main
 * thread except the bridge call itself. List callbacks capture
 * {@link #generation} and writes retain the approving view and
 * session. A late reply cannot update a replacement view. {@link
 * #busy} keeps one mutation in flight, while the independent list
 * refresh keeps its slot until both address and subscription reads
 * complete. While either request is outstanding every mutation returns
 * early, so a double tap cannot enqueue two mutations for the same
 * name.</p>
 *
 * <p>Dialogs capture view authority when opened, recheck admission when
 * clicked and are dismissed when that view is destroyed. A dialog from
 * an old view can never submit work through its recreated successor.</p>
 *
 * <p><b>Bounds.</b> The fields allow one overflow code point for
 * validation against {@link RuntimeAdminPolicy}. At most 200 address rows
 * and 200 blocked patterns are materialised as views; the lists are
 * display views of daemon state, never an authority that is edited in
 * place.</p>
 */
public final class AddressBookFragment extends Fragment {
    /* Bounds enforced by the native JNI entry points. */
    private static final int MAX_NAME = RuntimeAdminPolicy.MAX_ADDRESS_NAME;
    private static final int MAX_DESTINATION = RuntimeAdminPolicy.MAX_DESTINATION;
    private static final int MAX_SUBSCRIPTION_URL = RuntimeAdminPolicy.MAX_SUBSCRIPTION_URL;

    /* Both list reads must finish before a mutation can replace the busy slot. */
    static final class RefreshTracker {
        private int pending;

        boolean begin(int reads) {
            if (pending != 0 || reads <= 0)
                return false;
            pending = reads;
            return true;
        }

        boolean complete() {
            if (pending > 0)
                --pending;
            return pending == 0;
        }

        boolean active() {
            return pending > 0;
        }

        void reset() {
            pending = 0;
        }
    }

    private RouterViewModel model;
    private LinearLayout rows;
    private LinearLayout subscriptionRows;
    private TextView status;
    private boolean busy;
    private boolean refreshAddressEmpty;
    private final RefreshTracker refreshTracker = new RefreshTracker();
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    /*
     * View generation. Bridge callbacks are asynchronous, so the ones
     * that rebuild a row list capture the current value and discard
     * their result once {@link #onDestroyView()} has incremented it; a
     * late result must never address a released list or a detached
     * view.
     */
    private int generation;
    private int pickerOwner = -1;
    private HostsTransfer.Review exportReview;
    private final ActivityResultLauncher<String[]> openHosts = registerForActivityResult(
            new ActivityResultContracts.OpenDocument(), uri -> documentSelected(uri, false));
    private final ActivityResultLauncher<String> saveHosts =
            registerForActivityResult(new ActivityResultContracts.CreateDocument("text/plain"),
                    uri -> documentSelected(uri, true));

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle state) {
        UiAppearance.acquirePrivate(requireActivity(), this);
        dialogs.openView();
        model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        ScrollView scroll = column.scroll();
        LinearLayout content = column.content();
        status = UiFactory.statusText(requireContext(), "");
        content.addView(status);
        button(content, R.string.address_book_refresh, ignored -> refresh(), false);
        button(content, R.string.book_search, ignored -> searchDialog(), false);
        button(content, R.string.address_book_add, ignored -> addDialog(), false);
        button(content, R.string.address_book_block, ignored -> blockDialog(), true);
        button(content, R.string.address_book_blocked_list, ignored -> blockedDialog(), false);
        button(content, R.string.book_review, ignored -> review(""), false);
        button(content, R.string.address_book_conflicts, ignored -> loadConflicts(), false);
        button(content, R.string.hosts_import, ignored -> chooseDocument(null), false);
        button(content, R.string.hosts_export, ignored -> filterExport(), false);
        rows = new LinearLayout(requireContext());
        rows.setOrientation(LinearLayout.VERTICAL);
        content.addView(rows);

        content.addView(UiFactory.sectionHeading(
                requireContext(), getString(R.string.address_book_subscriptions)));
        button(content, R.string.address_book_subscription_add,
                ignored -> addSubscriptionDialog(), false);
        subscriptionRows = new LinearLayout(requireContext());
        subscriptionRows.setOrientation(LinearLayout.VERTICAL);
        content.addView(subscriptionRows);
        RouterViewModel.HostsPicker picker = model.hostsPicker();
        if (picker != null) {
            if (!picker.export()
                    || (picker.ticket().matches("[0-9a-f]{32}") && picker.bytes() > 0
                            && picker.bytes() <= HostsTransfer.MAX_EXPORT)) {
                pickerOwner = generation;
                exportReview = picker.export()
                        ? new HostsTransfer.Review(picker.ticket(), picker.bytes(), 0, 0, 0, 0, 0)
                        : null;
                busy = true;
                status.setText(R.string.address_book_loading);
            } else {
                model.clearHostsPicker();
            }
        }
        return scroll;
    }

    private boolean changingConfigurations() {
        return getActivity() != null && getActivity().isChangingConfigurations();
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle state) {
        super.onViewCreated(view, state);
        model.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            if (!Boolean.TRUE.equals(connected))
                dialogs.changeSession();
        });
        UiTransientDialogs.watchRouter(this, model, dialogs::changeSession);
    }

    @Override
    public void onStop() {
        // The system picker belongs to the view model. Only close
        // in-app dialogs and revoke their pending choices here.
        dialogs.changeSession();
        super.onStop();
    }

    @Override
    public void onResume() {
        super.onResume();
        refresh();
    }

    @Override
    public void onDestroyView() {
        dialogs.retireView();
        if (!changingConfigurations()) {
            cancelHosts(exportReview);
            exportReview = null;
            pickerOwner = -1;
            if (model != null)
                model.clearHostsPicker();
        }
        ++generation;
        busy = false;
        refreshTracker.reset();
        rows = null;
        subscriptionRows = null;
        status = null;
        UiAppearance.releasePrivate(requireActivity(), this);
        super.onDestroyView();
    }

    private void button(LinearLayout parent, int label, View.OnClickListener action) {
        button(parent, label, action, false);
    }

    private void button(LinearLayout parent, int label, View.OnClickListener action, boolean danger) {
        MaterialButton button = danger ? UiFactory.dangerTonalButton(requireContext())
                                       : UiFactory.button(requireContext());
        button.setText(label);
        int owner = generation;
        button.setOnClickListener(view -> {
            if (owner == generation && view.isAttachedToWindow() && UiFactory.canPresent(this))
                action.onClick(view);
        });
        parent.addView(button);
    }

    /*
     * Reload address rows and subscription sources, then rebuild both
     * lists.
     *
     * <p>Main thread. Single-flight through {@link #refreshTracker}; the
     * two bridge callbacks are independent, so either list can render
     * before the other, but the refresh slot clears only after both
     * finish. Both capture {@link #generation} and discard a result that
     * arrives after the view was destroyed. Row text is the daemon's
     * {@code name|destination| blinded} line and is used verbatim for
     * display only; a row click opens a removal confirmation instead of
     * mutating the book.</p>
     */
    private void refresh() {
        if (blocked() || status == null || !refreshTracker.begin(2))
            return;
        refreshAddressEmpty = false;
        status.setText(R.string.address_book_loading);
        int expected = generation;
        model.readAddressBook(response -> {
            if (expected != generation || status == null || !isAdded())
                return;
            rows.removeAllViews();
            int count = 0;
            for (String line : (response == null ? "" : response).split("\\n")) {
                String[] fields = line.split("\\|", -1);
                if (fields.length != 3 || fields[0].isEmpty() || fields[1].isEmpty())
                    continue;
                String name = fields[0];
                String destination = fields[1];
                boolean blinded = "1".equals(fields[2]);
                MaterialButton row = UiFactory.button(requireContext());
                if (blinded) {
                    String qualifier = getString(R.string.address_book_blinded);
                    row.setText(getString(
                            R.string.address_book_entry_row_blinded, name, destination, qualifier));
                    UiFactory.applyRowSemantics(row,
                            getString(R.string.address_book_entry_accessibility_blinded, name,
                                    destination, qualifier));
                } else {
                    row.setText(getString(R.string.address_book_entry_row, name, destination));
                    UiFactory.applyRowSemantics(row,
                            getString(
                                    R.string.address_book_entry_accessibility, name, destination));
                }
                row.setOnClickListener(ignored -> {
                    if (expected == generation && row.getParent() == rows)
                        removeDialog(name);
                });
                rows.addView(row);
                if (!blinded)
                    button(rows, R.string.book_choices, ignored -> review(name));
                if (++count >= 200)
                    break;
            }
            refreshAddressEmpty = count == 0;
            finishRefreshRead();
        });
        model.readSubscriptions(response -> {
            if (expected != generation || subscriptionRows == null || status == null || !isAdded())
                return;
            subscriptionRows.removeAllViews();
            java.util.List<String> urls =
                    RuntimeAdminPolicy.parseSubscriptions(response == null ? "" : response);
            for (String url : urls) {
                MaterialButton row = UiFactory.button(requireContext());
                row.setText(url);
                row.setOnClickListener(ignored -> {
                    if (expected == generation && row.getParent() == subscriptionRows)
                        removeSubscription(url);
                });
                subscriptionRows.addView(row);
            }
            if (urls.isEmpty()) {
                subscriptionRows.addView(UiFactory.emptyState(requireContext(),
                        getString(R.string.address_book_subscriptions_empty)));
            }
            finishRefreshRead();
        });
    }

    private void finishRefreshRead() {
        if (!refreshTracker.complete() || status == null)
            return;
        if (refreshAddressEmpty)
            status.setText(R.string.address_book_empty);
        else
            status.setText("");
    }

    private boolean blocked() {
        return busy || refreshTracker.active();
    }

    private void addDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        var column = UiFactory.scrollingColumn(requireContext());
        var form = column.content();
        var nameField = UiFactory.field(
                requireContext(), R.string.address_book_name, MAX_NAME, false);
        form.addView(nameField.layout());
        var destinationField = UiFactory.field(
                requireContext(), R.string.address_book_destination, MAX_DESTINATION, false);
        form.addView(destinationField.layout());
        // The daemon never re-points an existing name for a plain add;
        // the checkbox is the explicit overwrite request.
        MaterialCheckBox replace = new MaterialCheckBox(requireContext());
        replace.setText(R.string.address_book_replace_hint);
        form.addView(replace);

        AlertDialog dialog = showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setTitle(R.string.address_book_add)
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, null));
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(dialogToken))
                return;
            String cleanName =
                    UiFactory.trimmed(String.valueOf(nameField.input().getText()), MAX_NAME);
            String cleanDestination = UiFactory.trimmed(
                    String.valueOf(destinationField.input().getText()), MAX_DESTINATION);
            boolean validName = RuntimeAdminPolicy.isValidAddressName(cleanName);
            boolean validDestination =
                    RuntimeAdminPolicy.isValidDestination(cleanDestination);
            UiFactory.setFieldError(nameField,
                    validName ? null : getString(R.string.address_book_invalid));
            UiFactory.setFieldError(destinationField,
                    validDestination ? null : getString(R.string.address_book_invalid));
            if (!validName || !validDestination)
                return;
            dialog.dismiss();
            submitAdd(cleanName, cleanDestination, replace.isChecked());
        });
    }

    /*
     * Validate and submit one add-or-replace request.
     *
     * <p>The name and destination are trimmed and checked against the
     * native bounds before any request is queued; an invalid pair is
     * reported locally and never reaches the daemon. {@code replace} is
     * a request to review an overwrite. A plain add never re-points an
     * existing name, and an {@code Exists} outcome is answered with a
     * separate confirmation rather than a silent second write. Outcome
     * tokens are matched against {@link RuntimeAdminPolicy}; nothing is
     * assumed about their text.</p>
     */
    private void submitAdd(String name, String destination, boolean replace) {
        if (blocked() || status == null)
            return;
        String cleanName = UiFactory.trimmed(name, MAX_NAME);
        String cleanDestination = UiFactory.trimmed(destination, MAX_DESTINATION);
        if (!RuntimeAdminPolicy.isValidAddressName(cleanName)
                || !RuntimeAdminPolicy.isValidDestination(cleanDestination)) {
            status.setText(R.string.address_book_invalid);
            return;
        }
        busy = true;
        status.setText(R.string.address_book_saving);
        var token = dialogs.token();
        model.addAddressChecked(cleanName, cleanDestination, false, outcome -> {
            if (!finishWrite(token))
                return;
            if (RuntimeAdminPolicy.isOk(outcome)) {
                status.setText(R.string.address_book_added);
                refresh();
            } else if (RuntimeAdminPolicy.isExists(outcome)) {
                // The daemon reports the existing name instead of
                // silently overwriting it; offer the explicit
                // replacement.
                status.setText(R.string.address_book_exists);
                if (replace && maySubmitDialog(token))
                    confirmReplace(cleanName, cleanDestination);
            } else if ("invalid".equals(outcome)) {
                status.setText(R.string.address_book_invalid);
            } else {
                status.setText(R.string.address_book_failed);
            }
        });
    }

    private void confirmReplace(String name, String destination) {
        int owner = generation;
        var token = dialogs.token();
        busy = true;
        model.addressReview("ADDRESS-FIND a " + name + " 0 *", raw -> {
            if (owner != generation || status == null || !isAdded())
                return;
            busy = false;
            if (!maySubmitDialog(token))
                return;
            String[] lines = raw == null ? new String[0] : raw.split("\n");
            if (lines.length < 3 || !lines[0].matches("revision=[1-9][0-9]{0,19}")
                    || !lines[2].regionMatches(
                            true, 0, "entry=" + name + "|", 0, 7 + name.length())) {
                status.setText(R.string.address_book_failed);
                return;
            }
            confirmRevision(name, destination, lines[0].substring(9), lines[2].substring(6));
        });
    }

    private void confirmRevision(String name, String destination, String revision, String current) {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setMessage(getString(R.string.address_book_replace_confirm, name) + "\n"
                                + current)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_replace_hint, (dialog, which) -> {
                            if (maySubmitDialog(dialogToken))
                                submitDecision(dialogToken,
                                        "ADMIN ADDRESS-CAS " + revision + " " + name + " "
                                                + destination);
                        }));
    }

    private void searchDialog() {
        searchDialog(null);
    }

    private void searchDialog(String aliases) {
        if (blocked())
            return;
        var token = dialogs.token();
        var choices = aliases == null
                ? RuntimeAdminPolicy.BookSource.values()
                : new RuntimeAdminPolicy.BookSource[] {RuntimeAdminPolicy.BookSource.PUBLIC,
                          RuntimeAdminPolicy.BookSource.FEED,
                          RuntimeAdminPolicy.BookSource.UNKNOWN};
        String[] names = new String[choices.length];
        for (int i = 0; i < names.length; ++i) {
            names[i] = getString(switch (choices[i]) {
                case PUBLIC -> R.string.book_public;
                case FEED -> R.string.book_feed;
                case UNKNOWN -> R.string.book_unknown;
                case PRIVATE -> R.string.book_private;
            });
        }
        showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(aliases == null ? R.string.book_search : R.string.book_aliases)
                        .setItems(names,
                                (dialog, index) -> {
                                    if (!maySubmitDialog(token))
                                        return;
                                    if (aliases == null)
                                        searchPrefix(choices[index], names[index]);
                                    else {
                                        String query = choices[index].aliases(aliases);
                                        if (query != null)
                                            search(query, "0 *");
                                    }
                                })
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void searchPrefix(RuntimeAdminPolicy.BookSource source, String title) {
        var token = dialogs.token();
        var field = UiFactory.field(requireContext(), R.string.book_query,
                source == RuntimeAdminPolicy.BookSource.PRIVATE ? 67 : MAX_NAME, false);
        AlertDialog dialog = showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(title)
                        .setView(field.layout())
                        .setPositiveButton(R.string.book_search, null)
                        .setNegativeButton(R.string.action_cancel, null),
                source == RuntimeAdminPolicy.BookSource.PRIVATE);
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(token))
                return;
            String query = source.query(String.valueOf(field.input().getText()));
            if (query == null) {
                UiFactory.setFieldError(field, getString(R.string.address_book_invalid));
                return;
            }
            UiFactory.clearFieldError(field);
            dialog.dismiss();
            search(query, "0 *");
        });
    }

    private void search(String query, String cursor) {
        search(query, cursor, false);
    }

    private void search(String query, String cursor, boolean restarted) {
        int owner = generation;
        var token = dialogs.token();
        busy = true;
        model.addressReview(query + " " + cursor, raw -> {
            if (generation != owner || status == null || !isAdded())
                return;
            busy = false;
            if (!maySubmitDialog(token))
                return;
            if (!restarted && RuntimeAdminPolicy.restartBook(cursor, raw)) {
                search(query, "0 *", true);
                return;
            }
            String[] lines = raw == null ? new String[0] : raw.split("\n");
            if (lines.length < 2 || lines.length > 12
                    || !RuntimeAdminPolicy.bookRevision(cursor, lines[0])
                    || !lines[1].matches("next=[A-Za-z0-9_.-]{0,255}")) {
                status.setText(R.string.address_book_failed);
                return;
            }
            boolean personal = query.startsWith("ADDRESS-FIND p ");
            var results =
                    UiFactory.review(requireContext())
                            .setTitle(restarted ? R.string.book_restarted : R.string.book_search)
                            .setNegativeButton(R.string.action_cancel, null);
            if (lines.length == 2)
                results.setMessage(R.string.book_no_choices);
            else {
                String[] labels = new String[lines.length - 2];
                String[] names = new String[labels.length];
                for (int i = 0; i < labels.length; ++i) {
                    if (!lines[i + 2].startsWith("entry="))
                        return;
                    var fields = lines[i + 2].substring(6).split("\\|", -1);
                    if (fields.length != 3 || !fields[0].matches("[A-Za-z0-9_.-]{1,255}")
                            || !fields[1].matches("[A-Za-z2-7]{1,255}")
                            || !fields[2].matches(personal ? "p|shadow" : "u|f")) {
                        status.setText(R.string.address_book_failed);
                        return;
                    }
                    names[i] = fields[0];
                    int source = switch (fields[2]) {
                        case "u" -> R.string.book_unknown;
                        case "f" -> R.string.book_feed;
                        case "shadow" -> R.string.book_shadow;
                        default -> R.string.book_private;
                    };
                    labels[i] = fields[0] + " · " + getString(source) + "\n" + fields[1];
                }
                results.setItems(labels, (d, which) -> {
                    if (!maySubmitDialog(token))
                        return;
                    String name = names[which];
                    if (personal)
                        privateBinding(lines[0].substring(9), "- " + name);
                    else
                        review(name);
                });
            }
            if (lines[1].length() > 5)
                results.setPositiveButton(R.string.book_more, (d, w) -> {
                    if (maySubmitDialog(token))
                        search(query, lines[0].substring(9) + " " + lines[1].substring(5));
                });
            if (personal)
                results.setNeutralButton(R.string.address_book_save, (d, w) -> {
                    if (maySubmitDialog(token))
                        privateBinding(lines[0].substring(9), "+ ");
                });
            showDialog(token, results, personal);
        });
    }

    private void privateBinding(String revision, String initial) {
        var token = dialogs.token();
        if (!maySubmitDialog(token))
            return;
        var field = UiFactory.field(requireContext(), R.string.private_binding, 686, false);
        field.input().setText(initial);
        var shadow = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        shadow.setText(R.string.private_shadow);
        var column = UiFactory.scrollingColumn(requireContext());
        var form = column.content();
        form.addView(field.layout());
        form.addView(shadow);
        AlertDialog dialog = showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(R.string.private_binding)
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, null),
                true);
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(token))
                return;
            String line = String.valueOf(field.input().getText());
            boolean add = line.matches("[+] [A-Za-z0-9_.-]{1,67} [A-Za-z0-9~=-]{516,616}");
            if (!add && !line.matches("- [A-Za-z0-9_.-]{1,67}")) {
                UiFactory.setFieldError(field, getString(R.string.address_book_invalid));
                return;
            }
            UiFactory.clearFieldError(field);
            dialog.dismiss();
            submitDecision(token,
                    (add ? "ADMIN PRIVATE-BIND " : "ADMIN PRIVATE-REMOVE ") + revision
                            + (shadow.isChecked() ? " shadow " : " strict ")
                            + line.substring(2));
        });
    }

    private void addSubscriptionDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        var field = UiFactory.field(requireContext(), R.string.address_book_subscription_hint,
                MAX_SUBSCRIPTION_URL, false);
        AlertDialog dialog = showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setTitle(R.string.address_book_subscription_add)
                        .setView(field.layout())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, null));
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(dialogToken))
                return;
            String url = UiFactory.trimmed(
                    String.valueOf(field.input().getText()), MAX_SUBSCRIPTION_URL);
            if (!RuntimeAdminPolicy.isValidSubscriptionUrl(url)) {
                UiFactory.setFieldError(
                        field, getString(R.string.address_book_subscription_failed));
                return;
            }
            UiFactory.clearFieldError(field);
            dialog.dismiss();
            submitSubscription(url, true);
        });
    }

    private void submitSubscription(String url, boolean add) {
        if (blocked() || status == null)
            return;
        if (!RuntimeAdminPolicy.isValidSubscriptionUrl(url)) {
            status.setText(R.string.address_book_subscription_failed);
            return;
        }
        busy = true;
        var token = dialogs.token();
        model.subscriptionCommand(url, add, outcome -> {
            if (!finishWrite(token))
                return;
            var reply = AdminReply.subscription(outcome);
            status.setText(UiText.adminNotice(reply,
                    add ? R.string.address_book_subscription_added
                        : R.string.address_book_subscription_removed,
                    R.string.address_book_subscription_failed));
            if (reply == AdminReply.OK)
                refresh();
        });
    }

    private void removeSubscription(String url) {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setMessage(
                                getString(R.string.address_book_subscription_remove) + "\n" + url)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(
                                R.string.address_book_subscription_remove, (dialog, which) -> {
                                    if (maySubmitDialog(dialogToken))
                                        submitSubscription(url, false);
                                }));
    }

    private void blockDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        var field = UiFactory.field(
                requireContext(), R.string.address_book_block_hint, MAX_NAME, false);
        AlertDialog dialog = showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setTitle(R.string.address_book_block)
                        .setView(field.layout())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, null));
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(dialogToken))
                return;
            String pattern =
                    UiFactory.trimmed(String.valueOf(field.input().getText()), MAX_NAME);
            if (!RuntimeAdminPolicy.isValidBlockedPattern(pattern)) {
                UiFactory.setFieldError(field, getString(R.string.address_book_block_failed));
                return;
            }
            UiFactory.clearFieldError(field);
            dialog.dismiss();
            busy = true;
            model.blockAddress(pattern, blocked -> {
                if (!finishWrite(dialogToken))
                    return;
                status.setText(blocked ? R.string.address_book_blocked
                                       : R.string.address_book_block_failed);
                if (blocked)
                    refresh();
            });
        });
    }

    private void blockedDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        // The listing is asynchronous. Both its reply and its later
        // click must remain authorized by the view that requested it.
        final int expected = generation;
        busy = true;
        model.readBlockedAddresses(response -> {
            if (expected != generation || status == null || !isAdded())
                return;
            busy = false;
            if (!maySubmitDialog(dialogToken))
                return;
            java.util.ArrayList<String> patterns = new java.util.ArrayList<>();
            for (String line : (response == null ? "" : response).split("\\n")) {
                if (!line.isEmpty() && patterns.size() < 200)
                    patterns.add(line);
            }
            if (patterns.isEmpty()) {
                status.setText(R.string.address_book_blocked_empty);
                return;
            }
            showDialog(dialogToken,
                    UiFactory.review(requireContext())
                            .setTitle(R.string.address_book_blocked_list)
                            .setItems(patterns.toArray(new String[0]),
                                    (dialog, which) -> {
                                        String pattern = patterns.get(which);
                                        if (!maySubmitDialog(dialogToken))
                                            return;
                                        busy = true;
                                        model.unblockAddress(pattern, unblocked -> {
                                            if (!finishWrite(dialogToken))
                                                return;
                                            status.setText(unblocked
                                                            ? R.string.address_book_unblocked
                                                            : R.string.address_book_block_failed);
                                            if (unblocked)
                                                refresh();
                                        });
                                    })
                            .setNegativeButton(R.string.action_cancel, null));
        });
    }

    /** Hold only the current view's temporary document selection. */
    private void chooseDocument(HostsTransfer.Review plan) {
        if (blocked() || status == null || !UiFactory.canPresent(this) || pickerOwner != -1)
            return;
        busy = true;
        pickerOwner = generation;
        exportReview = plan;
        try {
            model.saveHostsPicker(plan != null, plan == null ? "" : plan.ticket(),
                    plan == null ? 0 : plan.bytes());
            if (plan == null)
                openHosts.launch(new String[] {"text/plain", "application/octet-stream"});
            else
                saveHosts.launch("hosts.txt");
        } catch (RuntimeException unavailable) {
            busy = false;
            pickerOwner = -1;
            exportReview = null;
            model.clearHostsPicker();
            cancelHosts(plan);
            status.setText(R.string.hosts_failed);
        }
    }

    private void documentSelected(android.net.Uri uri, boolean save) {
        int owner = pickerOwner;
        if (owner == -1)
            return;
        pickerOwner = -1;
        model.clearHostsPicker();
        var plan = exportReview;
        exportReview = null;
        if (owner != generation || !isAdded() || status == null) {
            cancelHosts(plan);
            return;
        }
        busy = false;
        if (uri == null || !"content".equals(uri.getScheme()) || save != (plan != null)) {
            cancelHosts(plan);
            if (status != null)
                status.setText("");
            return;
        }
        if (!save) {
            previewHosts("HOSTS-IMPORT " + uri, false);
            return;
        }
        busy = true;
        model.addressReview(
                "HOSTS-SAVE " + plan.ticket() + " " + plan.bytes() + " " + uri, outcome -> {
                    if (generation != owner || !isAdded() || status == null)
                        return;
                    busy = false;
                    status.setText(
                            "ok".equals(outcome) ? R.string.hosts_saved : R.string.hosts_failed);
                });
    }

    private void cancelHosts(HostsTransfer.Review plan) {
        if (plan != null && model != null)
            model.addressReview("HOSTS-CANCEL " + plan.ticket(), ignored -> {});
    }

    private void filterExport() {
        if (blocked() || status == null)
            return;
        var token = dialogs.token();
        var column = UiFactory.scrollingColumn(requireContext());
        var content = column.content();
        content.addView(UiFactory.heading(requireContext(), getString(R.string.hosts_scope)));
        final HostsExportFilter.Scope[] selected = {HostsExportFilter.Scope.ALL};
        String[] scopeLabels = {getString(R.string.hosts_scope_all),
                getString(R.string.hosts_scope_feeds), getString(R.string.hosts_scope_other)};
        var choices = UiFactory.choiceGroup(requireContext(), scopeLabels, 0, index -> {
            if (index >= 0 && index < HostsExportFilter.Scope.values().length)
                selected[0] = HostsExportFilter.Scope.values()[index];
        });
        content.addView(choices.group());
        var prefix = UiFactory.field(requireContext(), R.string.hosts_prefix, MAX_NAME, false);
        prefix.layout().setHelperText(getString(R.string.hosts_prefix_helper));
        prefix.input().setText("*");
        content.addView(prefix.layout());
        var alternatives = new MaterialCheckBox(requireContext());
        alternatives.setText(R.string.hosts_alternatives);
        content.addView(alternatives);
        AlertDialog dialog = showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(R.string.hosts_export)
                        .setView(column.scroll())
                        .setPositiveButton(R.string.hosts_review, null)
                        .setNegativeButton(R.string.action_cancel, null),
                true);
        if (dialog == null)
            return;
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!dialog.isShowing() || !maySubmitDialog(token))
                return;
            String command = HostsExportFilter.command(selected[0], alternatives.isChecked(),
                    String.valueOf(prefix.input().getText()));
            if (command == null) {
                UiFactory.setFieldError(prefix, getString(R.string.hosts_prefix_invalid));
                prefix.input().requestFocus();
                return;
            }
            UiFactory.clearFieldError(prefix);
            dialog.dismiss();
            previewHosts(command, true);
        });
    }

    private void previewHosts(String command, boolean save) {
        int owner = generation;
        var token = dialogs.token();
        busy = true;
        model.addressReview(command, raw -> {
            var plan = HostsTransfer.parse(raw);
            if (generation == owner)
                busy = false;
            if (generation != owner || !maySubmitDialog(token)) {
                cancelHosts(plan);
                return;
            }
            if (plan == null) {
                status.setText(R.string.hosts_failed);
                return;
            }
            String summary = save
                    ? getString(R.string.hosts_export_summary, plan.records(), plan.missing())
                    : getString(R.string.hosts_import_summary, plan.records(), plan.duplicates(),
                              plan.conflicts(), plan.blocked());
            if (plan.records() == 0) {
                status.setText(summary);
                cancelHosts(plan);
                return;
            }
            // Until the operator accepts the review, this dialog
            // owns the exact ticket. Any dismissal releases it.
            boolean[] accepted = {false};
            showDialog(token,
                    UiFactory.review(requireContext())
                            .setTitle(R.string.hosts_review)
                            .setMessage(summary)
                            .setPositiveButton(save ? R.string.hosts_export : R.string.hosts_import,
                                    (d, w) -> {
                                        if (!maySubmitDialog(token) || accepted[0]
                                                || !(d instanceof android.app.Dialog window)
                                                || !window.isShowing() || pickerOwner != -1)
                                            return;
                                        accepted[0] = true;
                                        if (save)
                                            chooseDocument(plan);
                                        else
                                            submitDecision(
                                                    token, "ADMIN HOSTS-APPLY " + plan.ticket());
                                    })
                            .setNegativeButton(R.string.action_cancel, null),
                    true, () -> {
                        if (!accepted[0])
                            cancelHosts(plan);
                    });
        });
    }

    private void review(String name) {
        if (blocked() || status == null
                || (!name.isEmpty() && !name.matches("[A-Za-z0-9_.-]{1,255}")))
            return;
        int expected = generation;
        var token = dialogs.token();
        busy = true;
        model.addressReview(name.isEmpty() ? "ADDRESS-PENDING" : "ADDRESS-CHOICES " + name, raw -> {
            if (generation != expected || !isAdded() || status == null)
                return;
            busy = false;
            if (!maySubmitDialog(token))
                return;
            var items = RuntimeAdminPolicy.decisions(name, raw);
            if (items.isEmpty()) {
                status.setText(R.string.book_no_choices);
                return;
            }
            String[] labels = new String[items.size()];
            for (int i = 0; i < items.size(); ++i)
                labels[i] = items.get(i).description();
            showDialog(token,
                    UiFactory.review(requireContext())
                            .setTitle(name.isEmpty() ? R.string.book_review : R.string.book_choices)
                            .setItems(labels,
                                    (dialog, index) -> {
                                        if (!maySubmitDialog(token))
                                            return;
                                        var item = items.get(index);
                                        if (!item.label().isEmpty()) {
                                            bindingActions(token, name, item);
                                            return;
                                        }
                                        showDialog(token,
                                                UiFactory.review(requireContext())
                                                        .setMessage(item.description())
                                                        .setPositiveButton(R.string.book_approve,
                                                                (d, w)
                                                                        -> submitDecision(token,
                                                                                item.accept()))
                                                        .setNeutralButton(R.string.book_reject,
                                                                (d, w)
                                                                        -> submitDecision(token,
                                                                                item.decline()))
                                                        .setNegativeButton(
                                                                R.string.action_cancel, null));
                                    })
                            .setNegativeButton(R.string.action_cancel, null));
        });
    }

    /*
     * Load one bounded conflict snapshot. The captured revision fences
     * every later action; a malformed or failed snapshot is never retried
     * automatically and never offers a resolution.
     */
    private void loadConflicts() {
        if (blocked() || status == null)
            return;
        busy = true;
        status.setText(R.string.address_book_conflicts_loading);
        int expected = generation;
        var token = dialogs.token();
        model.addressReview("ADDRESS-CONFLICTS 200", raw -> {
            if (expected != generation || status == null || !isAdded())
                return;
            busy = false;
            if (!maySubmitDialog(token)) {
                status.setText("");
                return;
            }
            var page = RuntimeAdminPolicy.addressConflicts(raw);
            if (page == null) {
                status.setText(R.string.address_book_conflict_failed);
                return;
            }
            if (page.rows().isEmpty()) {
                status.setText(page.truncated() ? R.string.address_book_conflicts_truncated
                                                : R.string.address_book_conflicts_empty);
                return;
            }
            if (page.truncated())
                status.setText(R.string.address_book_conflicts_truncated);
            else
                status.setText("");
            showConflictList(page);
        });
    }

    private void showConflictList(RuntimeAdminPolicy.AddressConflictPage page) {
        var token = dialogs.token();
        if (!maySubmitDialog(token))
            return;
        String none = getString(R.string.address_book_conflict_none);
        String[] labels = new String[page.rows().size()];
        for (int i = 0; i < labels.length; ++i) {
            var row = page.rows().get(i);
            labels[i] = getString(R.string.address_book_conflict_row, row.name(), row.offered(),
                    row.current().isEmpty() ? none : row.current());
        }
        showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(R.string.address_book_conflicts)
                        .setItems(labels,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(token) || which < 0
                                            || which >= page.rows().size())
                                        return;
                                    showConflictActions(
                                            token, page.revision(), page.rows().get(which));
                                })
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void showConflictActions(
            UiDialogEpoch.Token token, String revision, RuntimeAdminPolicy.AddressConflict row) {
        if (!maySubmitDialog(token))
            return;
        String none = getString(R.string.address_book_conflict_none);
        String unknown = getString(R.string.address_book_conflict_unknown_source);
        String details = getString(R.string.address_book_conflict_details, row.name(),
                row.offered(), row.current().isEmpty() ? none : row.current(),
                row.offeredSource().isEmpty() ? unknown : row.offeredSource(),
                row.currentSource().isEmpty() ? unknown : row.currentSource());
        showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(R.string.address_book_conflict_actions)
                        .setMessage(details)
                        .setPositiveButton(R.string.address_book_conflict_adopt,
                                (dialog, which) -> confirmConflict(token, revision, row, true))
                        .setNeutralButton(R.string.address_book_conflict_keep,
                                (dialog, which) -> confirmConflict(token, revision, row, false))
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void confirmConflict(UiDialogEpoch.Token token, String revision,
            RuntimeAdminPolicy.AddressConflict row, boolean adopt) {
        if (!maySubmitDialog(token))
            return;
        int title =
                adopt ? R.string.address_book_conflict_adopt : R.string.address_book_conflict_keep;
        String message = adopt
                ? getString(R.string.address_book_conflict_adopt_confirm, row.name(), row.offered())
                : getString(R.string.address_book_conflict_keep_confirm, row.name(), row.offered());
        showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(title)
                        .setMessage(message)
                        .setPositiveButton(title,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(token))
                                        return;
                                    String command = RuntimeAdminPolicy.conflictCommand(
                                            revision, row.name(), row.offered(), adopt);
                                    if (command == null) {
                                        status.setText(R.string.address_book_conflict_failed);
                                        return;
                                    }
                                    submitConflict(token, command, adopt);
                                })
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void submitConflict(UiDialogEpoch.Token token, String command, boolean adopt) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.addressReview(command, result -> {
            if (!finishWrite(token))
                return;
            var reply = AdminReply.read(command, result);
            status.setText(UiText.adminNotice(reply,
                    adopt ? R.string.address_book_conflict_adopted
                          : R.string.address_book_conflict_kept,
                    R.string.address_book_conflict_failed));
            if (reply == AdminReply.OK)
                refresh();
        });
    }

    private void bindingActions(
            UiDialogEpoch.Token token, String name, RuntimeAdminPolicy.AddressDecision item) {
        String[] actions = item.accept().isEmpty()
                ? new String[] {getString(R.string.book_aliases), getString(R.string.book_note)}
                : new String[] {getString(R.string.book_aliases), getString(R.string.book_note),
                          getString(R.string.book_promote), getString(R.string.book_drop)};
        showDialog(token,
                UiFactory.review(requireContext())
                        .setTitle(item.description())
                        .setItems(actions,
                                (d, index) -> {
                                    if (!maySubmitDialog(token))
                                        return;
                                    if (index == 0)
                                        searchDialog(item.label());
                                    else if (index == 1)
                                        editNote(token, name + " " + item.label());
                                    else if (!item.accept().isEmpty()) {
                                        String command =
                                                index == 2 ? item.accept() : item.decline();
                                        showDialog(token,
                                                UiFactory.review(requireContext())
                                                        .setMessage(item.description())
                                                        .setPositiveButton(actions[index],
                                                                (choice, w)
                                                                        -> submitDecision(
                                                                                token, command))
                                                        .setNegativeButton(
                                                                R.string.action_cancel, null));
                                    }
                                })
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void editNote(UiDialogEpoch.Token token, String binding) {
        int owner = generation;
        busy = true;
        model.addressReview("ADDRESS-NOTE " + binding, raw -> {
            if (generation != owner || status == null || !isAdded())
                return;
            busy = false;
            if (!maySubmitDialog(token))
                return;
            var note = RuntimeAdminPolicy.addressNote(raw);
            if (note == null) {
                status.setText(R.string.address_book_failed);
                return;
            }
            var field = UiFactory.field(requireContext(), R.string.book_note, 255, false);
            field.input().setText(note.text());
            AlertDialog dialog = showDialog(token,
                    UiFactory.review(requireContext())
                            .setTitle(binding)
                            .setMessage(R.string.book_note_hint)
                            .setView(field.layout())
                            .setPositiveButton(R.string.address_book_save, null)
                            .setNegativeButton(R.string.action_cancel, null),
                    true);
            if (dialog == null)
                return;
            dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
                if (!dialog.isShowing() || !maySubmitDialog(token))
                    return;
                var value = field.input().getText();
                String encoded = RuntimeAdminPolicy.noteToken(
                        value == null ? null : value.toString());
                if (encoded == null) {
                    UiFactory.setFieldError(field, getString(R.string.address_book_invalid));
                    return;
                }
                UiFactory.clearFieldError(field);
                dialog.dismiss();
                submitDecision(token,
                        "ADMIN ADDRESS-NOTE " + note.revision() + " " + binding + " " + encoded);
            });
        });
    }

    private void submitDecision(UiDialogEpoch.Token token, String request) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.addressReview(request, result -> {
            if (!finishWrite(token))
                return;
            var reply = AdminReply.read(request, result);
            if (reply == AdminReply.OK)
                refresh();
            else
                status.setText(UiText.adminNotice(reply, R.string.state_unknown,
                        R.string.address_book_failed));
        });
    }

    private void removeDialog(String name) {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        showDialog(dialogToken,
                UiFactory.review(requireContext())
                        .setMessage(getString(R.string.address_book_remove_confirm, name))
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_remove, (dialog, which) -> {
                            if (!maySubmitDialog(dialogToken))
                                return;
                            busy = true;
                            model.removeAddress(name, removed -> {
                                if (!finishWrite(dialogToken))
                                    return;
                                status.setText(removed ? R.string.address_book_removed
                                                       : R.string.address_book_failed);
                                if (removed)
                                    refresh();
                            });
                        }));
    }

    // A reply after a stop can release its own view's slot. If resume
    // already skipped a refresh while blocked, read the current session.
    private boolean finishWrite(UiDialogEpoch.Token token) {
        if (!dialogs.sameView(token))
            return false;
        busy = false;
        if (maySubmitDialog(token))
            return true;
        if (isResumed())
            refresh();
        return false;
    }

    private boolean maySubmitDialog(UiDialogEpoch.Token token) {
        return dialogs.maySubmit(token, status != null && UiFactory.canPresent(this), blocked());
    }

    /* Show one dialog owned by the captured view, never its successor. */
    @Nullable
    private AlertDialog showDialog(UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder) {
        return showDialog(token, builder, false);
    }

    @Nullable
    private AlertDialog showDialog(
            UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder, boolean privateDetail) {
        return showDialog(token, builder, privateDetail, () -> {});
    }

    @Nullable
    private AlertDialog showDialog(UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder,
            boolean privateDetail, Runnable release) {
        if (!maySubmitDialog(token)) {
            release.run();
            return null;
        }
        var dialog = builder.create();
        UiAppearance.protect(dialog);
        if (privateDetail) {
            var window = dialog.getWindow();
            if (window == null) {
                release.run();
                return null;
            }
            window.addFlags(android.view.WindowManager.LayoutParams.FLAG_SECURE);
        }
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null) {
            release.run();
            return null;
        }
        dialog.setOnDismissListener(ignored -> {
            dialogs.dismissed(registration);
            release.run();
        });
        try {
            dialog.show();
        } catch (RuntimeException failure) {
            dialog.setOnDismissListener(null);
            dialogs.dismissed(registration);
            release.run();
            throw failure;
        }
        return dialog;
    }
}
