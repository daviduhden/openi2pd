// See the LICENSE file at the top of the project tree for copyright and
// license details. openi2pd: bounded, app-private SAF payload and
// creation capabilities (protocol v5).
//
// Authorization model
// -------------------
// The broker runs in its own process (":torrent_storage") under the
// application UID. The UID is the hard boundary: a foreign UID is
// rejected with SecurityException. On top of that boundary every
// capability below is bound to the exact (uid, pid) that created it, so
// a different component of the same application cannot read, write,
// finish, delete, close, revoke, cancel or retire another component's
// root, handle, operation or token. A caller's pid (not only its uid)
// is recorded by openControl(), by every operation registration and by
// every created root/handle/token.
//
// Admission
// ---------
// One broker admits at most 8 concurrent operations, 4096 open handles,
// 128 tree roots and 8 prepared export tokens. A busy, duplicate,
// exhausted, expired or wrong-owner request returns its typed failure
// (0, false, null or a no-op); no method throws because of admission.
// Only a foreign UID raises SecurityException, which Binder marshals
// for the caller.
//
// Deadlines
// ---------
// The watchdog starts when an admitted operation acquires the provider
// lock. After 15 s it requests cancellation. After 30 s it retires
// the broker if that operation is still registered, invalidating all
// handles in that broker generation.
//
// No descriptor is ever exported: ParcelFileDescriptor stays
// broker-internal.
package dev.uhden.i2pd.router;
import dev.uhden.i2pd.router.ITorrentSafControl;

interface ITorrentSafStorage {
    const int API_VERSION = 5;

    // Returns the stable, CSPRNG-generated broker process identity.
    long handshake();

    // Returns API_VERSION so a client can refuse a broker from another
    // build. No bound applies; it never touches provider state.
    int apiVersion();

    // Registers a one-shot export capability for exactly one document.
    // uri: content URI with a persisted or temporary write grant, at
    // most 8192 characters. length: exact final metadata size, 1..8
    // MiB. operation: caller-unique token, 1..Long.MAX_VALUE. Bounds: 8
    // live tokens, 30 s lifetime each, one admission slot. Returns a
    // non-zero token bound to the caller, the URI and the document
    // identity observed now; 0 when the grant, identity, argument or
    // admission is invalid.
    long prepareExport(String uri, long length, long operation);

    // Consumes a prepared token exactly once and truncates only that
    // document. The token must belong to the calling (uid, pid), must
    // be unexpired, and the grant, the document identity and the
    // declared length must still match; otherwise nothing is truncated
    // and 0 is returned. Once admitted, a presented token is consumed
    // even when the descriptor open fails, so one capability can never
    // truncate twice; a refused admission leaves it live. Bounds: 4096
    // open handles, one admission slot. Returns a non-zero export
    // handle for write()/finishExport()/closeFile().
    long openExport(long token, long operation);

    // Commits a successful export (exact declared length) or truncates
    // a failed one to zero bytes. Only the handle owner may finish it.
    // Bounds: one admission slot. Returns false for a foreign, unknown
    // or non-export handle, or a size mismatch. A failed export leaves
    // an empty document that the broker will not delete on its own (the
    // user picked it); it stays removable through deleteByRelative()
    // when it lives below a tree root, or through the system file
    // picker otherwise.
    boolean finishExport(long handle, boolean success, long operation);

    // Registers a tree root capability from an already persisted grant.
    // uri: content tree URI, at most 8192 characters.
    // Bounds: 128 roots, one admission slot.
    // Returns a non-zero root owned by the caller, or 0.
    long authorizeTree(String uri, long operation);

    // Resolves (and optionally creates) a bounded relative path below a
    // tree root and opens a random-access regular document. relative:
    // 1..8192 characters, at most 32 components, no empty, "." or ".."
    // component, at most 255 characters each, no control characters.
    // length: 0..2^40; a read must match it exactly, a write may extend
    // a shorter existing document. Bounds: 4096 open handles, one
    // admission slot. Returns a non-zero handle owned by the caller, or
    // 0.
    long openFile(long root, String relative, long length, boolean create, long operation);

    // Reads exactly count bytes at offset from a handle the caller
    // owns. Bounds: count 0..16384, offset+count within length, one
    // admission slot. Returns null on any failure, foreign handle or
    // cancellation.
    byte[] read(long handle, long offset, int count, long operation);

    // Writes bytes at offset through a handle the caller owns and
    // fsyncs. Bounds: 0..16384 bytes, offset+count within length, one
    // admission slot. Returns false on any failure, foreign handle or
    // cancellation.
    boolean write(long handle, long offset, in byte[] bytes, long operation);

    // Deletes only the exact regular tree document behind an open
    // handle the caller owns, after re-opening it and comparing
    // device/inode identity. Bounds: one admission slot. Returns false
    // for an export handle, a foreign handle, a directory or a replaced
    // document.
    boolean deleteFile(long handle, long operation);

    // Deletes one regular document by relative path below a writable
    // tree root the caller owns. Deletion is size-independent: a
    // partial or failed write changes the length, so no declared size
    // is required. Identity is checked by opening the resolved document
    // twice and comparing device/inode; a directory is refused (use
    // removeEmptyDirectory). Bounds: path as openFile, one admission
    // slot.
    boolean deleteByRelative(long root, String relative, long operation);

    // Removes one empty directory by relative path below a writable
    // tree root the caller owns. The child listing must be empty,
    // because a provider is allowed to delete recursively. Bounds: path
    // as openFile, one admission slot.
    boolean removeEmptyDirectory(long root, String relative, long operation);

    // Releases one handle the caller owns. Closing never waits for
    // provider IO, so it cannot wedge the control plane. A foreign or
    // unknown handle is a no-op.
    void closeFile(long handle);

    // Revokes one tree root the caller owns and closes the handles
    // created through it. A foreign or unknown root is a no-op.
    void revokeTree(long root);

    // Authenticates the calling process synchronously, then issues its
    // asynchronous control capability for this broker generation.
    ITorrentSafControl openControl(long generation);

    // One temporary read-only tree scan. At most 64 entries and 8 MiB
    // of document bytes are examined for at most eight rows, with a
    // 120 s token lifetime. Only size, private/other preview and
    // display name leave the broker; no URI, digest or descriptor does.
    // A new scan retires the previous inbox. Null indicates failure.
    String[] scanInbox(String tree, long operation);

    // Offset zero consumes one approval and rechecks the document size
    // and digest. Later reads are contiguous 16 KiB slices of that
    // exact snapshot; the final slice may be shorter. The control owner
    // and token must still match. Null indicates failure.
    byte[] readInbox(long token, int index, int offset, long operation);

    // Revoke only the caller's current inbox. No provider IO.
    void closeInbox(long token);

    // Submit one bounded metadata creation job and return its owner-bound
    // one-shot token, or 0 on refusal. trackers has at most 32 entries;
    // trackerTiers is either null (legacy one tracker per tier) or matches
    // trackers with contiguous nondecreasing tiers from 0. Provider work
    // runs in this broker under the job's overall deadline, per-read
    // stall timeout and the broker's io lock. At most two live jobs, an
    // 8 MiB result and 16 KiB chunks. No descriptor crosses Binder.
    long beginCreation(String source, boolean tree, int pieceLength, boolean privateTorrent,
            in String[] trackers, in int[] trackerTiers, String comment, String createdBy,
            in String[] webSeeds, long operation);

    // Returns {state, hashedBytes, resultLength} for a token owned by the
    // caller. state: 0 running, 1 ready, 2 failed. Null on canceled,
    // foreign, stale, expired or unknown token. This call never touches
    // provider state.
    long[] creationStatus(long token, long operation);

    // Reads the next contiguous result chunk of the exact count at the
    // current offset. count is 1..16384 and within the remaining result;
    // out-of-order, oversize, truncated or foreign requests return null.
    // Result bytes are released by finishCreation/cancelCreation.
    byte[] readCreation(long token, int offset, int count, long operation);

    // Acknowledges a terminal job and releases its token and result. A
    // running job is canceled rather than completed. Only the owner may
    // finish it; foreign or unknown tokens return false.
    boolean finishCreation(long token, long operation);

    // Cancels one owned running or queued job and releases its token and
    // result. Foreign or unknown tokens return false. Cancellation is
    // advisory for a provider that ignores CancellationSignal; that job
    // is fenced without retiring the broker or unrelated handles.
    boolean cancelCreation(long token, long operation);
}
