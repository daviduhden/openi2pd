/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentsFragment.
 *
 * Administrative torrent screen that talks only through the bounded
 * {@link RouterViewModel} control commands: discovery, magnet add, SAF
 * import, DHT, creation status, priorities, trackers and comments.
 *
 * Closing the screen never stops the service or the torrents, and
 * picker state survives Activity or Fragment recreation through a
 * registered result launcher.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;
import java.util.Map;
import java.util.function.Consumer;

/**
 * Material Views for torrent administration through
 * {@link RouterViewModel}.
 *
 * <p>The fragment owns only its view and picker state; the service owns
 * torrent operations and continues when the screen closes.</p>
 *
 * <p>LiveData observers use the view lifecycle. Selected asynchronous
 * completions compare a view generation before updating controls after
 * recreation.</p>
 */
public final class TorrentsFragment extends Fragment {
    /*
     * Highest comment record offset TORRENT-DETAIL accepts (0..255).
     */
    private static final int MAX_COMMENT_OFFSET = 255;
    /* Records a torrent retains, including hidden entries. */
    private static final int MAX_COMMENT_TOTAL = 256;
    private static final int MAX_COMMENT_OWNER = 32;
    private static final int MAX_COMMENT_TEXT = 512;
    static final int[] CREATE_PIECE_BYTES = {16 * 1024, 32 * 1024, 64 * 1024, 128 * 1024,
            256 * 1024, 512 * 1024, 1024 * 1024, 2 * 1024 * 1024, 4 * 1024 * 1024, 8 * 1024 * 1024,
            16 * 1024 * 1024, 32 * 1024 * 1024, 64 * 1024 * 1024};
    static final class DelayedCallbacks {
        private final Handler handler;
        private final java.util.Set<Runnable> pending = new java.util.LinkedHashSet<>();

        DelayedCallbacks(Handler handler) {
            this.handler = handler;
        }

        void postDelayed(Runnable task, long delayMillis) {
            if (task == null || delayMillis < 0L)
                return;
            Runnable tracked = new Runnable() {
                @Override
                public void run() {
                    pending.remove(this);
                    task.run();
                }
            };
            pending.add(tracked);
            if (!handler.postDelayed(tracked, delayMillis))
                pending.remove(tracked);
        }

        void cancelAll() {
            for (Runnable task : pending)
                handler.removeCallbacks(task);
            pending.clear();
        }

        boolean isEmpty() {
            return pending.isEmpty();
        }
    }

    private RouterViewModel model;
    private LinearLayout rows;
    private TextView status;
    private MaterialButton bulkStart, bulkStop, bulkReannounce, bulkRemove;
    private boolean busy;
    private int tunnel;
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    final DelayedCallbacks delayedCallbacks =
            new DelayedCallbacks(new Handler(Looper.getMainLooper()));
    private final java.util
            .Map<androidx.appcompat.app.AlertDialog, OwnedDialogBuilder> dialogOwners =
            new java.util.IdentityHashMap<>();
    private final java.util.Set<String> marked = new java.util.LinkedHashSet<>();
    private final java.util.Set<Integer> markedFiles = new java.util.TreeSet<>();
    private long fileRevision;
    private long listRevision;
    private String listFilter = "";
    private long listCursor;
    private int sortIndex;
    private boolean descending;
    private static final String[] ORDERS = {
            "id", "name", "status", "progress", "down", "up", "peers", "size", "ratio"};
    private static final int[] ORDER_LABELS = {R.string.torrent_order_id,
            R.string.torrent_order_name, R.string.torrent_sort_state,
            R.string.torrent_sort_progress, R.string.torrent_sort_down, R.string.torrent_sort_up,
            R.string.torrent_sort_peers, R.string.torrent_sort_size, R.string.torrent_sort_ratio};
    private int importTunnel;
    private record InboxSelection(UiDialogEpoch.Token view, int tunnel, String name, String id) {}
    private InboxSelection inbox;
    private MaterialButton inboxStop;
    private boolean scanning;
    /*
     * Bounded comment dialog/draft state. Configuration changes preserve
     * the current page and an open draft; a normal dismissal clears them
     * and process death never persists them.
     */
    private int commentTargetTunnel = -1;
    private String commentTargetId = "";
    private String commentTargetName = "";
    private String commentTargetHash = "";
    private int commentPageOffset;
    private boolean incomingDialogOpen;
    private boolean commentDialogOpen;
    private boolean commentDraftOpen;
    private boolean commentPending;
    private boolean restoreCommentUi;
    private String commentDraftOwner = "", commentDraftText = "";
    private int commentDraftRating;
    private final ActivityResultLauncher<Intent> inboxTree = registerForActivityResult(
            new ActivityResultContracts.StartActivityForResult(), result -> {
                var selected = inbox;
                if (!currentInbox(selected))
                    return;
                model.clearInboxPicker();
                Intent data = result.getData();
                if (result.getResultCode() != android.app.Activity.RESULT_OK || data == null
                        || data.getData() == null
                        || (data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0
                        || !android.provider.DocumentsContract.isTreeUri(data.getData())) {
                    closeInbox();
                    return;
                }
                readInbox(selected, data.getData().toString(), new java.util.ArrayList<>());
            });
    private String currentTunnelName = "";
    private final ActivityResultLauncher<android.net.Uri> selectPayloadTree =
            registerForActivityResult(new ActivityResultContracts.OpenDocumentTree(), uri -> {
                var target = model.takePayloadPicker();
                if (uri == null || !ready() || isHidden())
                    return;
                if (target == null || !target.inSession(tunnel, currentTunnelName)) {
                    android.widget.Toast.makeText(requireContext(), R.string.torrent_storage_stale,
                            android.widget.Toast.LENGTH_LONG).show();
                    return;
                }
                var token = dialogs.token();
                // The grant map commit and the provider round trip run
                // on the service's SAF worker; the fragment only
                // renders the typed result and ignores it after its
                // view is gone.
                busy = true;
                status.setText(R.string.torrent_loading);
                model.selectPayloadTree(target, uri, saved -> {
                    if (!finishRequest(token) || !target.inSession(tunnel, currentTunnelName))
                        return;
                    int message = saved ? R.string.torrent_storage_selected
                                        : R.string.torrent_storage_permission_required;
                    // A mapping transaction expires the review even on an
                    // uncertain commit. Read a fresh list before another action.
                    listCursor = listRevision = 0;
                    marked.clear();
                    setBulkEnabled(false);
                    android.widget.Toast.makeText(requireContext(), message,
                            android.widget.Toast.LENGTH_LONG).show();
                    refresh();
                });
            });
    // Registration is unconditional and precedes STARTED, so the
    // registry restores picker results across Activity/Fragment
    // recreation.
    private final ActivityResultLauncher<String[]> openTorrent =
            registerForActivityResult(new ActivityResultContracts.OpenDocument(), document -> {
                if (document == null || status == null || !isAdded())
                    return;
                if (busy) {
                    status.setText(R.string.torrent_busy);
                    return;
                }
                busy = true;
                status.setText(R.string.torrent_importing);
                model.importTorrent(importTunnel, document);
            });

    private final ActivityResultLauncher<String[]> createDocumentSource =
            registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
                if (uri != null && isAdded())
                    configureSafCreation(uri, false);
            });
    private final ActivityResultLauncher<android.net.Uri> createTreeSource =
            registerForActivityResult(new ActivityResultContracts.OpenDocumentTree(), uri -> {
                if (uri != null && isAdded())
                    configureSafCreation(uri, true);
            });
    private final ActivityResultLauncher<String> exportMetadata = registerForActivityResult(
            new ActivityResultContracts.CreateDocument("application/x-bittorrent"), uri -> {
                if (uri == null || !ready())
                    return;
                var token = dialogs.token();
                model.exportTorrent(uri, success -> {
                    if (!dialogs.isCurrent(token) || !canPresent())
                        return;
                    status.setText(
                            success ? R.string.torrent_exported : R.string.torrent_export_failed);
                });
            });

    @Override
    public void onCreate(@Nullable Bundle state) {
        super.onCreate(state);
        if (state != null) {
            tunnel = state.getInt("torrent_tunnel", 0);
            importTunnel = state.getInt("torrent_import_tunnel", tunnel);
            currentTunnelName = state.getString("torrent_current_tunnel_name", "");
        }
    }

    @Override
    public void onSaveInstanceState(@NonNull Bundle state) {
        super.onSaveInstanceState(state);
        state.putInt("torrent_tunnel", tunnel);
        state.putInt("torrent_import_tunnel", importTunnel);
        state.putString("torrent_current_tunnel_name", currentTunnelName);
    }

    @Override
    public void onPause() {
        if (model != null) {
            if (commentTargetTunnel >= 0) {
                model.saveCommentUi(new RouterViewModel.CommentUi(commentTargetTunnel,
                        commentTargetId, commentTargetName, commentTargetHash, commentPageOffset,
                        commentDialogOpen, commentDraftOpen, commentPending, commentDraftOwner,
                        commentDraftText, commentDraftRating));
            } else {
                model.clearCommentUi();
            }
        }
        super.onPause();
    }

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle state) {
        dialogs.openView();
        model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        ScrollView scroll = column.scroll();
        LinearLayout content = column.content();
        status = UiFactory.statusText(requireContext(), "");
        content.addView(status);
        button(content, R.string.torrent_refresh, ignored -> discover());
        button(content, R.string.torrent_sort, ignored -> chooseOrder());
        button(content, R.string.torrent_search_page, ignored -> searchTransfers());
        button(content, R.string.torrent_add_magnet, ignored -> addMagnet());
        button(content, R.string.torrent_fetch, ignored -> fetchMetadata());
        bulkStart = button(content, R.string.torrent_start_all,
                ignored -> sendBulk(TorrentControl.Bulk.START_ALL));
        bulkStop = button(content, R.string.torrent_stop_all,
                ignored -> sendBulk(TorrentControl.Bulk.STOP_ALL));
        bulkReannounce = button(content, R.string.torrent_reannounce_all,
                ignored -> sendBulk(TorrentControl.Bulk.REANNOUNCE_ALL));
        bulkRemove = UiFactory.dangerButton(requireContext());
        bulkRemove.setText(R.string.torrent_remove_all);
        bulkRemove.setOnClickListener(ignored -> removeAllTorrents());
        content.addView(bulkRemove);
        button(content, R.string.torrent_import, ignored -> {
            if (busy)
                return;
            importTunnel = tunnel;
            openTorrent.launch(
                    new String[] {"application/x-bittorrent", "application/octet-stream"});
        });
        button(content, R.string.torrent_inbox_scan, ignored -> {
            if (!ready())
                return;
            if (currentTunnelName.isEmpty()) {
                discover();
                return;
            }
            closeInbox();
            String selectionId = java.util.UUID.randomUUID().toString().replace("-", "");
            inbox = new InboxSelection(dialogs.token(), tunnel, currentTunnelName, selectionId);
            model.saveInboxPicker(tunnel, currentTunnelName, selectionId);
            try {
                inboxTree.launch(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            } catch (RuntimeException unavailable) {
                closeInbox();
                status.setText(R.string.torrent_import_failed);
            }
        });
        inboxStop = button(content, R.string.torrent_inbox_stop, ignored -> closeInbox());
        inboxStop.setVisibility(View.GONE);
        button(content, R.string.torrent_dht,
                ignored -> request("TORRENT-DHT " + tunnel, this::showFields));
        button(content, R.string.torrent_create, ignored -> {
            dialogBuilder()
                    .setTitle(R.string.torrent_create)
                    .setItems(new String[] {getString(R.string.torrent_create_private_file),
                                      getString(R.string.torrent_create_saf_document),
                                      getString(R.string.torrent_create_saf_folder),
                                      getString(R.string.torrent_export_generated),
                                      getString(R.string.torrent_cancel_saf_creation),
                                      getString(R.string.torrent_cancel_engine_creation)},
                            (dialog, item) -> {
                                switch (item) {
                                case 0 -> createTorrent();
                                case 1 -> createDocumentSource.launch(new String[] {"*/*"});
                                case 2 -> createTreeSource.launch(null);
                                case 3 -> exportMetadata.launch("created.torrent");
                                case 4 -> model.cancelSafCreation();
                                case 5 -> cancelEngineCreation();
                                }
                            })
                    .show();
        });
        button(content, R.string.torrent_creation_status,
                ignored -> request("TORRENT-SESSION " + tunnel, this::showCreation));
        button(content, R.string.torrent_catalog, ignored -> {
            var owner = dialogBuilder();
            if (owner.ready())
                request("TORRENT-SESSION " + tunnel, fields -> {
                    if (owner.ready())
                        showCatalog(TorrentControl.Catalog.read(fields));
                });
        });
        button(content, R.string.torrent_idle, ignored -> {
            var owner = dialogBuilder();
            if (owner.ready())
                request("TORRENT-SESSION " + tunnel, fields -> {
                    if (!owner.ready())
                        return;
                    var policy = TorrentControl.IdlePolicy.read(fields);
                    String command = policy.toggle(tunnel);
                    owner.setTitle(R.string.torrent_idle)
                            .setMessage(getString(policy.stateLabel()) + "\n"
                                    + getString(policy.enabled() ? R.string.torrent_idle_off
                                                                 : R.string.torrent_idle_on))
                            .setPositiveButton(android.R.string.ok,
                                    (dialog, button) -> request(command, result -> refresh()))
                            .setNegativeButton(android.R.string.cancel, null)
                            .show();
                });
        });
        button(content, R.string.torrent_limits, ignored -> {
            var owner = dialogBuilder();
            if (owner.ready())
                request("TORRENT-SESSION " + tunnel, fields -> {
                    if (owner.ready())
                        showLimits(owner, TorrentControl.SessionLimits.read(fields), fields);
                });
        });
        setBulkEnabled(false);
        rows = new LinearLayout(requireContext());
        rows.setOrientation(LinearLayout.VERTICAL);
        content.addView(rows);
        if (state != null) {
            // Restore the selected session so a rotation or a process
            // restart does not reopen the session picker or show
            // another tunnel's rows.
            tunnel = Math.max(0, state.getInt("torrent_tunnel", 0));
            importTunnel = Math.max(0, state.getInt("torrent_import_tunnel", tunnel));
            currentTunnelName = safeTunnelName(state.getString("torrent_current_tunnel_name"));
        } else {
            currentTunnelName = "";
        }
        RouterViewModel.InboxPicker picker = model.inboxPicker();
        if (picker != null && picker.tunnel() == tunnel && picker.id().matches("[0-9a-f]{32}")
                && (picker.name().isEmpty() || picker.name().equals(currentTunnelName))) {
            inbox = new InboxSelection(dialogs.token(), tunnel, currentTunnelName, picker.id());
        }
        RouterViewModel.CommentUi savedComment = model.commentUi();
        if (savedComment != null) {
            commentTargetTunnel = savedComment.tunnel() >= 0 ? savedComment.tunnel() : -1;
            commentTargetId = savedComment.torrentId() != null
                            && savedComment.torrentId().matches("[1-9][0-9]{0,9}")
                    ? savedComment.torrentId()
                    : "";
            commentTargetName = safeTunnelName(savedComment.name());
            commentTargetHash =
                    savedComment.hash() != null && savedComment.hash().matches("[0-9a-fA-F]{40}")
                    ? savedComment.hash()
                    : "";
            commentPageOffset = Math.max(0, Math.min(savedComment.offset(), MAX_COMMENT_OFFSET));
            commentDialogOpen = savedComment.dialogOpen();
            commentDraftOpen = savedComment.draftOpen();
            commentPending = savedComment.pending();
            commentDraftOwner = DisplayText.bound(savedComment.draftOwner(), MAX_COMMENT_OWNER);
            commentDraftText = DisplayText.bound(savedComment.draftText(), MAX_COMMENT_TEXT);
            commentDraftRating = Math.max(0, Math.min(savedComment.draftRating(), 5));
            if (commentTargetTunnel != tunnel || commentTargetId.isEmpty()
                    || (!commentTargetName.isEmpty()
                            && !commentTargetName.equals(currentTunnelName))) {
                clearCommentState();
            } else {
                restoreCommentUi = commentDialogOpen || commentDraftOpen || commentPending;
            }
        }
        return scroll;
    }

    @Override
    public void onResume() {
        super.onResume();
        reloadSelection();
    }

    private void reloadSelection() {
        if (busy || !canPresent())
            return;
        // Do not re-open the session picker on every rotation/return. A
        // restored selection refreshes its session; discover() is only
        // for a first entry or after the session disappeared.
        if (currentTunnelName.isEmpty())
            discover();
        else
            refresh();
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle state) {
        super.onViewCreated(view, state);
        model.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            if (!Boolean.TRUE.equals(connected))
                retireReviews();
            else if (isResumed())
                reloadSelection();
        });
        UiTransientDialogs.watchRouter(this, model, () -> {
            retireReviews();
            if (isResumed())
                reloadSelection();
        });
        model.getSafCreation().observe(getViewLifecycleOwner(), creation -> {
            if (creation == null)
                return;
            if (creation.running())
                status.setText(getString(R.string.torrent_creation_progress, creation.bytes()));
            else if (creation.error() != null)
                status.setText(creation.error());
            else
                status.setText(R.string.torrent_metadata_ready);
        });
        busy = model.isImportingTorrent();
        if (busy)
            status.setText(R.string.torrent_importing);
        model.getTorrentImportResult().observe(getViewLifecycleOwner(), result -> {
            if (result == null)
                return;
            model.clearTorrentImportResult();
            busy = false;
            try {
                TorrentControl.receipt(Integer.toString(result.tunnel()), result.response());
                selectSession(result.tunnel());
                refresh();
            } catch (IllegalArgumentException error) {
                status.setText(importError(error));
            }
        });
    }

    private static int importError(IllegalArgumentException failure) {
        return failure instanceof TorrentControl.UserMessageException problem
                        && problem.messageRes() == R.string.torrent_command_unknown
                ? R.string.torrent_command_unknown
                : R.string.torrent_import_failed;
    }

    // The activity result belongs to the retained picker. A stopped
    // review or a late button click must never start another operation.
    private void retireReviews() {
        dialogs.changeSession();
        dialogOwners.clear();
        incomingDialogOpen = false;
        if (inbox != null && model.inboxPicker() == null)
            closeInbox();
        marked.clear();
        listCursor = listRevision = 0;
        setBulkEnabled(false);
    }

    @Override
    public void onStop() {
        delayedCallbacks.cancelAll();
        retireReviews();
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        delayedCallbacks.cancelAll();
        dialogs.retireView();
        if (!changingConfigurations()) {
            clearCommentState();
            model.takePayloadPicker();
        }
        if (scanning || !changingConfigurations())
            closeInbox();
        inboxStop = null;
        marked.clear();
        listFilter = "";
        listRevision = 0;
        listCursor = 0;
        dialogOwners.clear();
        incomingDialogOpen = false;
        busy = false;
        rows = null;
        status = null;
        bulkStart = bulkStop = bulkReannounce = bulkRemove = null;
        super.onDestroyView();
    }

    private MaterialButton button(LinearLayout parent, int label, View.OnClickListener action) {
        MaterialButton button = UiFactory.button(requireContext());
        button.setText(label);
        button.setOnClickListener(action);
        parent.addView(button);
        return button;
    }

    private void sendBulk(TorrentControl.Bulk action) {
        if (busy || !marked.isEmpty() || !listFilter.isEmpty())
            return;
        try {
            String command = TorrentControl.bulk(tunnel, action);
            request(command, ignored -> refresh());
        } catch (IllegalArgumentException error) {
            if (status != null)
                status.setText(getString(R.string.torrent_error, errorText(error)));
        }
    }

    private void setBulkEnabled(boolean enabled) {
        enabled = enabled && marked.isEmpty() && listFilter.isEmpty();
        if (bulkStart != null)
            bulkStart.setEnabled(enabled);
        if (bulkStop != null)
            bulkStop.setEnabled(enabled);
        if (bulkReannounce != null)
            bulkReannounce.setEnabled(enabled);
        if (bulkRemove != null)
            bulkRemove.setEnabled(enabled);
    }

    /*
     * Session-wide removal, confirmed like a single-torrent removal.
     * The two variants map to the closed TORRENT-REMOVE-ALL verb;
     * deleting local data keeps its separate destructive confirmation.
     */
    private void removeAllTorrents() {
        if (!ready() || listRevision <= 0 || listCursor == 0 || !marked.isEmpty()
                || !listFilter.isEmpty() || currentTunnelName.isEmpty())
            return;
        var owner = new TorrentControl.ListOwner(tunnel, listRevision);
        String session = currentTunnelName;
        String[] options = {
                getString(R.string.torrent_remove), getString(R.string.torrent_remove_files)};
        dialogBuilder()
                .setTitle(R.string.torrent_remove_all)
                .setItems(options, (dialog, choice) -> confirmRemoveAll(owner, choice == 0, session))
                .show();
    }

    private boolean ownsList(TorrentControl.ListOwner owner) {
        if (!ready())
            return false;
        if (listCursor != 0 && owner.current(tunnel, listRevision))
            return true;
        status.setText(R.string.torrent_removal_stale);
        return false;
    }

    private void confirmRemoveAll(TorrentControl.ListOwner owner, boolean keepData, String session) {
        if (!ownsList(owner))
            return;
        int message = keepData ? R.string.torrent_remove_all_confirm
                               : R.string.torrent_remove_all_files_confirm;
        dialogBuilder()
                .setTitle(R.string.torrent_remove_all)
                .setMessage(getString(message, session))
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(
                        keepData ? R.string.torrent_remove_all : R.string.torrent_remove_files,
                        (confirmation, which) -> {
                            if (ownsList(owner) && session.equals(currentTunnelName)
                                    && marked.isEmpty() && listFilter.isEmpty())
                                request(owner.removeAll(!keepData), fields -> {
                                    owner.requireRemoval(fields, null);
                                    refresh();
                                });
                        })
                .show();
    }

    private void confirmRemoval(TorrentControl.ListOwner owner, TorrentRow row, boolean files) {
        if (!ownsList(owner))
            return;
        int label = files ? R.string.torrent_remove_files : R.string.torrent_remove;
        dialogBuilder()
                .setTitle(row.name())
                .setMessage(files ? getString(R.string.torrent_remove_files_confirm, row.name())
                                  : getString(R.string.torrent_remove_confirm))
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(label, (confirmation, which) -> {
                    if (!ownsList(owner))
                        return;
                    request(owner.remove(row.id(), files), fields -> {
                        // Admission precedes disk cleanup. Retirement of the
                        // original tree belongs to the disk job, even if this
                        // Fragment is destroyed before the reply arrives.
                        owner.requireRemoval(fields, row.id());
                        refresh();
                    });
                })
                .show();
    }

    private boolean canPresent() {
        return status != null && !isHidden() && UiFactory.canPresent(this);
    }

    // A reply after stop may release its own view's slot. It cannot
    // reopen a confirmation or submit a follow-up command. Resume may
    // already have skipped its refresh while the slot was occupied.
    private boolean finishRequest(UiDialogEpoch.Token token) {
        if (!dialogs.sameView(token))
            return false;
        busy = false;
        if (dialogs.isCurrent(token) && canPresent())
            return true;
        if (isResumed())
            reloadSelection();
        return false;
    }

    private void request(String command, Consumer<Map<String, String>> done) {
        if (busy || !canPresent())
            return;
        busy = true;
        status.setText(R.string.torrent_loading);
        var token = dialogs.token();
        boolean batch = command.startsWith("TORRENT-BATCH ");
        boolean removal = command.startsWith("TORRENT-REMOVE ")
                || command.startsWith("TORRENT-REMOVE-ALL ");
        model.torrentCommand("I2PDTUI/1 " + command, response -> {
            if (!finishRequest(token))
                return;
            try {
                Map<String, String> fields = TorrentControl.reply(command, response);
                status.setText("");
                done.accept(fields);
                deliverIncomingTorrent();
            } catch (IllegalArgumentException error) {
                if (error instanceof TorrentControl.UserMessageException rejected
                        && rejected.messageRes() == R.string.torrent_page_stale) {
                    marked.clear();
                    listRevision = listCursor = 0;
                    setBulkEnabled(false);
                    int reason = removal ? R.string.torrent_removal_stale
                            : batch ? R.string.torrent_batch_stale : R.string.torrent_page_stale;
                    if (!isHidden())
                        android.widget.Toast.makeText(requireContext(), reason,
                                android.widget.Toast.LENGTH_LONG).show();
                    refresh();
                    return;
                }
                // A snapshot parser may include an invalid field value
                // in its exception. Never render that text verbatim.
                int notice = error instanceof TorrentControl.UserMessageException problem
                        ? problem.messageRes() : UiText.torrentFailure(error.getMessage());
                if (notice == R.string.torrent_command_unknown
                        || notice == R.string.torrent_operation_failed_generic)
                    status.setText(notice);
                else
                    status.setText(getString(R.string.torrent_error, getString(notice)));
                deliverIncomingTorrent();
            }
        });
    }

    /*
     * Offer one external magnet or torrent document once the active
     * session is known. The pending payload stays in the ViewModel
     * until the operator confirms it in a view-owned dialog; a busy or
     * not-yet-selected session leaves it queued for the next successful
     * request completion.
     */
    void deliverIncomingTorrent() {
        if (model == null || status == null || !isAdded() || busy || incomingDialogOpen
                || currentTunnelName.isEmpty() || !dialogs.isCurrent(dialogs.token()))
            return;
        TorrentIntent.Incoming incoming = model.peekIncomingTorrent();
        if (incoming == null || !ready())
            return;
        if (incoming.magnet()) {
            incoming = model.takeIncomingTorrent();
            if (incoming != null)
                addMagnet(incoming.value());
            return;
        }
        final String document = incoming.value();
        final int selectedTunnel = tunnel;
        var owner = dialogBuilder();
        owner.setTitle(R.string.torrent_import_external_title)
                .setMessage(
                        getString(R.string.torrent_import_external_message) + "\n\n" + document);
        owner.onDismiss(() -> {
            incomingDialogOpen = false;
            // Back/outside cancellation clears the matching pending
            // document, just like the explicit cancel button. View
            // retirement (rotation) revokes the token before dismissing
            // and keeps the pending intent for the successor view.
            if (!dialogs.isCurrent(owner.viewToken) || model == null)
                return;
            TorrentIntent.Incoming pending = model.peekIncomingTorrent();
            if (pending != null && pending.matchesDocument(document))
                model.takeIncomingTorrent();
        });
        owner.setNegativeButton(R.string.action_cancel, (dialog, which) -> {
            TorrentIntent.Incoming pending = model.peekIncomingTorrent();
            if (pending != null && pending.matchesDocument(document))
                model.takeIncomingTorrent();
        });
        owner.setPositiveButton(R.string.torrent_import_external_confirm, (dialog, which) -> {
            TorrentIntent.Incoming pending = model.peekIncomingTorrent();
            if (pending == null || !pending.matchesDocument(document) || selectedTunnel != tunnel
                    || !ready())
                return;
            if (busy) {
                status.setText(R.string.torrent_busy);
                return;
            }
            if (model.takeIncomingTorrent() == null)
                return;
            busy = true;
            importTunnel = selectedTunnel;
            status.setText(R.string.torrent_importing);
            model.importTorrent(selectedTunnel, android.net.Uri.parse(document));
        });
        incomingDialogOpen = true;
        var dialog = owner.show();
        if (!dialog.isShowing())
            incomingDialogOpen = false;
    }

    /*
     * True when a new control request may be started. A dialog action
     * that cannot be sent is reported instead of being dropped
     * silently, so the dialog never implies a moderation decision the
     * engine never received.
     */
    private boolean ready() {
        if (!canPresent() || !dialogs.isCurrent(dialogs.token()))
            return false;
        if (!busy)
            return true;
        if (status != null)
            status.setText(R.string.torrent_busy);
        return false;
    }

    /*
     * Capture both view and session authority when opening a dialog.
     */
    private OwnedDialogBuilder dialogBuilder() {
        return new OwnedDialogBuilder();
    }

    private void showDialog(OwnedDialogBuilder owner, androidx.appcompat.app.AlertDialog dialog) {
        if (!owner.current() || dialogOwners.containsKey(dialog))
            return;
        var registration = dialogs.nest(owner.viewToken, dialog::dismiss);
        if (registration == null)
            return;
        dialogOwners.put(dialog, owner);
        dialog.setOnDismissListener(ignored -> {
            dialogOwners.remove(dialog);
            dialogs.dismissed(registration);
            if (dialogs.isCurrent(owner.viewToken))
                owner.dispatchDismissed();
        });
        try {
            dialog.show();
        } catch (RuntimeException failure) {
            dialogOwners.remove(dialog);
            dialogs.dismissed(registration);
            throw failure;
        }
    }

    /*
     * Guard standard dialog callbacks at their common construction
     * boundary. Custom view/button callbacks retain the same builder
     * explicitly. Nested choices retain parent forms, within the
     * view's bounded dialog registry; no Activity context survives
     * view teardown through this registry.
     */
    private final class OwnedDialogBuilder extends MaterialAlertDialogBuilder {
        private final UiDialogEpoch.Token viewToken = dialogs.token();
        private final int selectedTunnel = tunnel;
        private final String selectedName = currentTunnelName;
        private androidx.appcompat.app.AlertDialog created;
        private Runnable dismissed;

        OwnedDialogBuilder() {
            super(TorrentsFragment.this.requireContext());
        }

        OwnedDialogBuilder onDismiss(Runnable action) {
            dismissed = action;
            return this;
        }

        void dispatchDismissed() {
            Runnable action = dismissed;
            dismissed = null;
            if (action == null)
                return;
            try {
                action.run();
            } catch (RuntimeException ignored) {
                // A dismissal bookkeeping failure must not break dialog teardown.
            }
        }

        boolean current() {
            return dialogs.isCurrent(viewToken) && canPresent()
                    && selectedTunnel == tunnel && selectedName.equals(currentTunnelName);
        }

        boolean ready() {
            return current()
                    && (created == null || (created.isShowing() && dialogOwners.get(created) == this))
                    && TorrentsFragment.this.ready();
        }

        private android.content.DialogInterface.OnClickListener guarded(
                android.content.DialogInterface.OnClickListener listener) {
            return listener == null ? null : (dialog, which) -> {
                if (ready())
                    listener.onClick(dialog, which);
            };
        }

        @Override
        public MaterialAlertDialogBuilder setPositiveButton(
                int text, android.content.DialogInterface.OnClickListener listener) {
            return super.setPositiveButton(text, guarded(listener));
        }

        @Override
        public MaterialAlertDialogBuilder setNegativeButton(
                int text, android.content.DialogInterface.OnClickListener listener) {
            return super.setNegativeButton(text, guarded(listener));
        }

        @Override
        public MaterialAlertDialogBuilder setNeutralButton(
                int text, android.content.DialogInterface.OnClickListener listener) {
            return super.setNeutralButton(text, guarded(listener));
        }

        @Override
        public MaterialAlertDialogBuilder setItems(
                CharSequence[] items, android.content.DialogInterface.OnClickListener listener) {
            return super.setItems(items, guarded(listener));
        }

        @Override
        public MaterialAlertDialogBuilder setSingleChoiceItems(CharSequence[] items, int selected,
                android.content.DialogInterface.OnClickListener listener) {
            return super.setSingleChoiceItems(items, selected, guarded(listener));
        }

        @Override
        public androidx.appcompat.app.AlertDialog create() {
            var dialog = super.create();
            UiAppearance.protect(dialog);
            created = dialog;
            return dialog;
        }

        @Override
        public androidx.appcompat.app.AlertDialog show() {
            var dialog = create();
            showDialog(this, dialog);
            return dialog;
        }
    }

    private int number(Map<String, String> fields, String key, int max) {
        int result = Integer.parseInt(fields.getOrDefault(key, "0"));
        if (result < 0 || result > max)
            throw new IllegalArgumentException("Invalid snapshot count");
        return result;
    }

    private void selectSession(int index) {
        if (index != tunnel) {
            closeInbox();
            clearCommentState();
            marked.clear();
            listRevision = listCursor = 0;
            listFilter = "";
            currentTunnelName = "";
            rows.removeAllViews();
            setBulkEnabled(false);
        }
        tunnel = index;
    }

    private void discover() {
        request("TORRENT-TUNNELS", fields -> {
            int count = number(fields, "torrent.tunnels", 200);
            if (count == 0) {
                listRevision = 0;
                marked.clear();
                listFilter = "";
                currentTunnelName = "";
                rows.removeAllViews();
                setBulkEnabled(false);
                status.setText(R.string.torrent_no_session);
                return;
            }
            if (count == 1) {
                selectSession(0);
                currentTunnelName =
                        safeTunnelName(fields.getOrDefault("torrent.tunnel.0.name", ""));
                refresh();
                return;
            }
            String[] names = new String[count];
            for (int i = 0; i < count; ++i)
                names[i] = fields.getOrDefault("torrent.tunnel." + i + ".name", "");
            dialogBuilder()
                    .setTitle(R.string.torrent_session)
                    .setItems(names,
                            (dialog, which) -> {
                                selectSession(which);
                                currentTunnelName = safeTunnelName(names[which]);
                                refresh();
                            })
                    .show();
        });
    }

    private void refresh() {
        if (ready())
            transfers(0, 0);
    }

    private String pageTitle(TorrentControl.Page page) {
        return getString(R.string.torrent_page_range, page.count() == 0 ? 0 : page.offset() + 1,
                page.offset() + page.count(), page.total());
    }

    private boolean currentInbox(InboxSelection selected) {
        return selected != null && selected == inbox && selected.tunnel() == tunnel
                && selected.name().equals(currentTunnelName) && dialogs.sameView(selected.view())
                && canPresent();
    }

    private void closeInbox() {
        var selected = inbox;
        inbox = null;
        if (model != null)
            model.clearInboxPicker();
        if (selected == null)
            return;
        if (scanning)
            busy = false;
        scanning = false;
        if (inboxStop != null)
            inboxStop.setVisibility(View.GONE);
        if (status != null)
            status.setText("");
        model.torrentInbox(selected.tunnel(), selected.id(), "close", ignored -> {});
    }

    /*
     * Drive the broker's one-shot inbox scan: a content URI starts the
     * scan, a numeric action approves one previewed entry, and "close"
     * retires the token. Every reply must still match the captured
     * session, view token and tunnel before labels are updated.
     */
    private void readInbox(
            InboxSelection selected, String action, java.util.ArrayList<String> labels) {
        if (!currentInbox(selected) || !ready())
            return;
        scanning = busy = true;
        status.setText(R.string.torrent_loading);
        inboxStop.setVisibility(View.VISIBLE);
        model.torrentInbox(tunnel, selected.id(), action, response -> {
            if (!currentInbox(selected))
                return;
            scanning = busy = false;
            status.setText("");
            try {
                if (action.startsWith("content://")) {
                    String[] entries = response.split("\n", -1);
                    if (entries.length > 9 || !entries[0].equals("ready"))
                        throw new IllegalArgumentException();
                    for (int i = 1; i < entries.length; ++i) {
                        var item = TorrentDocumentReader.preview(entries[i]);
                        String scope =
                                getString(item.payload() < 0 ? R.string.torrent_private_summary_yes
                                                             : R.string.torrent_private_summary_no);
                        labels.add(item.label() + "\n" + scope + " · "
                                + UiFormat.bytes(requireContext(), Math.abs(item.payload())));
                    }
                } else {
                    TorrentControl.receipt(Integer.toString(selected.tunnel()), response);
                    labels.set(Integer.parseInt(action), "");
                }
                showInbox(selected, labels);
            } catch (IllegalArgumentException failure) {
                closeInbox();
                status.setText(importError(failure));
            }
        });
    }

    /*
     * Show remaining previewed entries. Entries approved earlier are
     * blanked in labels so the operator cannot approve one twice. When
     * nothing remains, retire the inbox and either report an empty scan
     * or refresh the torrent list.
     */
    private void showInbox(InboxSelection selected, java.util.ArrayList<String> labels) {
        if (!currentInbox(selected))
            return;
        var choices = new java.util.ArrayList<String>();
        var indices = new java.util.ArrayList<Integer>();
        for (int i = 0; i < labels.size(); ++i) {
            if (labels.get(i).isEmpty())
                continue;
            choices.add(labels.get(i));
            indices.add(i);
        }
        if (choices.isEmpty()) {
            closeInbox();
            if (labels.isEmpty())
                status.setText(R.string.torrent_inbox_empty);
            else
                refresh();
            return;
        }
        dialogBuilder()
                .setTitle(R.string.torrent_inbox_review)
                .setItems(choices.toArray(new String[0]),
                        (dialog, choice) -> {
                            if (!currentInbox(selected))
                                return;
                            dialogBuilder()
                                    .setTitle(R.string.torrent_import)
                                    .setMessage(choices.get(choice))
                                    .setPositiveButton(R.string.torrent_import,
                                            (window, button)
                                                    -> readInbox(selected,
                                                            Integer.toString(indices.get(choice)),
                                                            labels))
                                    .setNegativeButton(R.string.action_cancel,
                                            (window, button) -> showInbox(selected, labels))
                                    .setOnCancelListener(window -> {
                                        if (currentInbox(selected))
                                            closeInbox();
                                    })
                                    .show();
                        })
                .setNegativeButton(R.string.torrent_inbox_stop, (window, button) -> closeInbox())
                .setOnCancelListener(window -> {
                    if (currentInbox(selected))
                        closeInbox();
                })
                .show();
    }

    private void showCatalog(TorrentControl.Catalog catalog) {
        if (catalog.pending()) {
            status.setText(R.string.torrent_catalog_pending);
            return;
        }
        var entries = catalog.entries();
        var actions = new String[entries.size() + 2];
        actions[0] = getString(R.string.torrent_tracker_add);
        actions[1] = getString(R.string.torrent_catalog_reset);
        for (int i = 0; i < entries.size(); ++i)
            actions[i + 2] = catalogDescription(entries.get(i));
        dialogBuilder()
                .setTitle(catalog.failed() ? R.string.torrent_catalog_error
                                           : R.string.torrent_catalog)
                .setItems(actions,
                        (dialog, choice) -> {
                            if (choice == 1) {
                                confirmCatalog(catalog.edit(tunnel, -2, ""), actions[choice]);
                                return;
                            }
                            editCatalog(catalog, choice - 2);
                        })
                .setNegativeButton(R.string.action_cancel, null)
                .show();
    }

    private String catalogScope(String scope) {
        return getString(switch (scope) {
            case "manual" -> R.string.torrent_catalog_manual;
            case "private" -> R.string.torrent_catalog_private;
            default -> R.string.torrent_catalog_common;
        });
    }

    private String catalogDescription(TorrentControl.CatalogEntry entry) {
        return entry.label() + " · " + catalogScope(entry.scope()) + "\n" + entry.endpoint();
    }

    private void editCatalog(TorrentControl.Catalog catalog, int index) {
        var existing = index < 0 ? null : catalog.entries().get(index);
        var form = new LinearLayout(requireContext());
        form.setOrientation(LinearLayout.VERTICAL);
        var name = new TextInputEditText(requireContext());
        name.setHint(R.string.torrent_catalog_name);
        name.setSaveEnabled(false);
        name.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(49)});
        var address = new TextInputEditText(requireContext());
        address.setHint(R.string.torrent_tracker_hint);
        address.setSaveEnabled(false);
        address.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(385)});
        form.addView(name);
        form.addView(address);
        String[] scopes = {"manual", "common", "private"};
        String[] selected = {existing == null ? "manual" : existing.scope()};
        var owner = dialogBuilder();
        var scope = UiFactory.button(requireContext());
        scope.setText(catalogScope(selected[0]));
        scope.setOnClickListener(v -> {
            if (!owner.ready())
                return;
            String[] labels = {
                    catalogScope("manual"), catalogScope("common"), catalogScope("private")};
            dialogBuilder()
                    .setTitle(R.string.torrent_catalog)
                    .setItems(labels,
                            (ignored, choice) -> {
                                if (!owner.ready())
                                    return;
                                selected[0] = scopes[choice];
                                scope.setText(labels[choice]);
                            })
                    .show();
        });
        form.addView(scope);
        if (existing != null) {
            name.setText(existing.label());
            address.setText(existing.endpoint());
            owner.setNeutralButton(R.string.torrent_tracker_remove,
                    (ignored, button)
                            -> confirmCatalog(catalog.edit(tunnel, index, ""),
                                    getString(R.string.torrent_tracker_remove) + " "
                                            + catalogDescription(existing)));
        }
        owner.setTitle(existing == null ? R.string.torrent_tracker_add
                                        : R.string.torrent_tracker_edit)
                .setView(form)
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(android.R.string.ok,
                        (ignored, button) -> {
                            try {
                                var entry = new TorrentControl.CatalogEntry(
                                        existing == null ? 0 : existing.id(), selected[0],
                                        String.valueOf(name.getText()),
                                        String.valueOf(address.getText()));
                                confirmCatalog(
                                        catalog.put(tunnel, entry), catalogDescription(entry));
                            } catch (IllegalArgumentException error) {
                                status.setText(R.string.torrent_catalog_error);
                            }
                        })
                .show();
    }

    private void confirmCatalog(String command, String label) {
        dialogBuilder()
                .setTitle(R.string.torrent_catalog)
                .setMessage(getString(R.string.torrent_catalog_scope) + "\n" + label)
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(android.R.string.ok,
                        (confirmation, button)
                                -> request(command,
                                        result -> status.setText(R.string.torrent_catalog_pending)))
                .show();
    }

    private void chooseOrder() {
        if (!ready())
            return;
        String[] options = new String[2 * ORDERS.length];
        for (int i = 0; i < options.length; ++i)
            options[i] = getString(ORDER_LABELS[i / 2]) + " · "
                    + getString(
                            i % 2 == 0 ? R.string.torrent_sort_asc : R.string.torrent_sort_desc);
        dialogBuilder()
                .setTitle(R.string.torrent_sort)
                .setSingleChoiceItems(options, sortIndex * 2 + (descending ? 1 : 0),
                        (dialog, which) -> {
                            dialog.dismiss();
                            if (ready()) {
                                sortIndex = which / 2;
                                descending = which % 2 != 0;
                                refresh();
                            }
                        })
                .show();
    }

    private void jumpToPage(TorrentControl.Page page) {
        if (!ready())
            return;
        long cursor = listCursor;
        int maxPage = TorrentInputPolicy.maxPage(page.total());
        var field = UiFactory.field(
                requireContext(), R.string.torrent_jump_page_hint, 9, true);
        field.layout().setHelperText(getString(R.string.torrent_jump_page_range, maxPage));
        var owner = dialogBuilder();
        if (!owner.ready())
            return;
        var dialog = owner.setTitle(R.string.torrent_jump)
                             .setView(field.layout())
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(android.R.string.ok, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                           .setOnClickListener(button -> {
                               if (!owner.ready() || !ready() || listCursor != cursor)
                                   return;
                               int offset;
                               try {
                                   offset = TorrentInputPolicy.pageNumber(
                                           field.input().getText() == null
                                                   ? null
                                                   : field.input().getText().toString(),
                                           page.total());
                               } catch (IllegalArgumentException invalid) {
                                   UiFactory.setFieldError(field,
                                           getString(R.string.torrent_jump_invalid, maxPage));
                                   field.input().requestFocus();
                                   return;
                               }
                               UiFactory.clearFieldError(field);
                               dialog.dismiss();
                               transfers(offset, page.revision());
                           }));
        showDialog(owner, dialog);
    }

    private void searchTransfers() {
        if (!ready())
            return;
        var field = UiFactory.field(requireContext(), R.string.torrent_search_page, 256, false);
        field.layout().setHelperText(getString(R.string.torrent_search_page_helper));
        field.input().setText(listFilter);
        var owner = dialogBuilder();
        if (!owner.ready())
            return;
        var dialog = owner.setTitle(R.string.torrent_search_page)
                             .setView(field.layout())
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(android.R.string.ok, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                           .setOnClickListener(button -> {
                               if (!owner.ready() || !ready())
                                   return;
                               String term;
                               try {
                                   term = TorrentInputPolicy.searchFilter(
                                           field.input().getText() == null
                                                   ? null
                                                   : field.input().getText().toString());
                               } catch (IllegalArgumentException invalid) {
                                   UiFactory.setFieldError(
                                           field, getString(R.string.torrent_filter_invalid));
                                   field.input().requestFocus();
                                   return;
                               }
                               UiFactory.clearFieldError(field);
                               dialog.dismiss();
                               marked.clear();
                               listFilter = term;
                               refresh();
                           }));
        showDialog(owner, dialog);
    }

    private void confirmBatch(boolean start, TorrentControl.Page page) {
        if (!ready() || marked.isEmpty() || page.revision() != listRevision)
            return;
        var batch = new TorrentControl.Batch(tunnel, listRevision, start, marked);
        int action = start ? R.string.torrent_start_selected : R.string.torrent_stop_selected;
        dialogBuilder()
                .setTitle(action)
                .setMessage(getString(R.string.torrent_marked, marked.size()))
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(action,
                        (dialog, which) -> {
                            if (!ready() || !batch.current(tunnel, listRevision, marked))
                                return;
                            request(batch.command(), result -> {
                                if (!batch.current(tunnel, listRevision, marked))
                                    return;
                                showBatch(batch, result);
                                transfers(page.offset(), page.revision());
                            });
                        })
                .show();
    }

    private void showBatch(TorrentControl.Batch batch, Map<String, String> fields) {
        Map<String, TorrentControl.Outcome> report;
        try {
            report = batch.report(fields);
        } catch (TorrentControl.UserMessageException incomplete) {
            // No mark is consumed on a partial or older reply.
            report = java.util.Collections.emptyMap();
        }
        var message = new StringBuilder();
        for (String id : batch.ids()) {
            var outcome = report.getOrDefault(id, TorrentControl.Outcome.UNKNOWN);
            if (outcome.confirmed())
                marked.remove(id);
            int label = switch (outcome) {
                case ACCEPTED -> R.string.torrent_batch_accepted;
                case UNCHANGED -> R.string.torrent_batch_unchanged;
                case MISSING -> R.string.torrent_batch_missing;
                case BUSY -> R.string.torrent_batch_busy;
                case BLOCKED -> R.string.torrent_batch_blocked;
                case UNKNOWN -> R.string.torrent_batch_unknown;
            };
            if (message.length() > 0)
                message.append('\n');
            message.append(getString(R.string.torrent_batch_row, id, getString(label)));
        }
        dialogBuilder()
                .setTitle(report.isEmpty() ? R.string.torrent_unconfirmed
                                           : R.string.torrent_batch_results)
                .setMessage(message)
                .setPositiveButton(android.R.string.ok, null)
                .show();
    }

    private void transfers(int offset, long revision) {
        if (!ready())
            return;
        long cursor = revision == 0 ? 0 : listCursor;
        if (revision != 0 && (cursor == 0 || revision != listRevision))
            return;
        if (cursor == 0) {
            // A rejected replacement must not leave the preceding
            // filter's rows actionable under a new selection.
            rows.removeAllViews();
            listCursor = 0;
        }
        var query = new TorrentControl.ListQuery(tunnel, offset, revision, cursor);
        setBulkEnabled(false);
        request(query.ordered(ORDERS[sortIndex], descending, cursor == 0 ? listFilter : ""),
                new TransferPageReceiver(query));
    }

    /**
     * The request gate checks the view generation before delivery.
     * Keep rendering in a separate callback so row actions and page
     * continuations do not recursively expand the lifecycle call tree.
     */
    private final class TransferPageReceiver implements Consumer<Map<String, String>> {
        private final TorrentControl.ListQuery query;

        TransferPageReceiver(TorrentControl.ListQuery query) {
            this.query = query;
        }

        @Override
        public void accept(Map<String, String> fields) {
            var page = query.read(tunnel, fields);
            int count = page.count();
            listCursor = query.resultCursor(fields, page);
            if (page.revision() != listRevision) {
                marked.clear();
                listRevision = page.revision();
            }
            rows.removeAllViews();
            if (listCursor == 0) {
                refresh();
                maybeRestoreCommentUi();
                return;
            }
            currentTunnelName = safeTunnelName(fields.getOrDefault("torrent.tunnel.name", ""));
            var visible = TorrentControl.visible(fields, count, "", false);
            setBulkEnabled(count > 0 && !busy);
            status.setText(currentTunnelName.isEmpty()
                            ? getResources().getQuantityString(
                                      R.plurals.torrent_count, page.total(), page.total())
                            : getResources().getQuantityString(R.plurals.torrent_session_count,
                                      page.total(), currentTunnelName, page.total()));
            if (page.total() > 16)
                status.append(" · " + pageTitle(page));
            status.append(" · " + getString(ORDER_LABELS[sortIndex]) + (descending ? " ↓" : " ↑"));
            if (page.total() > 16)
                button(rows, R.string.torrent_jump, ignored -> jumpToPage(page));
            if (!listFilter.isEmpty()) {
                status.append("\n"
                        + getString(visible.isEmpty() ? R.string.torrent_search_empty
                                                      : R.string.torrent_filter_active));
                button(rows, R.string.torrent_filter_clear, ignored -> {
                    if (ready()) {
                        marked.clear();
                        listFilter = "";
                        refresh();
                    }
                });
            }
            if (page.offset() > 0)
                button(rows, R.string.torrent_previous_page,
                        ignored -> transfers(Math.max(0, page.offset() - 16), page.revision()));
            var clear = button(rows, R.string.torrent_marked, ignored -> {
                if (ready()) {
                    marked.clear();
                    transfers(page.offset(), page.revision());
                }
            });
            var start = button(
                    rows, R.string.torrent_start_selected, ignored -> confirmBatch(true, page));
            var stop = button(
                    rows, R.string.torrent_stop_selected, ignored -> confirmBatch(false, page));
            Runnable update = () -> {
                clear.setText(getString(R.string.torrent_clear_marked, marked.size()));
                clear.setEnabled(!marked.isEmpty());
                start.setEnabled(!marked.isEmpty());
                stop.setEnabled(!marked.isEmpty());
                setBulkEnabled(count > 0 && !busy);
            };
            update.run();
            for (var row : visible) {
                String badge = getString(R.string.torrent_private_badge);
                String stateLabel = UiText.torrentStatus(requireContext(), row.status());
                String progress = UiText.percent(requireContext(), row.percent());
                MaterialButton button = UiFactory.button(requireContext());
                button.setText(row.displayLabel(badge, stateLabel, progress));
                UiFactory.applyRowSemantics(button,
                        row.accessibilityLabel(badge, stateLabel, progress,
                                UiText.diagnostic(requireContext(), row.error())));
                var owner = new TorrentControl.ListOwner(query.tunnel(), page.revision());
                button.setOnClickListener(view -> actions(owner, row));
                rows.addView(button);
                var mark =
                        new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
                mark.setText(getString(R.string.torrent_mark, row.name()));
                mark.setChecked(marked.contains(row.id()));
                mark.setOnClickListener(view -> {
                    if (!ready() || page.revision() != listRevision) {
                        mark.setChecked(marked.contains(row.id()));
                        return;
                    }
                    if (!mark.isChecked())
                        marked.remove(row.id());
                    else if (marked.size() == 16) {
                        mark.setChecked(false);
                        status.setText(R.string.torrent_mark_limit);
                    } else
                        marked.add(row.id());
                    update.run();
                });
                rows.addView(mark);
            }
            if (page.next() > 0)
                button(rows, R.string.torrent_next_page,
                        ignored -> transfers(page.next(), page.revision()));
            maybeRestoreCommentUi();
        }
    }

    private void sharePreview(TorrentRow row, String link, boolean minimal) {
        var owner = dialogBuilder();
        owner.setTitle(row.name())
                .setMessage(link)
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(R.string.torrent_share, (dialog, button) -> {
                    Intent intent = new Intent(Intent.ACTION_SEND)
                                            .setType("text/plain")
                                            .putExtra(Intent.EXTRA_TEXT, link);
                    startActivity(Intent.createChooser(intent, getString(R.string.torrent_share)));
                });
        if (minimal)
            owner.setNeutralButton(R.string.torrent_magnet_sources,
                    (dialog, button) -> new SourcePicker(row).load(0));
        owner.show();
    }

    /** One transient tracker selection across pages of one revision. */
    private final class SourcePicker {
        private final TorrentRow row;
        private final Map<Integer, String> chosen = new java.util.LinkedHashMap<>();
        private long revision;

        SourcePicker(TorrentRow row) {
            this.row = row;
        }

        void load(int offset) {
            var owner = dialogBuilder();
            var section = TorrentControl.Section.TRACKERS;
            request(section.query(tunnel, row.id(), offset, revision), fields -> {
                if (!owner.ready())
                    return;
                var page = TorrentControl.Page.read(section, fields);
                if (!row.id().equals(fields.get("detail.id"))
                        || !row.hash().equals(fields.get("detail.hash"))
                        || !row.magnet().equals(fields.get("detail.magnet"))
                        || !"0".equals(fields.get("detail.private"))
                        || !"0".equals(fields.get("detail.trackerPending"))
                        || !page.matches(offset, revision) || !"0".equals(fields.get("page.stale")))
                    throw new TorrentControl.UserMessageException(R.string.torrent_detail_stale);
                revision = page.revision();
                var form = new LinearLayout(requireContext());
                form.setOrientation(LinearLayout.VERTICAL);
                var notice = UiFactory.supportingText(
                        requireContext(), getString(R.string.torrent_magnet_confirm));
                form.addView(notice);
                for (int i = 0; i < page.count(); ++i) {
                    String prefix = "tracker." + i + ".";
                    if (!"1".equals(fields.get(prefix + "shareable")))
                        continue;
                    int slot = Integer.parseInt(fields.getOrDefault(prefix + "slot", "0"));
                    String endpoint = fields.get(prefix + "announce");
                    if (slot < 1 || slot > 512 || !TorrentControl.publicSource(endpoint)
                            || (chosen.containsKey(slot) && !endpoint.equals(chosen.get(slot))))
                        throw new TorrentControl.UserMessageException(
                                R.string.torrent_invalid_response);
                    var box = new com.google.android.material.checkbox.MaterialCheckBox(
                            requireContext());
                    box.setSaveEnabled(false);
                    box.setText(endpoint);
                    box.setChecked(chosen.containsKey(slot));
                    box.setOnCheckedChangeListener((view, checked) -> {
                        if (!owner.ready())
                            return;
                        if (!checked)
                            chosen.remove(slot);
                        else if (chosen.size() < 16)
                            chosen.put(slot, endpoint);
                        else {
                            box.setChecked(false);
                            notice.setText(R.string.torrent_mark_limit);
                        }
                    });
                    form.addView(box);
                }
                if (form.getChildCount() == 1)
                    notice.setText(R.string.torrent_magnet_none);
                var scroll = new ScrollView(requireContext());
                scroll.addView(form);
                owner.setTitle(getString(R.string.torrent_magnet_sources) + " · " + pageTitle(page))
                        .setView(scroll)
                        .setPositiveButton(
                                R.string.torrent_magnet_preview, (dialog, button) -> preview());
                if (page.offset() > 0)
                    owner.setNeutralButton(R.string.torrent_previous_page,
                            (dialog, button) -> load(Math.max(0, page.offset() - 16)));
                if (page.next() > 0)
                    owner.setNegativeButton(
                            R.string.torrent_next_page, (dialog, button) -> load(page.next()));
                else
                    owner.setNegativeButton(R.string.action_cancel, null);
                owner.show();
            });
        }

        private void preview() {
            if (chosen.isEmpty()) {
                status.setText(R.string.torrent_invalid_selection);
                return;
            }
            var owner = dialogBuilder();
            var endpoints = new java.util.ArrayList<>(chosen.values());
            request(TorrentControl.previewMagnet(tunnel, row.id(), revision, chosen.keySet()),
                    fields -> {
                        if (owner.ready())
                            sharePreview(row,
                                    TorrentControl.checkedMagnet(row, revision, endpoints, fields),
                                    false);
                    });
        }
    }

    /* Keep a label and its action together when private rows omit sharing.
     * The two destructive choices remain last in both menus. */
    enum RowAction {
        DETAILS(R.string.torrent_details),
        PAUSE(R.string.torrent_pause),
        RESUME(R.string.torrent_resume),
        START(R.string.action_start),
        STOP(R.string.action_stop),
        REANNOUNCE(R.string.torrent_reannounce),
        SHARE(R.string.torrent_share),
        FILES(R.string.torrent_priorities),
        RECHECK(R.string.torrent_recheck),
        PAYLOAD(R.string.torrent_payload_action),
        POLICY(R.string.torrent_policy),
        TRACKERS(R.string.torrent_trackers),
        PEERS(R.string.torrent_peers),
        WEB(R.string.torrent_web),
        COMMENTS(R.string.torrent_comments),
        METADATA(R.string.torrent_meta),
        REMOVE(R.string.torrent_remove),
        REMOVE_FILES(R.string.torrent_remove_files);

        final int label;

        RowAction(int label) {
            this.label = label;
        }

        static java.util.List<RowAction> menu(boolean shareable) {
            var choices = new java.util.ArrayList<>(java.util.Arrays.asList(values()));
            if (!shareable)
                choices.remove(SHARE);
            return java.util.Collections.unmodifiableList(choices);
        }
    }

    private void actions(TorrentControl.ListOwner owner, TorrentRow selection) {
        if (!ownsList(owner))
            return;
        String id = selection.id();
        String magnet = selection.magnet();
        String name = selection.name();
        String hash = selection.hash();
        var choices = RowAction.menu(TorrentControl.minimalMagnet(selection));
        String[] labels = new String[choices.size()];
        for (int i = 0; i < labels.length; ++i)
            labels[i] = getString(choices.get(i).label);
        dialogBuilder()
                .setTitle(selection.name())
                .setItems(labels,
                        (dialog, position) -> {
                            if (!ownsList(owner))
                                return;
                            switch (choices.get(position)) {
                            case DETAILS ->
                                request("TORRENT-DETAIL " + tunnel + " " + id, this::showFields);
                            case PAUSE ->
                                request("TORRENT-PAUSE " + tunnel + " " + id, ignored -> refresh());
                            case RESUME ->
                                request("TORRENT-RESUME " + tunnel + " " + id,
                                        ignored -> refresh());
                            case START -> single(id, TorrentControl.Action.START);
                            case STOP -> single(id, TorrentControl.Action.STOP);
                            case REANNOUNCE -> single(id, TorrentControl.Action.REANNOUNCE);
                            case SHARE -> sharePreview(selection, magnet, true);
                            case REMOVE -> confirmRemoval(owner, selection, false);
                            case TRACKERS ->
                                detailPage(id, hash, TorrentControl.Section.TRACKERS, 0, 0);
                            case COMMENTS -> {
                                try {
                                    int start = commentStartOffset(tunnel, id, hash);
                                    request(TorrentControl.commentPage(
                                                    tunnel, id, start, TorrentControl.COMMENT_PAGE),
                                            fields -> comments(id, fields));
                                } catch (IllegalArgumentException error) {
                                    if (status != null)
                                        status.setText(getString(
                                                R.string.torrent_error, errorText(error)));
                                }
                            }
                            case FILES -> {
                                markedFiles.clear();
                                detailPage(id, hash, TorrentControl.Section.FILES, 0, 0);
                            }
                            case RECHECK -> {
                                try {
                                    request(TorrentControl.recheck(tunnel, id),
                                            ignored -> refresh());
                                } catch (IllegalArgumentException error) {
                                    status.setText(
                                            getString(R.string.torrent_error, errorText(error)));
                                }
                            }
                            case PAYLOAD -> choosePayload(owner, selection);
                            case METADATA -> editMetadata(id);
                            case REMOVE_FILES -> confirmRemoval(owner, selection, true);
                            case PEERS -> detailPage(id, hash, TorrentControl.Section.PEERS, 0, 0);
                            case POLICY -> transferPolicy(id, hash, name);
                            case WEB -> detailPage(id, hash, TorrentControl.Section.WEB, 0, 0);
                            }
                        })
                .show();
    }

    private void single(String id, TorrentControl.Action action) {
        try {
            request(TorrentControl.single(tunnel, id, action), ignored -> refresh());
        } catch (IllegalArgumentException error) {
            if (status != null)
                status.setText(getString(R.string.torrent_error, errorText(error)));
        }
    }

    /** Match the row before consulting its persisted SAF grant on the service worker. */
    private void choosePayload(TorrentControl.ListOwner list, TorrentRow row) {
        if (!TorrentControl.PayloadTarget.valid(tunnel, currentTunnelName, row.id(), row.hash())) {
            status.setText(R.string.torrent_storage_stale);
            return;
        }
        var target = new TorrentControl.PayloadTarget(
                tunnel, currentTunnelName, row.id(), row.hash(), list.revision());
        var owner = dialogBuilder();
        request(target.detailRequest(), fields -> {
            if (!owner.ready())
                return;
            if (!target.matches(fields)) {
                status.setText(R.string.torrent_storage_stale);
                return;
            }
            showPayloadDialog(owner, target, row.name(), TorrentControl.PayloadTarget.paused(fields));
        });
    }

    private void showPayloadDialog(OwnedDialogBuilder owner, TorrentControl.PayloadTarget target,
            String title, boolean paused) {
        busy = true;
        status.setText(R.string.torrent_loading);
        model.readTorrentStorageStatus(target.name(), target.hash(), storageStatus -> {
            if (!finishRequest(owner.viewToken) || !owner.ready())
                return;
            status.setText("");
            // An unavailable service owner answers with an empty
            // diagnostic; render the shared "unknown" value instead of
            // an empty line inside the explanation. Storage status is a
            // closed token so locale catalogs never see provider text.
            String text = getString(storageStatusResource(storageStatus));
            owner.setTitle(title)
                    .setMessage(paused ? getString(R.string.torrent_payload_message, text)
                                       : text + "\n\n" + getString(R.string.torrent_storage_pause))
                    .setNegativeButton(R.string.action_cancel, null);
            if (paused)
                owner.setPositiveButton(R.string.torrent_select_directory,
                        (confirmation, which) -> launchPayloadPicker(target));
            owner.show();
        });
    }

    private void launchPayloadPicker(TorrentControl.PayloadTarget target) {
        if (!model.beginPayloadPicker(target)) {
            status.setText(R.string.torrent_busy);
            return;
        }
        try {
            selectPayloadTree.launch(null);
        } catch (RuntimeException unavailable) {
            model.takePayloadPicker();
            status.setText(R.string.torrent_storage_permission_required);
        }
    }

    static int storageStatusResource(String token) {
        if (token == null || token.isEmpty())
            return R.string.value_unknown;
        return switch (token) {
            case TorrentSafStorage.STATUS_UNAVAILABLE ->
                R.string.torrent_storage_status_unavailable;
            case TorrentSafStorage.STATUS_PRIVATE -> R.string.torrent_storage_status_private;
            case TorrentSafStorage.STATUS_REVOKED -> R.string.torrent_storage_status_revoked;
            case TorrentSafStorage.STATUS_READ_ONLY -> R.string.torrent_storage_status_read_only;
            case TorrentSafStorage.STATUS_CANCELLING -> R.string.torrent_storage_status_cancelling;
            case TorrentSafStorage.STATUS_BROKER_UNAVAILABLE ->
                R.string.torrent_storage_status_broker_unavailable;
            case TorrentSafStorage.STATUS_RECONNECTING ->
                R.string.torrent_storage_status_reconnecting;
            case TorrentSafStorage.STATUS_CONNECTED -> R.string.torrent_storage_status_connected;
            default -> R.string.value_unknown;
        };
    }

    private void editMetadata(String id) {
        request("TORRENT-DETAIL " + tunnel + " " + id, fields -> {
            if (!isAdded() || status == null)
                return;
            String currentComment = fields.getOrDefault("detail.comment", "");
            String currentCreatedBy = fields.getOrDefault("detail.createdBy", "");
            LinearLayout form = new LinearLayout(requireContext());
            form.setOrientation(LinearLayout.VERTICAL);
            int padding = getResources().getDimensionPixelSize(R.dimen.margin_medium);
            form.setPadding(padding, padding, padding, 0);
            TextInputLayout commentLayout = new TextInputLayout(requireContext());
            commentLayout.setHint(R.string.torrent_meta_comment);
            commentLayout.setHelperText(getString(R.string.torrent_meta_hint));
            TextInputEditText comment = new TextInputEditText(requireContext());
            comment.setFilters(new android.text.InputFilter[] {
                    new android.text.InputFilter.LengthFilter(1024)});
            comment.setText(currentComment);
            commentLayout.addView(comment);
            form.addView(commentLayout);
            TextInputLayout createdLayout = new TextInputLayout(requireContext());
            createdLayout.setHint(R.string.torrent_meta_created_by);
            TextInputEditText createdBy = new TextInputEditText(requireContext());
            createdBy.setFilters(new android.text.InputFilter[] {
                    new android.text.InputFilter.LengthFilter(255)});
            createdBy.setText(currentCreatedBy);
            createdLayout.addView(createdBy);
            form.addView(createdLayout);
            dialogBuilder()
                    .setTitle(R.string.torrent_meta)
                    .setView(form)
                    .setNegativeButton(R.string.action_cancel, null)
                    .setPositiveButton(android.R.string.ok,
                            (dialog, which) -> {
                                try {
                                    String commentText = String.valueOf(comment.getText());
                                    String createdText = String.valueOf(createdBy.getText());
                                    boolean commentChanged = !commentText.equals(currentComment);
                                    boolean createdChanged = !createdText.equals(currentCreatedBy);
                                    if (!commentChanged && !createdChanged)
                                        return;
                                    if (commentChanged && commentText.isEmpty()) {
                                        status.setText(getString(R.string.torrent_meta_failed));
                                        return;
                                    }
                                    if (createdChanged && createdText.isEmpty()) {
                                        status.setText(getString(R.string.torrent_meta_failed));
                                        return;
                                    }
                                    if (commentChanged) {
                                        request(TorrentControl.metaComment(tunnel, id, commentText),
                                                ignored
                                                -> finishMetadataEdit(createdChanged, id,
                                                        createdText, currentCreatedBy));
                                    } else {
                                        finishMetadataEdit(true, id, createdText, currentCreatedBy);
                                    }
                                } catch (IllegalArgumentException error) {
                                    status.setText(getString(R.string.torrent_meta_failed));
                                }
                            })
                    .show();
        });
    }

    private void finishMetadataEdit(
            boolean createdChanged, String id, String createdText, String currentCreatedBy) {
        if (!createdChanged || createdText.equals(currentCreatedBy)) {
            refresh();
            return;
        }
        try {
            request(TorrentControl.metaCreatedBy(tunnel, id, createdText), ignored -> refresh());
        } catch (IllegalArgumentException error) {
            status.setText(getString(R.string.torrent_meta_failed));
        }
    }

    private void webSources(String id, Map<String, String> fields, TorrentControl.Page page,
            OwnedDialogBuilder owner) {
        if (page.count() == 0) {
            status.setText(R.string.torrent_web_unavailable);
            return;
        }
        var choices = new java.util.ArrayList<TorrentControl.WebChoice>();
        var labels = new String[page.count()];
        for (int i = 0; i < page.count(); ++i) {
            var item = TorrentControl.WebChoice.read(page, fields, i);
            choices.add(item);
            String state = getString(item.active() ? R.string.torrent_web_active
                            : item.enabled()       ? R.string.value_enabled
                                                   : R.string.value_disabled);
            if (item.retrySeconds() > 0)
                state += " · "
                        + getString(R.string.torrent_web_retry,
                                android.text.format.DateUtils.formatElapsedTime(
                                        item.retrySeconds()));
            labels[i] = item.slot() + " · " + item.host() + " · " + state;
        }
        owner.setTitle(getString(R.string.torrent_web) + " · " + pageTitle(page))
                .setItems(labels,
                        (dialog, index) -> {
                            var item = choices.get(index);
                            var command = item.command(tunnel, id);
                            dialogBuilder()
                                    .setTitle(labels[index])
                                    .setMessage(getString(item.enabled() ? R.string.torrent_web_off
                                                                         : R.string.torrent_web_on,
                                            item.host()))
                                    .setNegativeButton(android.R.string.cancel, null)
                                    .setPositiveButton(android.R.string.ok,
                                            (choice, button)
                                                    -> request(command, ignored -> refresh()))
                                    .show();
                        })
                .show();
    }

    private void transferPolicy(String id, String hash, String name) {
        var owner = dialogBuilder();
        request("TORRENT-DETAIL " + tunnel + " " + id, fields -> {
            if (!owner.ready())
                return;
            if (!id.equals(fields.get("detail.id")) || hash.isEmpty()
                    || !hash.equalsIgnoreCase(fields.get("detail.hash")))
                throw new TorrentControl.UserMessageException(R.string.torrent_page_stale);
            var policy = TorrentControl.TransferPolicy.read(fields);
            String summary = getString(R.string.torrent_policy_session, policy.session());
            if (policy.history())
                summary += "\n"
                        + getString(R.string.torrent_history_stats, policy.uploaded(),
                                policy.hour().equals("0") ? "-" : policy.hour())
                        + "\n"
                        + getString(R.string.torrent_history_dates,
                                policy.added().equals("0") ? "-" : policy.added(),
                                policy.completed().equals("0") ? "-" : policy.completed());
            if (policy.failed() || policy.pending())
                summary += "\n"
                        + getString(policy.failed() ? R.string.torrent_policy_error
                                                    : R.string.torrent_policy_pending);
            String order = getString(
                    policy.sequential() ? R.string.torrent_order_off : R.string.torrent_order_on);
            String history = getString(
                    policy.history() ? R.string.torrent_history_off : R.string.torrent_history_on);
            String[] options = policy.history()
                    ? new String[] {order, history, getString(R.string.torrent_history_clear)}
                    : new String[] {order, history};
            owner.setTitle(name + "\n" + summary)
                    .setItems(options,
                            (dialog, choice)
                                    -> dialogBuilder()
                                            .setTitle(name)
                                            .setMessage(options[choice])
                                            .setPositiveButton(android.R.string.ok,
                                                    (confirm, button)
                                                            -> request(policy.command(
                                                                               tunnel, id, choice),
                                                                    ignored -> refresh()))
                                            .setNegativeButton(android.R.string.cancel, null)
                                            .show())
                    .show();
        });
    }

    private void detailPage(
            String id, String hash, TorrentControl.Section section, int offset, long revision) {
        var owner = dialogBuilder();
        request(section.query(tunnel, id, offset, revision), fields -> {
            if (!owner.ready())
                return;
            if (!id.equals(fields.get("detail.id")) || hash.isEmpty()
                    || !hash.equalsIgnoreCase(fields.get("detail.hash"))) {
                refresh();
                return;
            }
            var page = TorrentControl.Page.read(section, fields);
            boolean stale = "1".equals(fields.get("page.stale"));
            if (stale ? page.offset() != 0 : !page.matches(offset, revision))
                throw new IllegalArgumentException("Invalid detail window");
            if (stale)
                status.setText(R.string.torrent_detail_stale);
            if (page.offset() > 0)
                owner.setNeutralButton(R.string.torrent_previous_page,
                        (dialog, button)
                                -> detailPage(id, hash, section, Math.max(0, page.offset() - 16),
                                        page.revision()));
            if (page.next() > 0)
                owner.setPositiveButton(R.string.torrent_next_page,
                        (dialog, button)
                                -> detailPage(id, hash, section, page.next(), page.revision()));
            owner.setNegativeButton(R.string.action_cancel, null);
            switch (section) {
            case FILES -> priorities(id, fields, page, owner);
            case TRACKERS -> trackers(id, fields, page, owner);
            case WEB -> webSources(id, fields, page, owner);
            case PEERS -> {
                StringBuilder peers = new StringBuilder();
                for (int i = 0; i < page.count(); ++i) {
                    String prefix = "peer." + i + ".";
                    peers.append(fields.getOrDefault(prefix + "ident", ""))
                            .append('\n')
                            .append(fields.getOrDefault(prefix + "client", ""))
                            .append(" · ")
                            .append(UiText.peerProgress(requireContext(),
                                    fields.getOrDefault(prefix + "progress", "0")))
                            .append('\n');
                }
                owner.setTitle(getString(R.string.torrent_peers) + " · " + pageTitle(page))
                        .setMessage(peers)
                        .show();
            }
            case LIST -> throw new IllegalArgumentException("Expected a torrent section");
            }
        });
    }

    private void trackers(String id, Map<String, String> fields, TorrentControl.Page page,
            OwnedDialogBuilder owner) {
        boolean fixed = "1".equals(fields.get("detail.private"));
        boolean pending = "1".equals(fields.get("detail.trackerPending"));
        if (pending)
            status.setText(R.string.torrent_policy_pending);
        else if ("1".equals(fields.get("detail.trackerError")))
            status.setText(R.string.torrent_policy_error);
        java.util.List<String> addresses = new java.util.ArrayList<>();
        int[] slots = new int[page.count()];
        for (int i = 0; i < page.count(); ++i) {
            String prefix = "tracker." + i + ".";
            int slot = Integer.parseInt(fields.getOrDefault(prefix + "slot", "0"));
            int tier = Integer.parseInt(fields.getOrDefault(prefix + "tier", "-1"));
            if (slot < 1 || slot > 512 || tier < -1 || tier >= 512)
                throw new TorrentControl.UserMessageException(R.string.torrent_invalid_response);
            slots[i] = slot;
            addresses.add(slot + ("1".equals(fields.get(prefix + "primary")) ? "* " : " ") + "["
                    + (tier + 1) + "] " + fields.get(prefix + "announce"));
        }
        if (!fixed && !pending)
            addresses.add(getString(R.string.torrent_tracker_add));
        owner.setTitle(getString(R.string.torrent_trackers) + " · " + pageTitle(page))
                .setItems(addresses.toArray(new String[0]),
                        (dialog, which) -> {
                            if (fixed || pending) {
                                status.setText(fixed ? R.string.torrent_private_trackers_fixed
                                                     : R.string.torrent_policy_pending);
                                return;
                            }
                            editTracker(id, which == page.count() ? 0 : slots[which],
                                    page.revision(), addresses.get(which));
                        })
                .show();
    }

    private void submitTracker(String id, long revision, String command) {
        var scope = dialogBuilder();
        request(command, result -> {
            if (!scope.current())
                return;
            status.setText(R.string.torrent_policy_pending);
            watchTracker(scope, id, revision, 12);
        });
    }

    private void watchTracker(OwnedDialogBuilder scope, String id, long revision, int remaining) {
        if (remaining <= 0 || !scope.current())
            return;
        delayedCallbacks.postDelayed(() -> {
            if (!scope.current() || busy)
                return;
            request("TORRENT-DETAIL " + tunnel + " " + id, fields -> {
                if (!scope.current() || !id.equals(fields.get("detail.id")))
                    return;
                String expected = Long.toString(revision);
                if (expected.equals(fields.get("detail.lastTrackerEdit"))) {
                    status.setText("0".equals(fields.get("detail.trackerError"))
                                    ? R.string.torrent_tracker_saved
                                    : R.string.torrent_policy_error);
                } else if (expected.equals(fields.get("detail.trackerRevision"))
                        && "1".equals(fields.get("detail.trackerPending"))) {
                    status.setText(R.string.torrent_policy_pending);
                    watchTracker(scope, id, revision, remaining - 1);
                } else {
                    status.setText(R.string.torrent_detail_stale);
                }
            });
        }, 1500);
    }

    private void editTracker(String id, int slot, long revision, String preview) {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        LinearLayout form = new LinearLayout(requireContext());
        form.setOrientation(LinearLayout.VERTICAL);
        TextInputLayout layout = new TextInputLayout(requireContext());
        layout.setHelperText(getString(
                slot == 0 ? R.string.torrent_tracker_paused : R.string.torrent_tracker_keep));
        TextInputEditText input = new TextInputEditText(layout.getContext());
        input.setHint(R.string.torrent_tracker_hint);
        input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        input.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(2048)});
        layout.addView(input);
        form.addView(layout);
        var level = new TextInputLayout(requireContext());
        level.setHint(R.string.torrent_tracker_tier);
        var tier = new TextInputEditText(level.getContext());
        tier.setInputType(android.text.InputType.TYPE_CLASS_NUMBER);
        tier.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(3)});
        tier.setText(UiFormat.numericInput(0));
        level.addView(tier);
        form.addView(level);
        var primary = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        primary.setText(R.string.torrent_tracker_primary);
        form.addView(primary);
        var scroll = new ScrollView(requireContext());
        scroll.addView(form);
        if (slot != 0)
            dialogOwner.setNeutralButton(R.string.torrent_tracker_remove,
                    (choice, button)
                            -> submitTracker(id, revision,
                                    TorrentControl.editTracker(
                                            tunnel, id, revision, slot, 0, false, true, "")));
        var dialog = dialogOwner.setTitle(preview)
                             .setView(scroll)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(slot == 0 ? R.string.torrent_tracker_add
                                                          : R.string.torrent_tracker_edit,
                                     null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!dialogOwner.ready())
                                return;
                            try {
                                String address = String.valueOf(input.getText()).trim();
                                int target = Integer.parseInt(String.valueOf(tier.getText()));
                                String command = TorrentControl.editTracker(tunnel, id, revision,
                                        slot, target, primary.isChecked(), false, address);
                                dialog.dismiss();
                                submitTracker(id, revision, command);
                            } catch (IllegalArgumentException error) {
                                layout.setError(getString(R.string.torrent_invalid_tracker));
                            }
                        }));
        showDialog(dialogOwner, dialog);
    }

    private void fetchMetadata() {
        var owner = dialogBuilder();
        if (!owner.ready())
            return;
        request("TORRENT-SESSION " + tunnel, fields -> {
            if (!owner.ready())
                return;
            var fetch = TorrentControl.Fetch.read(fields);
            owner.setTitle(R.string.torrent_fetch);
            if ("ready".equals(fetch.phase()) || "reading".equals(fetch.phase())) {
                boolean ready = "ready".equals(fetch.phase());
                owner.setMessage(
                             ready ? getString(R.string.torrent_fetch_preview, fetch.host(),
                                             fetch.hash(),
                                             UiFormat.exactBytes(requireContext(), fetch.bytes()),
                                             UiFormat.exactBytes(requireContext(), fetch.payload()))
                                   : getString(R.string.torrent_fetch_reading, fetch.host()))
                        .setNegativeButton(R.string.action_cancel,
                                (dialog, button)
                                        -> request(
                                                fetch.finish(tunnel, false), result -> refresh()))
                        .setPositiveButton(ready ? android.R.string.ok : R.string.action_refresh,
                                (dialog, button) -> {
                                    if (ready)
                                        request(fetch.finish(tunnel, true), result -> refresh());
                                    else
                                        fetchMetadata();
                                })
                        .show();
                return;
            }
            TextInputLayout layout = new TextInputLayout(requireContext());
            TextInputEditText input = new TextInputEditText(layout.getContext());
            input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_VARIATION_URI);
            input.setHint(R.string.torrent_fetch_hint);
            input.setFilters(new android.text.InputFilter[] {
                    new android.text.InputFilter.LengthFilter(2048)});
            layout.addView(input);
            if ("failed".equals(fetch.phase()))
                layout.setError(getString(R.string.torrent_fetch_failed));
            owner.setView(layout)
                    .setPositiveButton(R.string.torrent_fetch,
                            (dialog, button) -> {
                                try {
                                    request(fetch.start(tunnel, String.valueOf(input.getText())),
                                            result -> fetchMetadata());
                                } catch (IllegalArgumentException error) {
                                    status.setText(errorText(error));
                                }
                            })
                    .setNegativeButton(R.string.action_cancel, null)
                    .show();
        });
    }

    private void addMagnet() {
        addMagnet("");
    }

    private void addMagnet(String initial) {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        TextInputLayout layout = new TextInputLayout(requireContext());
        TextInputEditText input = new TextInputEditText(layout.getContext());
        input.setHint(R.string.torrent_magnet_hint);
        input.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        input.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(2048)});
        if (initial != null && !initial.isEmpty())
            input.setText(initial);
        layout.addView(input);
        var dialog = dialogOwner.setTitle(R.string.torrent_add_magnet)
                             .setView(layout)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(R.string.torrent_add_magnet, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!dialogOwner.ready())
                                return;
                            try {
                                String raw = String.valueOf(input.getText());
                                String command = TorrentControl.magnet(tunnel, raw);
                                if (busy)
                                    return;
                                dialog.dismiss();
                                String topic = TorrentControl.importTopic(raw);
                                if (topic != null) {
                                    dialogBuilder()
                                            .setTitle(R.string.torrent_add_magnet)
                                            .setMessage(
                                                    getString(R.string.torrent_hash_preview, topic))
                                            .setNegativeButton(R.string.action_cancel, null)
                                            .setPositiveButton(android.R.string.ok,
                                                    (confirmation, which)
                                                            -> request(
                                                                    command, result -> refresh()))
                                            .show();
                                } else {
                                    request(command, result -> refresh());
                                }
                            } catch (IllegalArgumentException error) {
                                layout.setError(errorText(error));
                            }
                        }));
        showDialog(dialogOwner, dialog);
    }

    private void renderCheck(TextView label, TorrentControl.Check job) {
        int phase = job.active()            ? R.string.torrent_check_active
                : job.done() == job.total() ? R.string.torrent_check_last
                                            : R.string.torrent_check_interrupted;
        label.setText(getString(R.string.torrent_check_summary, getString(phase), job.done(),
                job.total(), job.invalid(), job.errors()));
    }

    // Only one pending read per visible detail. A delayed response
    // must not update a replacement torrent or restart a closed poll.
    private void refreshCheck(OwnedDialogBuilder owner, TextView label,
            TorrentControl.Check previous, String id, String hash, String revision) {
        if (!previous.active() || !id.matches("[1-9][0-9]{0,9}") || hash.isEmpty()
                || !revision.matches("[1-9][0-9]{0,18}"))
            return;
        delayedCallbacks.postDelayed(() -> {
            if (!label.isShown() || !label.isAttachedToWindow() || !owner.current() || busy)
                return;
            request("TORRENT-DETAIL " + tunnel + " " + id, fields -> {
                if (!label.isAttachedToWindow() || !owner.current()
                        || !id.equals(fields.get("detail.id"))
                        || !hash.equals(fields.get("detail.hash"))
                        || !revision.equals(fields.get("detail.policyRevision")))
                    return;
                var next = TorrentControl.Check.read(fields);
                if (next != null && next.follows(previous)) {
                    renderCheck(label, next);
                    refreshCheck(owner, label, next, id, hash, revision);
                }
            });
        }, 2000);
    }

    private void showFields(Map<String, String> fields) {
        StringBuilder text = new StringBuilder();
        if (fields.containsKey("dht.numNodes")) {
            text.append(getString(R.string.torrent_dht_summary,
                    UiText.counter(requireContext(), fields.getOrDefault("dht.numNodes", "0")),
                    UiText.counter(requireContext(), fields.getOrDefault("dht.numBuckets", "0")),
                    UiText.counter(requireContext(), fields.getOrDefault("dht.numTorrents", "0")),
                    UiText.counter(
                            requireContext(), fields.getOrDefault("dht.numFailedPeers", "0"))));
        } else {
            text.append(fields.getOrDefault("detail.name", ""))
                    .append('\n')
                    .append(UiText.torrentStatus(
                            requireContext(), fields.getOrDefault("detail.status", "")))
                    .append('\n')
                    .append(UiText.torrentVerification(
                            requireContext(), fields.get("detail.swarmSeed")))
                    .append('\n')
                    .append(fields.getOrDefault("detail.hash", ""))
                    .append('\n')
                    .append(getString(R.string.torrent_transfer_summary,
                            UiText.counter(
                                    requireContext(), fields.getOrDefault("detail.have", "0")),
                            UiText.counter(requireContext(),
                                    fields.getOrDefault("detail.wanted",
                                            fields.getOrDefault("detail.total", "0"))),
                            UiText.counter(
                                    requireContext(), fields.getOrDefault("detail.downRate", "0")),
                            UiText.counter(
                                    requireContext(), fields.getOrDefault("detail.upRate", "0"))))
                    .append('\n')
                    .append("1".equals(fields.get("detail.private"))
                                    ? getString(R.string.torrent_private_summary_yes)
                                    : getString(R.string.torrent_private_summary_no))
                    .append('\n')
                    .append(UiText.diagnostic(
                            requireContext(), fields.getOrDefault("detail.error", "")));
            var budget = TorrentControl.PeerBudget.read(fields, false);
            if (budget != null)
                text.append('\n').append(peerSummary(budget));
            text.append('\n').append(getString(R.string.torrent_files)).append('\n');
            for (int i = 0; i < 1000 && fields.containsKey("file." + i + ".name"); ++i) {
                String prefix = "file." + i + ".";
                text.append(fields.get(prefix + "name"))
                        .append("\n")
                        .append(getString(R.string.torrent_file_progress,
                                UiText.counter(requireContext(),
                                        fields.getOrDefault(prefix + "completed", "0")),
                                UiText.counter(requireContext(),
                                        fields.getOrDefault(prefix + "length", "0"))))
                        .append('\n');
            }
            text.append('\n').append(getString(R.string.torrent_peers)).append('\n');
            for (int i = 0; i < 200 && fields.containsKey("peer." + i + ".ident"); ++i) {
                String prefix = "peer." + i + ".";
                text.append(fields.get(prefix + "ident"))
                        .append('\n')
                        .append(fields.getOrDefault(prefix + "client", ""))
                        .append(" · ")
                        .append(UiText.peerProgress(
                                requireContext(), fields.getOrDefault(prefix + "progress", "0")))
                        .append('\n');
            }
            text.append('\n').append(getString(R.string.torrent_trackers)).append('\n');
            for (int i = 0; i < 100 && fields.containsKey("tracker." + i + ".announce"); ++i) {
                String prefix = "tracker." + i + ".";
                text.append(fields.get(prefix + "announce"))
                        .append('\n')
                        .append(UiText.diagnostic(
                                requireContext(), fields.getOrDefault(prefix + "lastResult", "")))
                        .append('\n');
            }
        }
        TextView body = UiFactory.body(requireContext(), text);
        body.setTextIsSelectable(true);
        ScrollView scroll = new ScrollView(requireContext());
        LinearLayout content = new LinearLayout(requireContext());
        content.setOrientation(LinearLayout.VERTICAL);
        var check = TorrentControl.Check.read(fields);
        TextView label = UiFactory.body(requireContext(), "");
        if (check != null) {
            renderCheck(label, check);
            content.addView(label);
        }
        content.addView(body);
        scroll.addView(content);
        var owner = dialogBuilder();
        owner.setTitle(R.string.torrent_details)
                .setView(scroll)
                .setPositiveButton(android.R.string.ok, null)
                .show();
        if (check != null)
            refreshCheck(owner, label, check, fields.getOrDefault("detail.id", ""),
                    fields.getOrDefault("detail.hash", ""),
                    fields.getOrDefault("detail.policyRevision", ""));
    }

    private record CreationMetadataFields(TextInputLayout commentLayout, TextInputEditText comment,
            TextInputLayout createdLayout, TextInputEditText createdBy,
            TextInputLayout webSeedLayout, TextInputEditText webSeeds) {}

    private static String inputText(TextInputEditText input) {
        CharSequence value = input.getText();
        return value == null ? "" : value.toString();
    }

    /*
     * Optional metainfo comment, created-by and BEP 19 web-seed fields
     * shared by the private-root and SAF creation dialogs.
     * TorrentControl checks the UTF-8, URL and count limits; the input
     * filters only bound typing.
     */
    private CreationMetadataFields addCreationMetadataFields(LinearLayout form) {
        TextInputLayout commentLayout = new TextInputLayout(requireContext());
        commentLayout.setHint(R.string.torrent_meta_comment);
        commentLayout.setHelperText(getString(R.string.torrent_create_metadata_hint));
        TextInputEditText comment = new TextInputEditText(commentLayout.getContext());
        comment.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        comment.setMinLines(2);
        comment.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(
                        TorrentControl.MAX_CREATE_COMMENT_BYTES)});
        commentLayout.addView(comment);
        form.addView(commentLayout);
        TextInputLayout createdLayout = new TextInputLayout(requireContext());
        createdLayout.setHint(R.string.torrent_meta_created_by);
        TextInputEditText createdBy = new TextInputEditText(createdLayout.getContext());
        createdBy.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(
                        TorrentControl.MAX_CREATE_CREATED_BY_BYTES)});
        createdLayout.addView(createdBy);
        form.addView(createdLayout);
        TextInputLayout webSeedLayout = new TextInputLayout(requireContext());
        webSeedLayout.setHint(R.string.torrent_create_web_seeds_hint);
        TextInputEditText webSeeds = new TextInputEditText(webSeedLayout.getContext());
        webSeeds.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        webSeeds.setMinLines(2);
        webSeeds.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(8192)});
        webSeedLayout.addView(webSeeds);
        form.addView(webSeedLayout);
        return new CreationMetadataFields(
                commentLayout, comment, createdLayout, createdBy, webSeedLayout, webSeeds);
    }

    /*
     * Private torrents cannot advertise web seeds. Disable and clear the
     * optional web-seed field while the private choice is selected;
     * TorrentControl still rejects the combination on validation.
     */
    private void bindPrivateWebSeedState(
            com.google.android.material.checkbox.MaterialCheckBox privacy,
            CreationMetadataFields metadata) {
        privacy.setOnCheckedChangeListener((button, checked) -> {
            metadata.webSeedLayout().setEnabled(!checked);
            metadata.webSeeds().setEnabled(!checked);
            if (checked) {
                metadata.webSeedLayout().setError(null);
                if (!inputText(metadata.webSeeds()).isEmpty())
                    metadata.webSeeds().setText("");
            }
        });
        metadata.webSeedLayout().setEnabled(!privacy.isChecked());
        metadata.webSeeds().setEnabled(!privacy.isChecked());
    }

    /*
     * Configure SAF metainfo creation for one picked document or tree.
     * Tracker and privacy choices are revalidated against the current
     * catalog revision before submit, and the dialog token fences every
     * nested picker/choice callback against a recreated view.
     */
    private void configureSafCreation(android.net.Uri source, boolean tree) {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        LinearLayout options = column.content();
        TextInputLayout trackersLayout = new TextInputLayout(requireContext());
        trackersLayout.setHint(R.string.torrent_create_trackers_hint);
        TextInputEditText trackers = new TextInputEditText(trackersLayout.getContext());
        trackers.setMinLines(2);
        trackers.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(8192)});
        trackersLayout.addView(trackers);
        options.addView(trackersLayout);
        var privacy = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        privacy.setText(R.string.torrent_private_hint);
        options.addView(privacy);
        CreationMetadataFields metadata = addCreationMetadataFields(options);
        bindPrivateWebSeedState(privacy, metadata);
        long[] selectionRevision = {0};
        if (!currentTunnelName.isEmpty()) {
            button(options, R.string.torrent_catalog, ignored -> {
                if (!dialogOwner.ready())
                    return;
                request("TORRENT-SESSION " + tunnel, fields -> {
                    if (!dialogOwner.ready())
                        return;
                    var catalog = TorrentControl.Catalog.read(fields);
                    if (catalog.pending()
                            || (selectionRevision[0] != 0
                                    && catalog.revision() != selectionRevision[0])) {
                        trackersLayout.setError(getString(R.string.torrent_page_stale));
                        return;
                    }
                    var choices = new java.util.ArrayList<TorrentControl.CatalogEntry>();
                    for (var entry : catalog.entries())
                        if (entry.allows(privacy.isChecked()))
                            choices.add(entry);
                    if (choices.isEmpty()) {
                        trackersLayout.setError(getString(R.string.torrent_catalog_empty));
                        return;
                    }
                    String[] labels = new String[choices.size()];
                    for (int i = 0; i < labels.length; ++i)
                        labels[i] = catalogDescription(choices.get(i));
                    dialogBuilder()
                            .setTitle(R.string.torrent_catalog)
                            .setItems(labels,
                                    (window, choice) -> {
                                        if (!dialogOwner.ready())
                                            return;
                                        String current = String.valueOf(trackers.getText()).trim();
                                        String updated = appendCreationTracker(
                                                current, choices.get(choice).endpoint());
                                        if (updated.length() > 8192) {
                                            trackersLayout.setError(
                                                    getString(R.string.torrent_catalog_error));
                                            return;
                                        }
                                        trackersLayout.setError(null);
                                        trackers.setText(updated);
                                        selectionRevision[0] = catalog.revision();
                                    })
                            .show();
                });
            });
        }
        var size = UiFactory.button(requireContext());
        int[] pieceLength = {CREATE_PIECE_BYTES[6]};
        size.setText(getString(R.string.torrent_piece_size_value, pieceLength[0] / 1024));
        size.setOnClickListener(view -> {
            if (!dialogOwner.ready())
                return;
            String[] labels = new String[CREATE_PIECE_BYTES.length];
            int selected = 0;
            for (int i = 0; i < CREATE_PIECE_BYTES.length; ++i) {
                labels[i] =
                        getString(R.string.torrent_piece_size_value, CREATE_PIECE_BYTES[i] / 1024);
                if (CREATE_PIECE_BYTES[i] == pieceLength[0])
                    selected = i;
            }
            dialogBuilder()
                    .setTitle(R.string.torrent_piece_size_title)
                    .setSingleChoiceItems(labels, selected,
                            (choice, which) -> {
                                if (!dialogOwner.ready()) {
                                    choice.dismiss();
                                    return;
                                }
                                pieceLength[0] = CREATE_PIECE_BYTES[which];
                                size.setText(getString(
                                        R.string.torrent_piece_size_value, pieceLength[0] / 1024));
                                choice.dismiss();
                            })
                    .show();
        });
        options.addView(size);
        var dialog = dialogOwner.setTitle(R.string.torrent_create_saf_title)
                             .setMessage(R.string.torrent_create_saf_message)
                             .setView(column.scroll())
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(R.string.torrent_create, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!dialogOwner.ready())
                                return;
                            try {
                                trackersLayout.setError(null);
                                metadata.commentLayout().setError(null);
                                metadata.createdLayout().setError(null);
                                metadata.webSeedLayout().setError(null);
                                String value = String.valueOf(trackers.getText()).trim();
                                java.util.List<java.util.List<String>> tiers =
                                        TorrentControl.parseCreationTrackerTiers(value);
                                int trackerTotal = 0;
                                for (var tier : tiers)
                                    trackerTotal += tier.size();
                                if (trackerTotal > TorrentControl.MAX_SAF_TRACKERS)
                                    throw new TorrentControl.UserMessageException(
                                            R.string.torrent_create_trackers_invalid);
                                if (privacy.isChecked() && trackerTotal == 0)
                                    throw new TorrentControl.UserMessageException(
                                            R.string.torrent_private_tracker_required);
                                String[] addresses = new String[trackerTotal];
                                int trackerIndex = 0;
                                for (var tier : tiers)
                                    for (String address : tier)
                                        addresses[trackerIndex++] = address;
                                String webSeedsText = inputText(metadata.webSeeds());
                                var webSeedList =
                                        TorrentControl.parseCreationWebSeeds(webSeedsText);
                                TorrentControl.validateCreationWebSeeds(
                                        webSeedList, privacy.isChecked());
                                String[] webSeeds = webSeedList.toArray(new String[0]);
                                String commentText = inputText(metadata.comment());
                                String createdByText = inputText(metadata.createdBy());
                                String[] arguments = TorrentControl.safCreationArguments(
                                        tiers, commentText, createdByText, webSeeds);
                                boolean restricted = privacy.isChecked();
                                if (currentTunnelName.isEmpty() || addresses.length == 0) {
                                    model.createSafTorrent(
                                            source, tree, pieceLength[0], arguments, restricted);
                                    dialog.dismiss();
                                    return;
                                }
                                int length = pieceLength[0];
                                request("TORRENT-SESSION " + tunnel, fields -> {
                                    if (!dialogOwner.ready() || restricted != privacy.isChecked()
                                            || length != pieceLength[0]
                                            || !value.equals(
                                                    String.valueOf(trackers.getText()).trim())
                                            || !commentText.equals(inputText(metadata.comment()))
                                            || !createdByText.equals(
                                                    inputText(metadata.createdBy()))
                                            || !webSeedsText.equals(inputText(metadata.webSeeds())))
                                        return;
                                    try {
                                        var catalog = TorrentControl.Catalog.read(fields);
                                        catalog.checkSelection(addresses, restricted,
                                                selectionRevision[0] == 0 ? catalog.revision()
                                                                          : selectionRevision[0]);
                                        model.createSafTorrent(
                                                source, tree, length, arguments, restricted);
                                        dialog.dismiss();
                                    } catch (IllegalArgumentException rejection) {
                                        setSafCreationFieldError(rejection, trackersLayout,
                                                metadata.commentLayout(), metadata.createdLayout(),
                                                metadata.webSeedLayout());
                                    }
                                });
                            } catch (IllegalArgumentException error) {
                                setSafCreationFieldError(error, trackersLayout,
                                        metadata.commentLayout(), metadata.createdLayout(),
                                        metadata.webSeedLayout());
                            }
                        }));
        showDialog(dialogOwner, dialog);
    }

    private void createTorrent() {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        LinearLayout form = column.content();
        TextInputLayout sourceLayout = new TextInputLayout(requireContext());
        sourceLayout.setHelperText(getString(R.string.torrent_create_help));
        TextInputEditText source = new TextInputEditText(sourceLayout.getContext());
        source.setHint(R.string.torrent_create_source);
        source.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(2048)});
        sourceLayout.addView(source);
        form.addView(sourceLayout);

        int[] pieceBytes = {0};
        var size = UiFactory.button(requireContext());
        size.setText(R.string.torrent_piece_size_auto);
        size.setOnClickListener(view -> {
            if (!dialogOwner.ready())
                return;
            String[] labels = new String[CREATE_PIECE_BYTES.length + 1];
            labels[0] = getString(R.string.torrent_piece_size_auto);
            for (int i = 0; i < CREATE_PIECE_BYTES.length; ++i)
                labels[i + 1] =
                        getString(R.string.torrent_piece_size_value, CREATE_PIECE_BYTES[i] / 1024);
            int selected = 0;
            for (int i = 0; i < CREATE_PIECE_BYTES.length; ++i)
                if (pieceBytes[0] == CREATE_PIECE_BYTES[i])
                    selected = i + 1;
            dialogBuilder()
                    .setTitle(R.string.torrent_piece_size_title)
                    .setSingleChoiceItems(labels, selected,
                            (choice, which) -> {
                                if (!dialogOwner.ready())
                                    return;
                                pieceBytes[0] = which == 0 ? 0 : CREATE_PIECE_BYTES[which - 1];
                                size.setText(labels[which]);
                                choice.dismiss();
                            })
                    .show();
        });
        form.addView(size);

        var privacy = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        privacy.setText(R.string.torrent_private_hint);
        form.addView(privacy);

        TextInputLayout trackersLayout = new TextInputLayout(requireContext());
        trackersLayout.setHint(R.string.torrent_create_trackers_hint);
        TextInputEditText trackers = new TextInputEditText(trackersLayout.getContext());
        trackers.setMinLines(2);
        trackers.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(8192)});
        trackersLayout.addView(trackers);
        form.addView(trackersLayout);

        long[] selectionRevision = {0};
        if (!currentTunnelName.isEmpty()) {
            button(form, R.string.torrent_catalog, ignored -> {
                if (!dialogOwner.ready())
                    return;
                request("TORRENT-SESSION " + tunnel, fields -> {
                    if (!dialogOwner.ready())
                        return;
                    var catalog = TorrentControl.Catalog.read(fields);
                    if (catalog.pending()
                            || (selectionRevision[0] != 0
                                    && catalog.revision() != selectionRevision[0])) {
                        trackersLayout.setError(getString(R.string.torrent_page_stale));
                        return;
                    }
                    var choices = new java.util.ArrayList<TorrentControl.CatalogEntry>();
                    for (var entry : catalog.entries())
                        if (entry.allows(privacy.isChecked()))
                            choices.add(entry);
                    if (choices.isEmpty()) {
                        trackersLayout.setError(getString(R.string.torrent_catalog_empty));
                        return;
                    }
                    String[] labels = new String[choices.size()];
                    for (int i = 0; i < labels.length; ++i)
                        labels[i] = catalogDescription(choices.get(i));
                    dialogBuilder()
                            .setTitle(R.string.torrent_catalog)
                            .setItems(labels,
                                    (window, choice) -> {
                                        if (!dialogOwner.ready())
                                            return;
                                        String current = String.valueOf(trackers.getText()).trim();
                                        String updated = appendCreationTracker(
                                                current, choices.get(choice).endpoint());
                                        if (updated.length() > 8192) {
                                            trackersLayout.setError(
                                                    getString(R.string.torrent_catalog_error));
                                            return;
                                        }
                                        trackersLayout.setError(null);
                                        trackers.setText(updated);
                                        selectionRevision[0] = catalog.revision();
                                    })
                            .show();
                });
            });
        }

        CreationMetadataFields metadata = addCreationMetadataFields(form);
        bindPrivateWebSeedState(privacy, metadata);
        var dialog = dialogOwner.setTitle(R.string.torrent_create)
                             .setView(column.scroll())
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(R.string.torrent_create, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!dialogOwner.ready())
                                return;
                            String sourceName = String.valueOf(source.getText()).trim();
                            String trackerText = String.valueOf(trackers.getText()).trim();
                            String commentText = inputText(metadata.comment());
                            String createdByText = inputText(metadata.createdBy());
                            String webSeedsText = inputText(metadata.webSeeds());
                            boolean restricted = privacy.isChecked();
                            int length = pieceBytes[0];
                            final String selectedCommand;
                            final java.util.List<java.util.List<String>> tiers;
                            try {
                                sourceLayout.setError(null);
                                trackersLayout.setError(null);
                                metadata.commentLayout().setError(null);
                                metadata.createdLayout().setError(null);
                                metadata.webSeedLayout().setError(null);
                                tiers = TorrentControl.parseCreationTrackerTiers(trackerText);
                                var webSeeds = TorrentControl.parseCreationWebSeeds(webSeedsText);
                                selectedCommand =
                                        TorrentControl.createV3(tunnel, length, restricted, tiers,
                                                commentText, createdByText, webSeeds, sourceName);
                            } catch (IllegalArgumentException error) {
                                setCreateFieldError(error, sourceLayout, trackersLayout,
                                        metadata.commentLayout(), metadata.createdLayout(),
                                        metadata.webSeedLayout());
                                return;
                            }
                            if (busy)
                                return;
                            var addresses = new java.util.ArrayList<String>();
                            for (var tier : tiers)
                                addresses.addAll(tier);
                            final int selectedTunnel = tunnel;
                            if (currentTunnelName.isEmpty() || addresses.isEmpty()) {
                                dialog.dismiss();
                                submitCreation(selectedCommand, selectedTunnel);
                                return;
                            }
                            final String[] flatTrackers = addresses.toArray(new String[0]);
                            request("TORRENT-SESSION " + selectedTunnel, fields -> {
                                if (!dialogOwner.ready() || restricted != privacy.isChecked()
                                        || length != pieceBytes[0]
                                        || !sourceName.equals(
                                                String.valueOf(source.getText()).trim())
                                        || !trackerText.equals(
                                                String.valueOf(trackers.getText()).trim())
                                        || !commentText.equals(inputText(metadata.comment()))
                                        || !createdByText.equals(inputText(metadata.createdBy()))
                                        || !webSeedsText.equals(inputText(metadata.webSeeds())))
                                    return;
                                try {
                                    var catalog = TorrentControl.Catalog.read(fields);
                                    catalog.checkSelection(flatTrackers, restricted,
                                            selectionRevision[0] == 0 ? catalog.revision()
                                                                      : selectionRevision[0]);
                                    dialog.dismiss();
                                    submitCreation(selectedCommand, selectedTunnel);
                                } catch (IllegalArgumentException rejection) {
                                    trackersLayout.setError(errorText(rejection));
                                }
                            });
                        }));
        showDialog(dialogOwner, dialog);
    }

    private static String appendCreationTracker(String current, String endpoint) {
        String trimmed = current == null ? "" : current.trim();
        if (trimmed.isEmpty())
            return endpoint;
        boolean explicit = false;
        for (String raw : trimmed.split("\\R", -1)) {
            String line = raw.trim();
            int colon = line.indexOf(':');
            if (colon <= 0)
                continue;
            boolean digits = true;
            for (int i = 0; i < colon; ++i) {
                char c = line.charAt(i);
                if (c < '0' || c > '9') {
                    digits = false;
                    break;
                }
            }
            if (digits) {
                explicit = true;
                break;
            }
        }
        return trimmed + "\n" + (explicit ? "0:" : "") + endpoint;
    }

    private void setCreateFieldError(IllegalArgumentException error, TextInputLayout sourceLayout,
            TextInputLayout trackersLayout, TextInputLayout commentLayout,
            TextInputLayout createdLayout, TextInputLayout webSeedLayout) {
        int resource =
                error instanceof TorrentControl.UserMessageException typed ? typed.messageRes() : 0;
        if (resource == R.string.torrent_create_comment_invalid) {
            commentLayout.setError(errorText(error));
            return;
        }
        if (resource == R.string.torrent_create_created_by_invalid) {
            createdLayout.setError(errorText(error));
            return;
        }
        if (resource == R.string.torrent_create_web_seed_invalid
                || resource == R.string.torrent_create_web_seeds_private) {
            webSeedLayout.setError(errorText(error));
            return;
        }
        boolean tracker = resource == R.string.torrent_invalid_tracker
                || resource == R.string.torrent_create_trackers_invalid
                || resource == R.string.torrent_create_tracker_required
                || resource == R.string.torrent_create_too_long
                || resource == R.string.torrent_page_stale
                || resource == R.string.torrent_catalog_error;
        (tracker ? trackersLayout : sourceLayout).setError(errorText(error));
    }

    private void setSafCreationFieldError(IllegalArgumentException error,
            TextInputLayout trackersLayout, TextInputLayout commentLayout,
            TextInputLayout createdLayout, TextInputLayout webSeedLayout) {
        int resource =
                error instanceof TorrentControl.UserMessageException typed ? typed.messageRes() : 0;
        if (resource == R.string.torrent_create_comment_invalid)
            commentLayout.setError(errorText(error));
        else if (resource == R.string.torrent_create_created_by_invalid)
            createdLayout.setError(errorText(error));
        else if (resource == R.string.torrent_create_web_seed_invalid
                || resource == R.string.torrent_create_web_seeds_private)
            webSeedLayout.setError(errorText(error));
        else
            trackersLayout.setError(errorText(error));
    }

    private void submitCreation(String command, int selectedTunnel) {
        request(command, ignored -> {
            if (selectedTunnel != tunnel)
                return;
            request("TORRENT-SESSION " + selectedTunnel, fields -> {
                if (selectedTunnel == tunnel)
                    showCreation(fields);
            });
        });
    }

    private void cancelEngineCreation() {
        final int selectedTunnel = tunnel;
        try {
            String command = TorrentControl.cancelCreate(selectedTunnel);
            request(command, ignored -> {
                if (selectedTunnel != tunnel)
                    return;
                request("TORRENT-SESSION " + selectedTunnel, fields -> {
                    if (selectedTunnel == tunnel)
                        showCreation(fields);
                });
            });
        } catch (IllegalArgumentException error) {
            if (status != null)
                status.setText(getString(R.string.torrent_error, errorText(error)));
        }
    }

    private TextInputEditText limitField(LinearLayout form, int label, int value) {
        TextInputLayout layout = new TextInputLayout(requireContext());
        layout.setHint(label);
        TextInputEditText input = new TextInputEditText(layout.getContext());
        input.setInputType(android.text.InputType.TYPE_CLASS_NUMBER);
        // Retain one excess digit for rejection of oversized pastes.
        input.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(8)});
        input.setText(UiFormat.numericInput(value));
        layout.addView(input);
        form.addView(layout);
        return input;
    }

    private String peerSummary(TorrentControl.PeerBudget budget) {
        String totals =
                getString(R.string.torrent_metadata_totals, budget.sent(), budget.rejected());
        if (budget.minimum() == 0)
            return totals;
        return totals + "\n"
                + (budget.minimum() == budget.maximum()
                                ? getString(R.string.torrent_effective_limit, budget.maximum())
                                : getString(R.string.torrent_effective_range, budget.minimum(),
                                          budget.maximum()));
    }

    private void showLimits(OwnedDialogBuilder owner, TorrentControl.SessionLimits limits,
            Map<String, String> fields) {
        var scroll = new android.widget.ScrollView(requireContext());
        var form = new LinearLayout(requireContext());
        form.setOrientation(LinearLayout.VERTICAL);
        int padding = getResources().getDimensionPixelSize(R.dimen.margin_medium);
        form.setPadding(padding, padding, padding, 0);
        scroll.addView(form);
        var refusals = TorrentControl.ProtocolRefusals.read(fields);
        if (refusals != null) {
            form.addView(UiFactory.supportingText(requireContext(),
                    getString(R.string.torrent_protocol_refusals, refusals.total(),
                            refusals.seconds())));
        }
        var budget = TorrentControl.PeerBudget.read(fields, true);
        if (budget != null) {
            form.addView(UiFactory.supportingText(requireContext(), peerSummary(budget)));
        }
        var down = limitField(form, R.string.torrent_limits_down, limits.down());
        var up = limitField(form, R.string.torrent_limits_up, limits.up());
        var slots = limitField(form, R.string.torrent_limits_slots, limits.slots());
        var peers = budget == null
                ? null
                : limitField(form, R.string.torrent_limits_peers, budget.ceiling());
        var save = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        save.setText(R.string.torrent_save_limits);
        form.addView(save);
        long revision = Long.parseLong(fields.getOrDefault("session.limitsRevision", "0"));
        String state = getString("1".equals(fields.get("session.limitsPersisted"))
                        ? R.string.torrent_limits_saved
                        : R.string.torrent_limits_runtime);
        if ("1".equals(fields.get("session.limitsClamped")))
            state += " [cap]";
        if ("1".equals(fields.get("session.limitsConfigured")))
            state += " [cfg]";
        if ("1".equals(fields.get("session.limitsPending")))
            state += " […]";
        else if ("1".equals(fields.get("session.limitsError")))
            state += " [!]";
        var dialog = owner.setTitle(R.string.torrent_limits)
                             .setMessage(getString(R.string.torrent_limits_help, limits.active(),
                                                 limits.slots())
                                     + "\n" + state)
                             .setNeutralButton(R.string.torrent_startup,
                                     (ignored, which) -> showStartup(fields))
                             .setView(scroll)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(android.R.string.ok, null)
                             .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!owner.ready())
                                return;
                            try {
                                String command = peers != null
                                        ? budget.update(tunnel, revision, save.isChecked(),
                                                  String.valueOf(down.getText()),
                                                  String.valueOf(up.getText()),
                                                  String.valueOf(slots.getText()),
                                                  String.valueOf(peers.getText()))
                                        : save.isChecked()
                                        ? TorrentControl.SessionLimits.save(tunnel, revision,
                                                  String.valueOf(down.getText()),
                                                  String.valueOf(up.getText()),
                                                  String.valueOf(slots.getText()))
                                        : TorrentControl.SessionLimits.command(tunnel,
                                                  String.valueOf(down.getText()),
                                                  String.valueOf(up.getText()),
                                                  String.valueOf(slots.getText()));
                                dialog.dismiss();
                                request(command, result -> refresh());
                            } catch (IllegalArgumentException error) {
                                if (peers != null
                                        && error
                                                instanceof TorrentControl
                                                        .UserMessageException message
                                        && message.messageRes() == R.string.torrent_limits_peers)
                                    peers.setError(errorText(error));
                                else
                                    slots.setError(errorText(error));
                            }
                        }));
        showDialog(owner, dialog);
    }

    private void showStartup(Map<String, String> fields) {
        var owner = dialogBuilder();
        if (!owner.ready())
            return;
        long revision = Long.parseLong(fields.getOrDefault("session.startupRevision", "0"));
        var form = new LinearLayout(requireContext());
        form.setOrientation(LinearLayout.VERTICAL);
        int inset = getResources().getDimensionPixelSize(R.dimen.margin_medium);
        form.setPadding(inset, inset, inset, 0);
        String value = fields.getOrDefault("session.startup", "0");
        var delay = limitField(form, R.string.torrent_startup_delay,
                "pause".equals(value) ? 0 : Integer.parseInt(value));
        var paused = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        paused.setText(R.string.torrent_startup_paused);
        paused.setChecked("pause".equals(value));
        delay.setEnabled(!paused.isChecked());
        paused.setOnCheckedChangeListener((button, checked) -> delay.setEnabled(!checked));
        form.addView(paused);
        String status = fields.getOrDefault("session.startupRemaining", "0") + " s";
        if ("1".equals(fields.get("session.startupPending")))
            status += " […]";
        else if ("1".equals(fields.get("session.startupError")))
            status += " [!]";
        boolean history = "1".equals(fields.get("session.historyDefault"));
        var dialog =
                owner.setTitle(R.string.torrent_startup)
                        .setMessage(status)
                        .setView(form)
                        .setNeutralButton(history ? R.string.torrent_default_history_off
                                                  : R.string.torrent_default_history_on,
                                (ignored, which) -> {
                                    if (!owner.ready() || revision <= 0)
                                        return;
                                    dialogBuilder()
                                            .setTitle(R.string.torrent_startup)
                                            .setMessage(history
                                                            ? R.string.torrent_default_history_stop
                                                            : R.string.torrent_default_history_consent)
                                            .setNegativeButton(R.string.action_cancel, null)
                                            .setPositiveButton(android.R.string.ok,
                                                    (confirm, action)
                                                            -> request(
                                                                    TorrentControl.SessionLimits.startup(
                                                                            tunnel, revision,
                                                                            history ? "hist"
                                                                                            + "or"
                                                                                            + "y-"
                                                                                            + "of"
                                                                                            + "f"
                                                                                    : "hist"
                                                                                            + "or"
                                                                                            + "y-"
                                                                                            + "o"
                                                                                            + "n"),
                                                                    result -> refresh()))
                                            .show();
                                })
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(android.R.string.ok, null)
                        .create();
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!owner.ready())
                                return;
                            try {
                                String command = TorrentControl.SessionLimits.startup(tunnel,
                                        revision,
                                        paused.isChecked() ? "pause"
                                                           : String.valueOf(delay.getText()));
                                dialog.dismiss();
                                request(command, result -> refresh());
                            } catch (IllegalArgumentException error) {
                                delay.setError(errorText(error));
                            }
                        }));
        showDialog(owner, dialog);
    }

    private void showCreation(Map<String, String> fields) {
        var creation = TorrentControl.Creation.read(fields);
        String status;
        if (creation.pending())
            status = getString(R.string.torrent_creation_pending);
        else if (creation.cancelled())
            status = getString(R.string.torrent_creation_cancelled);
        else if (creation.success())
            status = creation.torrentId() > 0
                    ? getString(R.string.torrent_creation_success_id, creation.torrentId())
                    : getString(R.string.torrent_creation_success);
        else
            status = getString(R.string.torrent_creation_finished);
        var message = new StringBuilder(status);
        if (creation.pending() || creation.totalBytes() > 0 || creation.totalFiles() > 0
                || creation.bytesDone() > 0 || creation.filesDone() > 0)
            message.append('\n').append(getString(R.string.torrent_creation_progress_detail,
                    UiFormat.bytes(requireContext(), creation.bytesDone()),
                    UiFormat.bytes(requireContext(), creation.totalBytes()),
                    UiFormat.count(requireContext(), creation.filesDone()),
                    UiFormat.count(requireContext(), creation.totalFiles())));
        String detail =
                DisplayText.sanitize(creation.message(), TorrentControl.CREATION_MESSAGE_LIMIT);
        if (!detail.isEmpty()) {
            String shown;
            if (creation.cancelled() || "creation cancelled".equals(detail)
                    || "creation cancelled by shutdown".equals(detail))
                shown = getString(R.string.torrent_creation_cancelled);
            else if ("hashing source files".equals(detail))
                shown = getString(R.string.torrent_creation_pending);
            else if ("torrent created; metainfo persistence queued".equals(detail))
                shown = getString(R.string.torrent_creation_persisted);
            else
                shown = UiText.diagnostic(requireContext(), detail);
            if (!shown.equals(status))
                message.append('\n').append(shown);
        }
        var owner = dialogBuilder();
        if (!owner.ready())
            return;
        var builder = owner.setTitle(R.string.torrent_creation_status)
                              .setPositiveButton(android.R.string.ok, null);
        if (creation.pending()) {
            var column = UiFactory.scrollingColumn(requireContext());
            column.content().addView(UiFactory.loadingRow(requireContext(), status));
            if (message.length() > status.length()) {
                String detailText = message.substring(status.length());
                if (detailText.startsWith("\n"))
                    detailText = detailText.substring(1);
                if (!detailText.isEmpty())
                    column.content().addView(
                            UiFactory.supportingText(requireContext(), detailText));
            }
            builder.setView(column.scroll());
        } else {
            builder.setMessage(message);
        }
        builder.show();
    }

    private void priorities(String id, Map<String, String> fields, TorrentControl.Page page,
            OwnedDialogBuilder owner) {
        if (fileRevision != page.revision()) {
            markedFiles.clear();
            fileRevision = page.revision();
        }
        java.util.List<String> files = new java.util.ArrayList<>();
        for (int i = 0; i < page.count(); ++i) {
            String prefix = "file." + i + ".";
            String marker = markedFiles.contains(page.offset() + i)
                    ? getString(R.string.torrent_file_marked) + " · "
                    : "";
            files.add(marker + "[" + (page.offset() + i) + "] " + fields.get(prefix + "name")
                    + " · " + priorityName(fields.get(prefix + "priority")) + "\n"
                    + getString(R.string.torrent_file_progress,
                            UiText.counter(requireContext(),
                                    fields.getOrDefault(prefix + "completed", "0")),
                            UiText.counter(requireContext(),
                                    fields.getOrDefault(prefix + "length", "0"))));
        }
        if (!markedFiles.isEmpty())
            files.add(getString(R.string.torrent_files_apply, markedFiles.size()));
        owner.setTitle(getString(R.string.torrent_priorities) + " · " + pageTitle(page))
                .setItems(files.toArray(new String[0]),
                        (dialog, index) -> {
                            if (index == page.count()) {
                                priorityBatch(
                                        id, page, new java.util.TreeSet<>(markedFiles), false);
                                return;
                            }
                            int absolute = page.offset() + index;
                            String[] options = {getString(R.string.torrent_priority_skip),
                                    getString(R.string.torrent_priority_normal),
                                    getString(R.string.torrent_priority_high),
                                    getString(markedFiles.contains(absolute)
                                                    ? R.string.torrent_file_unmark
                                                    : R.string.torrent_file_mark),
                                    getString(R.string.torrent_file_folder)};
                            dialogBuilder()
                                    .setTitle(files.get(index))
                                    .setItems(options,
                                            (choice, action) -> {
                                                if (action < 3) {
                                                    request(page.setPriority(
                                                                    tunnel, id, index, action),
                                                            result -> refresh());
                                                } else if (action == 3) {
                                                    if (!markedFiles.remove(absolute)) {
                                                        if (markedFiles.size() >= 128) {
                                                            status.setText(
                                                                    R.string.torrent_file_limit);
                                                            return;
                                                        }
                                                        markedFiles.add(absolute);
                                                    }
                                                    detailPage(id, fields.get("detail.hash"),
                                                            TorrentControl.Section.FILES,
                                                            page.offset(), page.revision());
                                                } else {
                                                    priorityBatch(id, page,
                                                            java.util.Collections.singleton(
                                                                    absolute),
                                                            true);
                                                }
                                            })
                                    .setNegativeButton(R.string.action_cancel, null)
                                    .show();
                        })
                .setNegativeButton(R.string.action_cancel, null)
                .show();
    }

    private void priorityBatch(
            String id, TorrentControl.Page page, java.util.Set<Integer> indices, boolean folder) {
        String[] options = {getString(R.string.torrent_priority_skip),
                getString(R.string.torrent_priority_normal),
                getString(R.string.torrent_priority_high)};
        String summary = folder ? getString(R.string.torrent_file_folder) + " " + indices
                                : getString(R.string.torrent_files_apply, indices.size());
        dialogBuilder()
                .setTitle(summary)
                .setItems(options,
                        (choice, priority) -> {
                            String command = page.priorities(tunnel, id, indices, priority, folder);
                            dialogBuilder()
                                    .setTitle(summary)
                                    .setMessage(options[priority] + "\n" + indices)
                                    .setPositiveButton(android.R.string.ok,
                                            (confirm, action)
                                                    -> request(command,
                                                            result -> {
                                                                markedFiles.clear();
                                                                refresh();
                                                            }))
                                    .setNegativeButton(R.string.action_cancel, null)
                                    .show();
                        })
                .setNegativeButton(R.string.action_cancel, null)
                .show();
    }

    private String priorityName(String priority) {
        return getString("0".equals(priority)  ? R.string.torrent_priority_skip
                        : "2".equals(priority) ? R.string.torrent_priority_high
                                                 : R.string.torrent_priority_normal);
    }

    private boolean changingConfigurations() {
        return getActivity() != null && getActivity().isChangingConfigurations();
    }

    private void rememberCommentTarget(String id, String hash) {
        commentTargetTunnel = tunnel;
        commentTargetId = id == null ? "" : id;
        commentTargetName = currentTunnelName;
        commentTargetHash = hash == null ? "" : hash;
    }

    private boolean commentTargetMatches(int tunnel, String id, String hash) {
        return commentTargetTunnel == tunnel && commentTargetId.equals(id)
                && (commentTargetHash.isEmpty() || hash == null || hash.isEmpty()
                        || commentTargetHash.equalsIgnoreCase(hash));
    }

    private int commentStartOffset(int tunnel, String id, String hash) {
        if (!commentTargetMatches(tunnel, id, hash))
            return 0;
        return Math.max(0, Math.min(commentPageOffset, MAX_COMMENT_OFFSET));
    }

    private void clearCommentDraft() {
        commentDraftOpen = false;
        commentDraftOwner = "";
        commentDraftText = "";
        commentDraftRating = 0;
    }

    private void clearCommentState() {
        commentTargetTunnel = -1;
        commentTargetId = "";
        commentTargetName = "";
        commentTargetHash = "";
        commentPageOffset = 0;
        commentDialogOpen = false;
        commentPending = false;
        restoreCommentUi = false;
        clearCommentDraft();
        if (model != null)
            model.clearCommentUi();
    }

    private void maybeRestoreCommentUi() {
        if (!restoreCommentUi || status == null || !isAdded() || busy)
            return;
        if (commentTargetTunnel != tunnel || commentTargetId.isEmpty()
                || (!commentTargetName.isEmpty() && !commentTargetName.equals(currentTunnelName))) {
            restoreCommentUi = false;
            clearCommentState();
            return;
        }
        restoreCommentUi = false;
        if (commentDraftOpen) {
            addComment(commentTargetId, commentTargetHash);
            return;
        }
        if (commentDialogOpen || commentPending) {
            String id = commentTargetId;
            int offset = commentPending
                    ? 0
                    : Math.max(0, Math.min(commentPageOffset, MAX_COMMENT_OFFSET));
            if (commentPending) {
                commentPageOffset = 0;
                status.setText(R.string.torrent_loading);
            }
            try {
                request(TorrentControl.commentPage(tunnel, id, offset, TorrentControl.COMMENT_PAGE),
                        fields -> comments(id, fields));
            } catch (IllegalArgumentException error) {
                status.setText(getString(R.string.torrent_error, errorText(error)));
            }
        }
    }

    private void openCommentPage(OwnedDialogBuilder owner,
            androidx.appcompat.app.AlertDialog current, String id, String hash, int offset) {
        if (!owner.ready())
            return;
        int target = Math.max(0, Math.min(offset, MAX_COMMENT_OFFSET));
        try {
            String command =
                    TorrentControl.commentPage(tunnel, id, target, TorrentControl.COMMENT_PAGE);
            if (current != null)
                current.dismiss();
            rememberCommentTarget(id, hash);
            commentDialogOpen = true;
            commentPending = false;
            commentPageOffset = target;
            status.setText(R.string.torrent_loading);
            request(command, fields -> comments(id, fields));
        } catch (IllegalArgumentException error) {
            status.setText(getString(R.string.torrent_error, errorText(error)));
        }
    }

    private static void watchCommentDraft(
            TextInputEditText field, boolean owner, TorrentsFragment fragment) {
        field.addTextChangedListener(new android.text.TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {
                // Not needed.
            }

            @Override
            public void onTextChanged(CharSequence text, int start, int before, int count) {
                // Not needed.
            }

            @Override
            public void afterTextChanged(android.text.Editable text) {
                String value = text == null ? "" : text.toString();
                if (owner)
                    fragment.commentDraftOwner = DisplayText.bound(value, MAX_COMMENT_OWNER);
                else
                    fragment.commentDraftText = DisplayText.bound(value, MAX_COMMENT_TEXT);
            }
        });
    }

    /*
     * Comment page size the daemon emits per TORRENT-DETAIL response.
     * The daemon retains up to 256 records (64 hidden) and the dialog
     * pages explicitly instead of expecting one unbounded reply.
     */
    private void comments(String id, Map<String, String> fields) {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        String rawHash = fields.getOrDefault("detail.hash", "");
        String hash = rawHash.matches("[0-9a-fA-F]{40}") ? rawHash : "";
        boolean enabled = "1".equals(fields.get("comments.enabled"))
                || "true".equals(fields.get("comments.enabled"));
        boolean privateTorrent = "1".equals(fields.get("detail.private"));
        String mask = fields.getOrDefault("comments.view", "3");
        boolean textVisible = !privateTorrent && ("1".equals(mask) || "3".equals(mask));
        boolean ratingsVisible = !privateTorrent && ("2".equals(mask) || "3".equals(mask));
        int offset = number(fields, "comments.offset", MAX_COMMENT_OFFSET);
        int count = number(fields, "comments.count", TorrentControl.COMMENT_PAGE);
        int total = number(fields, "comments.total", MAX_COMMENT_TOTAL);
        int hiddenCount = number(fields, "comments.hidden", MAX_COMMENT_TOTAL);
        int localCount = number(fields, "comments.local", MAX_COMMENT_TOTAL);
        boolean truncated = "1".equals(fields.get("comments.truncated"))
                || "true".equals(fields.get("comments.truncated"));
        UiText.CommentPage commentPage = UiText.commentPage(offset, count, total, truncated);
        if (commentPage.needsCorrection()) {
            int corrected = commentPage.correctionOffset();
            rememberCommentTarget(id, hash);
            commentDialogOpen = true;
            commentPending = false;
            commentPageOffset = corrected;
            status.setText(R.string.torrent_loading);
            try {
                request(TorrentControl.commentPage(
                                tunnel, id, corrected, TorrentControl.COMMENT_PAGE),
                        refreshed -> comments(id, refreshed));
            } catch (IllegalArgumentException error) {
                status.setText(getString(R.string.torrent_error, errorText(error)));
            }
            return;
        }
        rememberCommentTarget(id, hash);
        commentDialogOpen = true;
        commentPending = false;
        commentPageOffset = commentPage.offset();
        ScrollView scroll = new ScrollView(requireContext());
        LinearLayout content = new LinearLayout(requireContext());
        content.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(content);
        content.addView(UiFactory.supportingText(
                requireContext(), getString(R.string.torrent_comments_privacy)));
        if (ratingsVisible) {
            String average = DisplayText.sanitize(fields.getOrDefault("comments.average", "0"), 16);
            String ratings =
                    DisplayText.sanitize(fields.getOrDefault("comments.ratingCount", "0"), 16);
            content.addView(UiFactory.body(requireContext(),
                    textVisible
                            ? getString(R.string.torrent_comments_summary,
                                      Integer.toString(commentPage.total()), average, ratings)
                            : getString(R.string.torrent_ratings_summary, average, ratings)));
        }
        if (textVisible)
            content.addView(UiFactory.supportingText(requireContext(),
                    getString(R.string.torrent_comments_page,
                            Integer.toString(commentPage.count() == 0 ? 0
                                                                      : commentPage.offset() + 1),
                            Integer.toString(commentPage.offset() + commentPage.count()),
                            Integer.toString(commentPage.total()),
                            Integer.toString(hiddenCount), Integer.toString(localCount))));
        if (privateTorrent)
            content.addView(UiFactory.supportingText(
                    requireContext(), getString(R.string.torrent_comments_private)));
        String failure = fields.getOrDefault("comments.persistenceError", "");
        if (!failure.isEmpty()) {
            content.addView(UiFactory.errorText(requireContext(),
                    getString(R.string.torrent_error,
                            UiText.diagnostic(requireContext(), failure))));
        }
        var dialog = dialogOwner.setTitle(R.string.torrent_comments)
                             .setView(scroll)
                             .setNegativeButton(android.R.string.ok, null)
                             .create();
        dialogOwner.onDismiss(() -> {
            if (changingConfigurations())
                return;
            if (commentTargetTunnel == tunnel && commentTargetId.equals(id))
                commentDialogOpen = false;
        });
        if (!privateTorrent) {
            if (fields.containsKey("comments.view") && mask.matches("[0-3]")) {
                content.addView(UiFactory.supportingText(
                        requireContext(), getString(R.string.torrent_view_scope)));
                var texts =
                        new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
                texts.setText(R.string.torrent_view_text);
                texts.setChecked(textVisible);
                content.addView(texts);
                var ratings =
                        new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
                ratings.setText(R.string.torrent_view_ratings);
                ratings.setChecked(ratingsVisible);
                content.addView(ratings);
                button(content, R.string.torrent_view_apply, ignored -> {
                    if (!dialogOwner.ready())
                        return;
                    try {
                        String command = TorrentControl.TransferPolicy.read(fields).commentView(
                                tunnel, id, texts.isChecked(), ratings.isChecked());
                        dialog.dismiss();
                        rememberCommentTarget(id, hash);
                        commentDialogOpen = true;
                        commentPageOffset = 0;
                        request(command,
                                result
                                -> request(TorrentControl.commentPage(
                                                   tunnel, id, 0, TorrentControl.COMMENT_PAGE),
                                        page -> comments(id, page)));
                    } catch (IllegalArgumentException error) {
                        status.setText(getString(R.string.torrent_error, errorText(error)));
                    }
                });
            }
            button(content,
                    enabled ? R.string.torrent_comments_disable : R.string.torrent_comments_enable,
                    ignored -> {
                        // A dropped moderation request would leave the
                        // dialog showing a state the engine does not
                        // have.
                        if (!dialogOwner.ready())
                            return;
                        if (enabled) {
                            dialog.dismiss();
                            request("TORRENT-COMMENTS " + tunnel + " " + id + " OFF",
                                    result -> refresh());
                        } else {
                            dialogBuilder()
                                    .setMessage(R.string.torrent_comments_privacy)
                                    .setNegativeButton(R.string.action_cancel, null)
                                    .setPositiveButton(R.string.torrent_comments_enable,
                                            (confirmation, button) -> {
                                                if (!dialogOwner.ready())
                                                    return;
                                                dialog.dismiss();
                                                request("TORRENT-COMMENTS " + tunnel + " " + id
                                                                + " ON",
                                                        result -> refresh());
                                            })
                                    .show();
                        }
                    });
        }
        if (enabled && !privateTorrent)
            button(content, R.string.torrent_comment_add, ignored -> {
                if (!dialogOwner.ready())
                    return;
                dialog.dismiss();
                addComment(id, hash);
            });
        int shown = textVisible ? commentPage.count() : 0;
        for (int i = 0; i < shown; ++i) {
            String prefix = "comment." + i + ".";
            boolean hidden = "1".equals(fields.get(prefix + "hidden"))
                    || "true".equals(fields.get(prefix + "hidden"));
            boolean local = "1".equals(fields.get(prefix + "local"))
                    || "true".equals(fields.get(prefix + "local"));
            String localId = fields.getOrDefault(prefix + "id", "");
            try {
                if (!localId.matches("[1-9][0-9]{0,18}") || Long.parseLong(localId) <= 0)
                    throw new IllegalArgumentException("Invalid comment ID");
            } catch (NumberFormatException error) {
                throw new IllegalArgumentException("Invalid comment ID");
            }
            MaterialButton entry = UiFactory.button(requireContext());
            String owner = DisplayText.sanitize(
                    fields.getOrDefault(prefix + "owner", ""), MAX_COMMENT_OWNER);
            String rating = fields.getOrDefault(prefix + "rating", "0");
            StringBuilder label = new StringBuilder();
            if (hidden)
                label.append(getString(R.string.torrent_comment_hidden)).append(" \u00b7 ");
            if (local)
                label.append(getString(R.string.torrent_comment_local)).append(" \u00b7 ");
            label.append(owner.isEmpty() ? getString(R.string.torrent_comment_anonymous) : owner);
            if (ratingsVisible)
                label.append(" \u00b7 ")
                        .append(rating.matches("[1-5]")
                                        ? rating + "/5"
                                        : getString(R.string.torrent_comment_no_rating));
            String when = commentAge(fields.getOrDefault(prefix + "time", "0"));
            if (!when.isEmpty())
                label.append(" \u00b7 ").append(when);
            // Text mode retains hidden previews for moderation. The
            // sanitizer is display-only; the wire values stay unchanged.
            label.append("\n").append(DisplayText.sanitize(
                    fields.getOrDefault(prefix + "text", ""), MAX_COMMENT_TEXT));
            entry.setText(label.toString());
            final boolean unhide = hidden;
            entry.setOnClickListener(ignored -> {
                if (!dialogOwner.ready())
                    return;
                dialogBuilder()
                        .setMessage(unhide ? R.string.torrent_comment_unhide_confirm
                                           : R.string.torrent_comment_hide_confirm)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(unhide ? R.string.torrent_comment_unhide
                                                  : R.string.torrent_comment_hide,
                                (confirmation, button) -> {
                                    if (!dialogOwner.ready())
                                        return;
                                    try {
                                        String command = TorrentControl.commentId(
                                                tunnel, id, localId, !unhide);
                                        dialog.dismiss();
                                        rememberCommentTarget(id, hash);
                                        commentDialogOpen = true;
                                        commentPageOffset = commentPage.offset();
                                        // Keep the operator on the
                                        // same page after a
                                        // moderation decision.
                                        request(command,
                                                result
                                                -> request(TorrentControl.commentPage(tunnel, id,
                                                                   commentPage.offset(),
                                                                   TorrentControl.COMMENT_PAGE),
                                                        refreshed -> comments(id, refreshed)));
                                    } catch (IllegalArgumentException error) {
                                        status.setText(getString(
                                                R.string.torrent_error, errorText(error)));
                                    }
                                })
                        .show();
            });
            content.addView(entry);
            if (ratingsVisible && enabled && !privateTorrent && local && !hidden)
                button(content, R.string.torrent_edit_rating, ignored -> {
                    if (!dialogOwner.ready())
                        return;
                    dialogBuilder()
                            .setTitle(R.string.torrent_edit_rating)
                            .setItems(new String[] {getString(R.string.torrent_comment_no_rating),
                                              "1", "2", "3", "4", "5"},
                                    (selection, choice) -> {
                                        if (!dialogOwner.ready())
                                            return;
                                        try {
                                            String command =
                                                    TorrentControl.TransferPolicy.read(fields).rate(
                                                            tunnel, id, localId, choice);
                                            dialog.dismiss();
                                            rememberCommentTarget(id, hash);
                                            commentDialogOpen = true;
                                            commentPageOffset = commentPage.offset();
                                            request(command,
                                                    result
                                                    -> request(TorrentControl.commentPage(tunnel,
                                                                       id, commentPage.offset(),
                                                                       TorrentControl.COMMENT_PAGE),
                                                            refreshed -> comments(id, refreshed)));
                                        } catch (IllegalArgumentException error) {
                                            status.setText(getString(
                                                    R.string.torrent_error, errorText(error)));
                                        }
                                    })
                            .setNegativeButton(R.string.action_cancel, null)
                            .show();
                });
        }
        if (textVisible && shown == 0) {
            content.addView(UiFactory.emptyState(requireContext(),
                    getString(R.string.torrent_comments_empty_page)));
        }
        if (commentPage.hasNewer()) {
            int target = commentPage.newerOffset();
            button(content, R.string.torrent_previous_page,
                    ignored -> openCommentPage(dialogOwner, dialog, id, hash, target));
        }
        if (commentPage.hasOlder()) {
            int target = commentPage.olderOffset();
            button(content, R.string.torrent_comments_more,
                    ignored -> openCommentPage(dialogOwner, dialog, id, hash, target));
        }
        showDialog(dialogOwner, dialog);
    }

    /* Bounded, localized age for a comment epoch-seconds field. */
    private String commentAge(String seconds) {
        try {
            long epoch = Long.parseLong(seconds);
            // Reject non-positive and implausible times: a hostile or
            // broken peer-supplied record must not overflow the
            // millisecond value or render as a date decades away.
            if (epoch <= 0 || epoch > 4102444800L)
                return "";
            return android.text.format.DateUtils
                    .getRelativeTimeSpanString(epoch * 1000L, System.currentTimeMillis(),
                            android.text.format.DateUtils.MINUTE_IN_MILLIS)
                    .toString();
        } catch (NumberFormatException error) {
            return "";
        }
    }

    private void addComment(String id, String hash) {
        var dialogOwner = dialogBuilder();
        if (!dialogOwner.ready())
            return;
        boolean restore = commentDraftOpen && commentTargetTunnel == tunnel
                && commentTargetId.equals(id)
                && (commentTargetHash.isEmpty() || hash.isEmpty()
                        || commentTargetHash.equalsIgnoreCase(hash));
        String initialOwner =
                restore ? DisplayText.bound(commentDraftOwner, MAX_COMMENT_OWNER) : "";
        String initialText = restore ? DisplayText.bound(commentDraftText, MAX_COMMENT_TEXT) : "";
        int initialRating = restore ? Math.max(0, Math.min(commentDraftRating, 5)) : 0;
        LinearLayout form = new LinearLayout(requireContext());
        form.setOrientation(LinearLayout.VERTICAL);
        form.addView(UiFactory.supportingText(
                requireContext(), getString(R.string.torrent_comments_privacy)));
        var ownerField =
                UiFactory.field(requireContext(), R.string.torrent_comment_owner, MAX_COMMENT_OWNER,
                        false);
        TextInputEditText owner = ownerField.input();
        owner.setText(initialOwner);
        watchCommentDraft(owner, true, this);
        form.addView(ownerField.layout());
        var textField = UiFactory.field(
                requireContext(), R.string.torrent_comment_text, MAX_COMMENT_TEXT, false);
        TextInputEditText text = textField.input();
        text.setText(initialText);
        watchCommentDraft(text, false, this);
        form.addView(textField.layout());
        final int[] rating = {initialRating};
        String[] options =
                UiText.commentRatingOptions(getString(R.string.torrent_comment_no_rating));
        MaterialButton chooseRating = UiFactory.button(requireContext());
        chooseRating.setText(options[initialRating]);
        chooseRating.setOnClickListener(ignored -> {
            if (!dialogOwner.ready())
                return;
            dialogBuilder()
                    .setTitle(R.string.torrent_comment_rating)
                    .setSingleChoiceItems(options, rating[0],
                            (choice, value) -> {
                                if (!dialogOwner.ready())
                                    return;
                                rating[0] = value;
                                commentDraftRating = value;
                                chooseRating.setText(options[value]);
                                choice.dismiss();
                            })
                    .show();
        });
        form.addView(chooseRating);
        rememberCommentTarget(id, hash);
        commentDialogOpen = false;
        commentDraftOpen = true;
        commentDraftOwner = initialOwner;
        commentDraftText = initialText;
        commentDraftRating = initialRating;
        var dialog = dialogOwner.setTitle(R.string.torrent_comment_add)
                             .setView(form)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(R.string.torrent_comment_publish, null)
                             .create();
        dialogOwner.onDismiss(() -> {
            if (changingConfigurations())
                return;
            if (commentTargetTunnel == tunnel && commentTargetId.equals(id))
                clearCommentDraft();
        });
        dialog.setOnShowListener(ignored
                -> dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                        .setOnClickListener(view -> {
                            if (!dialogOwner.ready())
                                return;
                            try {
                                String command = TorrentControl.comment(tunnel, id, rating[0],
                                        String.valueOf(owner.getText()).trim(),
                                        String.valueOf(text.getText()).trim());
                                // Keep the form open with a visible
                                // reason instead of discarding the
                                // composed comment.
                                if (!ready())
                                    return;
                                commentPending = true;
                                commentDialogOpen = true;
                                commentPageOffset = 0;
                                dialog.dismiss();
                                request(command,
                                        result
                                        -> request(TorrentControl.commentPage(tunnel, id, 0,
                                                           TorrentControl.COMMENT_PAGE),
                                                refreshed -> {
                                                    commentPending = false;
                                                    comments(id, refreshed);
                                                }));
                            } catch (IllegalArgumentException error) {
                                UiFactory.setFieldError(textField, errorText(error));
                            }
                        }));
        showDialog(dialogOwner, dialog);
    }

    /*
     * The decoder maps wire failures to resource IDs. Only local
     * validation messages use the English text fallback.
     *
     * <p>User names and data never enter this mapper.</p>
     */
    private String errorText(IllegalArgumentException error) {
        if (error instanceof TorrentControl.UserMessageException typed) {
            return getString(typed.messageRes());
        }
        return UiText.diagnostic(requireContext(), error.getMessage());
    }

    private String safeTunnelName(String value) {
        if (value == null || value.isEmpty() || value.length() > 1024)
            return "";
        for (int i = 0; i < value.length(); ++i)
            if (Character.isISOControl(value.charAt(i)))
                return "";
        return value;
    }

}
