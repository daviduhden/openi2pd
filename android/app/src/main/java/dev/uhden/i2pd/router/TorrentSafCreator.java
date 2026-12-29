/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentSafCreator.
 *
 * Bounded SAF enumeration and incremental hashing. Provider work runs
 * in the storage broker under a bounded creation job; native C++ owns
 * metadata serialization. Source documents are never converted into
 * paths.
 */
package dev.uhden.i2pd.router;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.function.LongConsumer;

/**
 * Builds v1 metainfo from provider streams without converting a content
 * URI into a filesystem path. The caller owns the worker, cancellation
 * signal and authority gate; cursors, descriptors and streams opened
 * here are closed before return.
 *
 * <p><b>Execution.</b> This performs blocking provider I/O and hashing,
 * so it runs only inside the storage broker creation job, never on the
 * router process SAF worker or main thread. Progress is reported to the
 * caller's consumer on that same thread and is throttled to roughly
 * four updates per second; it is a hint, not a completion signal.</p>
 *
 * <p><b>Bounds.</b> At most {@value #MAX_FILES} files, {@value
 * #MAX_BYTES} total source bytes, 32 tracker URLs in contiguous tier
 * rows, 32 public BEP 19 web-seed URLs, 32 directory levels, 20000
 * visited directory ids, 5 MiB of accumulated piece hashes, a
 * 16 KiB..64 MiB power-of-two piece size, 255-byte UTF-8 path components
 * and optional 1024-byte/255-byte UTF-8 metadata. Paths and provider
 * authority text are separately bounded by {@link
 * TorrentSafCreationBudget} before application retention. A source
 * whose provider-reported length disagrees with the bytes actually read
 * fails the whole creation, so metainfo never describes content that is
 * no longer there.</p>
 *
 * <p><b>Ownership.</b> The result is serialized metadata only. It is
 * not a persisted grant: seeding the created torrent still needs a
 * selected tree or document authority, and the caller must persist that
 * separately. The broker process is containment, not an independent
 * Android permission boundary.</p>
 */
final class TorrentSafCreator {
    private record Source(Uri uri, String path, long length) {}
    private static final int MAX_FILES = 10000;
    static final int MIN_PIECE_LENGTH = TorrentControl.MIN_CREATE_PIECE_BYTES;
    static final int MAX_PIECE_LENGTH = TorrentControl.MAX_CREATE_PIECE_BYTES;
    static final long MAX_BYTES = 64L * 1024 * 1024 * 1024;

    @FunctionalInterface
    interface ProviderCall<T> {
        T call() throws Exception;
    }

    /*
     * One provider-boundary gate. The broker implementation checks job
     * authority, deadline and the URI grant, then serializes the call
     * with its provider lock. Direct callers use DIRECT only for
     * framework-free tests.
     */
    interface ProviderGate {
        <T> T call(ProviderCall<T> call) throws Exception;
    }

    static final ProviderGate DIRECT = new ProviderGate() {
        @Override
        public <T> T call(ProviderCall<T> call) throws Exception {
            return call.call();
        }
    };

    private TorrentSafCreator() {
    }

    static boolean validPieceLength(int pieceLength) {
        return pieceLength >= MIN_PIECE_LENGTH && pieceLength <= MAX_PIECE_LENGTH
                && (pieceLength & (pieceLength - 1)) == 0;
    }

    /*
     * Creation requires a regular, seekable provider descriptor; pipes,
     * sockets and sequential streams fail closed without staging.
     */
    static StructStat requireRegularSeekable(ParcelFileDescriptor opened)
            throws IOException, android.system.ErrnoException {
        if (opened == null)
            throw new IOException("Source unavailable");
        StructStat stat = Os.fstat(opened.getFileDescriptor());
        if (!OsConstants.S_ISREG(stat.st_mode))
            throw new IOException("Source unavailable");
        Os.lseek(opened.getFileDescriptor(), 0, OsConstants.SEEK_SET);
        return stat;
    }

    /*
     * Revalidate all bounded creation options before admission or
     * provider work. Diagnostics stay generic and never echo URLs.
     */
    static void validateCreation(int pieceLength, List<List<String>> trackerTiers,
            boolean privateTorrent, String comment, String createdBy, String[] webSeeds)
            throws IOException {
        if (!validPieceLength(pieceLength) || trackerTiers == null || webSeeds == null)
            throw new IOException("Invalid creation options");
        try {
            TorrentControl.validateTrackerTiers(
                    trackerTiers, privateTorrent, TorrentControl.MAX_SAF_TRACKERS);
            TorrentControl.metadataBytes(comment, TorrentControl.MAX_CREATE_COMMENT_BYTES,
                    R.string.torrent_create_comment_invalid);
            TorrentControl.metadataBytes(createdBy, TorrentControl.MAX_CREATE_CREATED_BY_BYTES,
                    R.string.torrent_create_created_by_invalid);
            TorrentControl.validateCreationWebSeeds(
                    java.util.Arrays.asList(webSeeds), privateTorrent);
        } catch (IllegalArgumentException invalid) {
            throw new IOException("Invalid creation options");
        }
    }

    /**
     * Legacy flat-tracker entry point. Every tracker keeps the old
     * one-tracker-per-tier meaning used by v1/v2 SAF arguments.
     */
    static byte[] create(ContentResolver resolver, Uri uri, boolean tree, CancellationSignal cancel,
            LongConsumer progress, int pieceLength, String[] trackers, boolean privateTorrent,
            String comment, String createdBy, String[] webSeeds) throws Exception {
        List<List<String>> tiers;
        try {
            if (trackers == null)
                throw new IllegalArgumentException("Invalid creation trackers");
            tiers = TorrentControl.legacyTrackerTiers(trackers);
        } catch (IllegalArgumentException invalid) {
            throw new IOException("Invalid creation options");
        }
        return create(resolver, uri, tree, cancel, progress, pieceLength, tiers, privateTorrent,
                comment, createdBy, webSeeds, DIRECT);
    }

    /**
     * Enumerate a document or tree in stable path order and hash the
     * byte stream across file boundaries. Provider-reported lengths,
     * when present, are checked against bytes actually read before
     * metainfo is encoded.
     *
     * <p><b>Authority.</b> The gate must check the owning creation job
     * and URI grant before every provider call. Cancellation is observed
     * at the next read boundary; the descriptor is never closed from the
     * signal callback, because that listener runs on the cancelling
     * thread while this thread may be inside {@code read()}.</p>
     *
     * @param resolver broker resolver with a read grant for {@code uri}
     * @param uri selected content document or tree
     * @param tree whether {@code uri} identifies a document tree
     * @param cancel signal checked during enumeration and reading
     * @param progress receives cumulative source bytes on the calling
     *                 thread
     * @param pieceLength v1 piece size, a power of two from 16 KiB to 64
     *                    MiB
     * @param trackerTiers contiguous tracker tiers, at most 32 URLs
     * @param privateTorrent whether to mark the metainfo private
     * @param comment optional UTF-8 comment text, at most 1024 bytes
     * @param createdBy optional UTF-8 created-by text, at most 255 bytes
     * @param webSeeds optional distinct BEP 19 I2P HTTP web-seed URLs,
     *                 rejected before provider work when malformed or
     *                 combined with a private torrent
     * @param gate broker authority and provider-serialization gate
     * @return serialized metainfo, not a persistent grant to seed the
     *                    sources
     * @throws Exception if provider access, validation, hashing or
     *                   encoding fails
     */
    static byte[] create(ContentResolver resolver, Uri uri, boolean tree, CancellationSignal cancel,
            LongConsumer progress, int pieceLength, List<List<String>> trackerTiers,
            boolean privateTorrent, String comment, String createdBy, String[] webSeeds,
            ProviderGate gate) throws Exception {
        if (resolver == null || uri == null || !"content".equals(uri.getScheme()) || cancel == null
                || gate == null)
            throw new IOException("Invalid source");
        TorrentSafCreationBudget.uri(uri.toString());
        validateCreation(pieceLength, trackerTiers, privateTorrent, comment, createdBy, webSeeds);
        byte[] commentBytes;
        byte[] createdBytes;
        try {
            commentBytes =
                    TorrentControl.metadataBytes(comment, TorrentControl.MAX_CREATE_COMMENT_BYTES,
                            R.string.torrent_create_comment_invalid);
            createdBytes = TorrentControl.metadataBytes(createdBy,
                    TorrentControl.MAX_CREATE_CREATED_BY_BYTES,
                    R.string.torrent_create_created_by_invalid);
        } catch (TorrentControl.UserMessageException invalid) {
            throw new IOException("Invalid creation metadata");
        }
        List<String> flatTrackers = TorrentControl.flattenTrackerTiers(trackerTiers);
        int[] tierIndexes = TorrentControl.trackerTierIndexes(trackerTiers);
        byte[][] trackerBytes = new byte[flatTrackers.size()][];
        for (int i = 0; i < trackerBytes.length; ++i)
            trackerBytes[i] = flatTrackers.get(i).getBytes(StandardCharsets.UTF_8);
        byte[][] webSeedBytes = new byte[webSeeds.length][];
        for (int i = 0; i < webSeedBytes.length; ++i)
            webSeedBytes[i] = webSeeds[i].getBytes(StandardCharsets.UTF_8);
        List<Source> files = new ArrayList<>();
        var budget = new TorrentSafCreationBudget();
        Uri root = tree ? DocumentsContract.buildDocumentUriUsingTree(
                                  uri, DocumentsContract.getTreeDocumentId(uri))
                        : uri;
        TorrentSafCreationBudget.uri(root.toString());
        String name;
        try (Cursor cursor = provider(gate, cancel,
                     ()
                             -> resolver.query(root,
                                     new String[] {DocumentsContract.Document.COLUMN_DISPLAY_NAME},
                                     null, null, null, cancel))) {
            if (cursor == null || !provider(gate, cancel, cursor::moveToFirst))
                throw new IOException("Source unavailable");
            name = safe(cursor.getString(0));
        }
        budget.document(tree ? DocumentsContract.getTreeDocumentId(uri) : "document", name);
        if (tree)
            enumerate(resolver, uri, DocumentsContract.getTreeDocumentId(uri), "", 0, files,
                    new HashSet<>(), cancel, budget, gate);
        else {
            budget.authority(root.toString());
            files.add(new Source(root, "", -1));
        }
        files.sort(Comparator.comparing(Source::path));
        if (files.isEmpty())
            throw new IOException("Empty source");
        MessageDigest digest = MessageDigest.getInstance("SHA-1");
        ByteArrayOutputStream hashes = new ByteArrayOutputStream();
        byte[] buffer = new byte[65536];
        byte[][] paths = new byte[files.size()][];
        long[] lengths = new long[files.size()];
        int remaining = pieceLength;
        long total = 0;
        long lastProgress = android.os.SystemClock.elapsedRealtime();
        for (int i = 0; i < files.size(); ++i) {
            Source source = files.get(i);
            paths[i] = source.path().getBytes(StandardCharsets.UTF_8);
            ParcelFileDescriptor opened = provider(
                    gate, cancel, () -> resolver.openFileDescriptor(source.uri(), "r", cancel));
            if (opened == null)
                throw new IOException("Source unavailable");
            try (var input = new ParcelFileDescriptor.AutoCloseInputStream(opened)) {
                requireRegularSeekable(opened);
                for (;;) {
                    cancel.throwIfCanceled();
                    final int want = Math.min(buffer.length, remaining);
                    int count = provider(gate, cancel, () -> input.read(buffer, 0, want));
                    if (count == -1)
                        break;
                    if (count <= 0 || count > want)
                        throw new IOException("Invalid provider read count");
                    if (total > MAX_BYTES - count)
                        throw new IOException("Source too large");
                    total += count;
                    lengths[i] += count;
                    digest.update(buffer, 0, count);
                    remaining -= count;
                    if (remaining == 0) {
                        TorrentSafCreationBudget.hashAppend(hashes.size());
                        hashes.write(digest.digest());
                        remaining = pieceLength;
                        long now = android.os.SystemClock.elapsedRealtime();
                        if (now - lastProgress >= 250) {
                            if (progress != null)
                                progress.accept(total);
                            lastProgress = now;
                        }
                    }
                }
            }
            if (source.length() >= 0 && lengths[i] != source.length())
                throw new IOException("Source changed while hashing");
        }
        if (remaining != pieceLength) {
            TorrentSafCreationBudget.hashAppend(hashes.size());
            hashes.write(digest.digest());
        }
        cancel.throwIfCanceled();
        // Recheck job authority, grant and deadline after the final read.
        provider(gate, cancel, () -> Boolean.TRUE);
        byte[] metadata = I2PD_JNI.buildTorrentMetadataTiered(name.getBytes(StandardCharsets.UTF_8),
                paths, lengths, pieceLength, hashes.toByteArray(), trackerBytes, privateTorrent,
                commentBytes, createdBytes, webSeedBytes, tierIndexes);
        if (metadata == null)
            throw new IOException("Metadata rejected");
        if (progress != null)
            progress.accept(total);
        return metadata;
    }

    private static void closeProviderResource(Object value) {
        if (value instanceof AutoCloseable closeable) {
            try {
                closeable.close();
            } catch (Exception ignored) {
            }
        }
    }

    private static <T> T provider(
            ProviderGate gate, CancellationSignal cancel, ProviderCall<T> call) throws Exception {
        cancel.throwIfCanceled();
        T value = gate.call(call);
        try {
            cancel.throwIfCanceled();
        } catch (RuntimeException | Error failure) {
            closeProviderResource(value);
            throw failure;
        }
        return value;
    }

    private static void enumerate(ContentResolver resolver, Uri tree, String id, String prefix,
            int depth, List<Source> files, HashSet<String> visited, CancellationSignal cancel,
            TorrentSafCreationBudget budget, ProviderGate gate) throws Exception {
        cancel.throwIfCanceled();
        if (depth > 32 || !visited.add(id) || visited.size() > 20000)
            throw new IOException("Directory limit exceeded");
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE};
        try (Cursor cursor = provider(gate, cancel,
                     () -> resolver.query(children, columns, null, null, null, cancel))) {
            if (cursor == null)
                throw new IOException("Directory unavailable");
            HashSet<String> names = new HashSet<>();
            while (provider(gate, cancel, cursor::moveToNext)) {
                cancel.throwIfCanceled();
                String name = safe(cursor.getString(1));
                String child = cursor.getString(0);
                String path = prefix + name;
                budget.document(child, path);
                if (!names.add(name))
                    throw new IOException("Duplicate source name");
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2)))
                    enumerate(resolver, tree, child, path + "/", depth + 1, files, visited, cancel,
                            budget, gate);
                else {
                    if (files.size() >= MAX_FILES)
                        throw new IOException("Too many files");
                    Uri document = DocumentsContract.buildDocumentUriUsingTree(tree, child);
                    budget.authority(document.toString());
                    files.add(
                            new Source(document, path, cursor.isNull(3) ? -1 : cursor.getLong(3)));
                }
            }
        }
    }

    private static String safe(String name) throws IOException {
        return TorrentSafCreationBudget.component(name);
    }
}
