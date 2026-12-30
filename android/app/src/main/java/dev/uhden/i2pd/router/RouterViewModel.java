/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterViewModel.
 *
 * {@link AndroidViewModel} that owns one {@link RouterRepository} and
 * exposes its LiveData, forwarding start/stop/reload/log, reseed,
 * runtime log-level and torrent commands. All public methods are
 * main-thread safe, first-launch auto-start consults persisted run
 * state, and {@code onCleared} releases the service binding.
 *
 */

package dev.uhden.i2pd.router;

import android.app.Application;

import androidx.lifecycle.AndroidViewModel;
import androidx.lifecycle.LiveData;
import androidx.lifecycle.MutableLiveData;

import java.util.List;

/**
 * Activity/Fragment-facing state holder.
 *
 * <p>All public methods are main-thread safe. The native calls happen
 * in {@link RouterService}'s worker; this class only observes LiveData
 * and sends binder/intent commands.</p>
 */
public class RouterViewModel extends AndroidViewModel {
    private final RouterRepository repository;
    /* Terminal control response paired with the selected tunnel. */
    public record TorrentImportResult(int tunnel, String response) {}
    private final MutableLiveData<TorrentImportResult> torrentImportResult =
            new MutableLiveData<>();
    private boolean importingTorrent;
    /*
     * Transient picker ownership survives configuration recreation in this
     * ViewModel only; process death drops it instead of leaving a fragment
     * waiting for a result the system will not redeliver.
     */
    record InboxPicker(int tunnel, String name, String id) {
        InboxPicker {
            name = name == null ? "" : name;
            id = id == null ? "" : id;
        }
    }
    record HostsPicker(boolean export, String ticket, int bytes) {}
    record CommentUi(int tunnel, String torrentId, String name, String hash, int offset,
            boolean dialogOpen, boolean draftOpen, boolean pending, String draftOwner,
            String draftText, int draftRating) {}
    private InboxPicker inboxPicker;
    private TorrentControl.PayloadTarget payloadPicker;
    private HostsPicker hostsPicker;
    private CommentUi commentUi;
    private TorrentIntent.Incoming incomingTorrent;

    /* One external torrent intent retained until the session is selected. */
    void queueIncomingTorrent(TorrentIntent.Incoming incoming) {
        if (incoming != null)
            incomingTorrent = incoming;
    }

    TorrentIntent.Incoming peekIncomingTorrent() {
        return incomingTorrent;
    }

    TorrentIntent.Incoming takeIncomingTorrent() {
        TorrentIntent.Incoming value = incomingTorrent;
        incomingTorrent = null;
        return value;
    }

    InboxPicker inboxPicker() {
        return inboxPicker;
    }

    void saveInboxPicker(int tunnel, String name, String id) {
        inboxPicker = new InboxPicker(tunnel, name, id);
    }

    void clearInboxPicker() {
        inboxPicker = null;
    }

    /* A rotation keeps the outstanding request. A process restart
     * cannot restore permission to submit it from saved UI state. */
    boolean beginPayloadPicker(TorrentControl.PayloadTarget target) {
        if (target == null || payloadPicker != null)
            return false;
        payloadPicker = target;
        return true;
    }

    TorrentControl.PayloadTarget takePayloadPicker() {
        var target = payloadPicker;
        payloadPicker = null;
        return target;
    }

    HostsPicker hostsPicker() {
        return hostsPicker;
    }

    void saveHostsPicker(boolean export, String ticket, int bytes) {
        hostsPicker = new HostsPicker(export, ticket == null ? "" : ticket, bytes);
    }

    void clearHostsPicker() {
        hostsPicker = null;
    }

    CommentUi commentUi() {
        return commentUi;
    }

    void saveCommentUi(CommentUi state) {
        commentUi = state;
    }

    void clearCommentUi() {
        commentUi = null;
    }

    public RouterViewModel(Application application) {
        super(application);
        repository = new RouterRepository(application);
        repository.bind();
    }

    public LiveData<RouterSnapshot> getSnapshot() {
        return repository.getSnapshot();
    }

    public LiveData<List<LogEntry>> getLogs() {
        return repository.getLogs();
    }

    public LiveData<Boolean> getServiceConnected() {
        return repository.getServiceConnected();
    }

    /*
     * Pause/resume service observation when the activity leaves the
     * foreground.
     */
    public void setUiVisible(boolean visible) {
        repository.setUiVisible(visible);
    }

    public void refresh() {
        repository.refresh();
    }

    /*
     * Ask the router process whether an existing run record should keep
     * the dashboard flow instead of first-run setup.
     */
    public void readSetupState(java.util.function.Consumer<String> callback) {
        repository.readSetupState(callback);
    }

    public void torrentCommand(String request, java.util.function.Consumer<String> callback) {
        repository.torrentCommand(request, callback);
    }

    public void readAddressBook(java.util.function.Consumer<String> callback) {
        repository.readAddressBook(callback);
    }

    /** Forward a bounded address decision or network request. */
    public void addressReview(String request, java.util.function.Consumer<String> callback) {
        repository.addressReview(request, callback);
    }

    public void readBlockedAddresses(java.util.function.Consumer<String> callback) {
        repository.readBlockedAddresses(callback);
    }

    public void blockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        repository.blockAddress(name, callback);
    }

    public void unblockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        repository.unblockAddress(name, callback);
    }

    public void removeAddress(String name, java.util.function.Consumer<Boolean> callback) {
        repository.removeAddress(name, callback);
    }

    public LiveData<TorrentImportResult> getTorrentImportResult() {
        return torrentImportResult;
    }

    public boolean isImportingTorrent() {
        return importingTorrent;
    }

    void torrentInbox(int tunnel, String selection, String action,
            java.util.function.Consumer<String> result) {
        repository.torrentInbox(tunnel, selection, action, result);
    }

    public void clearTorrentImportResult() {
        torrentImportResult.setValue(null);
    }

    /*
     * Start a bounded SAF import and publish its single result.
     *
     * <p>Main-thread only. A second import is ignored while one is
     * running, and the previous result is cleared so the UI cannot act
     * on a stale response. The repository posts the completion back on
     * the main thread.</p>
     */
    public void importTorrent(int tunnel, android.net.Uri document) {
        if (importingTorrent)
            return;
        importingTorrent = true;
        torrentImportResult.setValue(null);
        repository.importTorrent(tunnel, document, response -> {
            importingTorrent = false;
            torrentImportResult.setValue(new TorrentImportResult(tunnel, response));
        });
    }

    /*
     * Progress or terminal result for one SAF metainfo creation.
     * Running values report hashed bytes. The service keeps metainfo
     * and returns a session-bound ticket or a localized error.
     */
    public record SafCreation(
            boolean running, long bytes, RouterControlClient.ExportTicket metadata, String error) {}
    private final MutableLiveData<SafCreation> safCreation = new MutableLiveData<>();
    public LiveData<SafCreation> getSafCreation() {
        return safCreation;
    }
    /**
     * Hash a user-selected SAF source into metainfo on the service's
     * SAF lane.
     *
     * <p>Main-thread only. Progress is published as it is hashed and
     * exactly one terminal {@link SafCreation} follows; a null result
     * carries a localized error. The ticket references metadata and grants
     * no payload authority, and a second creation is ignored while one
     * runs.</p>
     */
    public void createSafTorrent(android.net.Uri source, boolean tree, int pieceLength,
            String[] trackers, boolean privateTorrent) {
        SafCreation old = safCreation.getValue();
        if (old != null && old.running())
            return;
        safCreation.setValue(new SafCreation(true, 0, null, null));
        repository.createSafTorrent(source, tree, pieceLength, trackers, privateTorrent,
                bytes
                -> safCreation.setValue(new SafCreation(true, bytes, null, null)),
                metadata
                -> safCreation.setValue(new SafCreation(false, 0, metadata,
                        metadata == null ? getApplication().getString(
                                                   R.string.torrent_creation_failed_unknown)
                                         : null)));
    }
    public void cancelSafCreation() {
        repository.cancelSafCreation();
    }
    public void exportTorrent(android.net.Uri target, java.util.function.Consumer<Boolean> result) {
        SafCreation state = safCreation.getValue();
        if (state == null || state.metadata() == null) {
            result.accept(false);
            return;
        }
        repository.exportTorrent(target, state.metadata(), result);
    }

    /*
     * Persist or release a SAF payload grant away from the UI thread.
     */
    public void selectPayloadTree(TorrentControl.PayloadTarget target, android.net.Uri tree,
            java.util.function.Consumer<Boolean> callback) {
        repository.selectPayloadTree(target, tree, callback);
    }

    /*
     * Release the payload grant for one torrent on the service's SAF
     * lane. The callback runs on the main thread and may arrive after
     * the calling view is gone, so callers must fence it with their own
     * generation.
     */
    public void detachPayload(
            String tunnel, String hash, java.util.function.Consumer<Boolean> callback) {
        repository.detachPayload(tunnel, hash, callback);
    }

    /*
     * Bounded payload-storage diagnostic for one torrent. It is read on
     * the service's SAF worker because it consults the live URI
     * permissions and may re-arm a bounded broker bind; the callback
     * runs on the main thread and must be fenced by the caller's view
     * generation.
     */
    public void readTorrentStorageStatus(
            String tunnel, String hash, java.util.function.Consumer<String> callback) {
        repository.readTorrentStorageStatus(tunnel, hash, callback);
    }

    public void startRouter() {
        repository.startRouter();
    }

    public void stopRouter() {
        repository.stopRouter();
    }

    public void restartRouter() {
        repository.restartRouter();
    }

    public void beginGracefulStop() {
        repository.beginGracefulStop();
    }

    public void cancelGracefulStop() {
        repository.cancelGracefulStop();
    }

    public void reloadTunnels() {
        repository.reloadTunnels();
    }

    /*
     * Import one user-selected local reseed bundle; only the content
     * URI is forwarded and the callback runs on the main thread.
     */
    public void importReseed(android.net.Uri source, java.util.function.Consumer<String> callback) {
        repository.importReseed(source, callback);
    }

    /* Export the local cache into a picked document after consent. */
    void exportReseed(android.net.Uri target, java.util.function.Consumer<String> callback) {
        repository.exportReseed(target, callback);
    }

    void importLease(android.net.Uri source, java.util.function.Consumer<String> callback) {
        repository.importLease(source, callback);
    }

    void leaseAccess(String ticket, java.util.function.Consumer<String> callback) {
        repository.leaseAccess(ticket, callback);
    }

    public void requestReseed(java.util.function.Consumer<String> callback) {
        repository.requestReseed(callback);
    }

    public void setTransit(boolean enabled, java.util.function.Consumer<String> callback) {
        repository.setTransit(enabled, callback);
    }

    public void setBandwidth(String bandwidthClass, java.util.function.Consumer<String> callback) {
        repository.setBandwidth(bandwidthClass, callback);
    }

    public void setShareRatio(int percent, java.util.function.Consumer<String> callback) {
        repository.setShareRatio(percent, callback);
    }

    /*
     * Bounded reseed phase/attempt/error record; empty when the router
     * is stopped.
     */
    public void readReseedStatus(java.util.function.Consumer<String> callback) {
        repository.readReseedStatus(callback);
    }

    public void readTunnelServices(java.util.function.Consumer<String> callback) {
        repository.readTunnelServices(callback);
    }

    void tunnelAdmin(String action, String argument, int revision,
            java.util.function.Consumer<String> callback) {
        repository.tunnelAdmin(action, argument, revision, callback);
    }

    public void tunnelCommand(
            String name, boolean start, java.util.function.Consumer<String> callback) {
        repository.tunnelCommand(name, start, callback);
    }

    public void addAddressChecked(String name, String destination, boolean replace,
            java.util.function.Consumer<String> callback) {
        repository.addAddressChecked(name, destination, replace, callback);
    }

    public void readSubscriptions(java.util.function.Consumer<String> callback) {
        repository.readSubscriptions(callback);
    }

    public void subscriptionCommand(
            String url, boolean add, java.util.function.Consumer<String> callback) {
        repository.subscriptionCommand(url, add, callback);
    }

    public void banCommand(String hash, boolean ban, java.util.function.Consumer<String> callback) {
        repository.banCommand(hash, ban, callback);
    }

    /*
     * Apply a runtime log level to the running logger; the file is
     * written separately.
     */
    public void applyRuntimeLogLevel(String level, java.util.function.Consumer<Boolean> callback) {
        repository.applyRuntimeLogLevel(level, callback);
    }

    public void clearLogs() {
        repository.clearLogs();
    }

    /*
     * First-launch policy: auto-start only before any run state has
     * been persisted. The Activity calls this only for a genuinely
     * fresh task (savedInstanceState == null), so rotation cannot
     * respawn a daemon and a router stopped explicitly (or with the
     * Quick Settings tile) stays stopped across task recreation and
     * process restarts.
     */
    public void startOnFirstLaunchIfNeeded() {
        repository.startOnFirstLaunchIfNeeded();
    }

    /* Optional; the UI may instead filter its adapter locally. */
    public void setLogFilterLevel(String level) {
        repository.setLogFilterLevel(level);
    }

    /*
     * Clear the service binding when the ViewModel is destroyed. The
     * daemon is not stopped here: the foreground service owns it, so a
     * rotated or finished Activity never changes router state.
     */
    @Override
    protected void onCleared() {
        repository.close();
    }
}
