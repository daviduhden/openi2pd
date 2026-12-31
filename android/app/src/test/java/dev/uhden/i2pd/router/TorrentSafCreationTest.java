/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentSafCreationTest.
 *
 * Pure-JVM regressions for SAF creation job authority, chunked result
 * assembly, stall/deadline fencing, cancellation and piece-size bounds.
 * No provider, Binder stub or device is required.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import java.util.ArrayDeque;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.Test;

public class TorrentSafCreationTest {
    private static final int APP_UID = 10123;
    private static final TorrentSafStorageService.Caller OWNER =
            new TorrentSafStorageService.Caller(APP_UID, 4242);
    private static final TorrentSafStorageService.Caller SIBLING =
            new TorrentSafStorageService.Caller(APP_UID, 4343);
    private static final String SOURCE = "content://dev.uhden.i2pd.router.test.saf/document/source";
    private static final Object CONTROL = new Object();
    private static final Object OTHER_CONTROL = new Object();

    private static TorrentSafStorageService.CreationJob admit(
            TorrentSafStorageService.Creations jobs, long token, long generation,
            TorrentSafStorageService.Caller owner, long operation, long now, long deadline) {
        return jobs.admit(token, generation, owner, CONTROL, operation, SOURCE, false, 16384, false,
                new String[] {"http://a.i2p/announce"}, new int[] {0}, "", "", new String[0],
                deadline, now);
    }

    private static TorrentSafStorageService.Creations serviceJobs() {
        return new TorrentSafStorageService.Creations();
    }

    @Test
    public void creationJobsBindOwnerGenerationTokenAndCaps() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        long deadline = now + TorrentSafStorageService.CREATION_DEADLINE_MS;
        TorrentSafStorageService.CreationJob first = admit(jobs, 11, 7, OWNER, 101, now, deadline);
        assertNotNull(first);
        assertEquals(first, jobs.owned(11, 7, OWNER, CONTROL));
        assertNull(jobs.owned(11, 7, OWNER, OTHER_CONTROL));
        assertNull(jobs.owned(11, 7, OWNER, null));
        assertNull(jobs.owned(11, 7, SIBLING, CONTROL));
        assertNull(
                jobs.owned(11, 7, new TorrentSafStorageService.Caller(APP_UID + 1, 4242), CONTROL));
        assertNull(jobs.owned(11, 8, OWNER, CONTROL));
        assertNull(jobs.owned(12, 7, OWNER, CONTROL));
        assertNull(admit(jobs, 11, 7, OWNER, 102, now, deadline));
        assertNotNull(admit(jobs, 12, 7, OWNER, 102, now, deadline));
        assertEquals(TorrentSafStorageService.MAX_CREATION_JOBS, jobs.size());
        assertNull(admit(jobs, 13, 7, OWNER, 103, now, deadline));
        assertTrue(jobs.finish(first, now));
        assertEquals(1, jobs.size());
        assertNotNull(admit(jobs, 13, 7, OWNER, 103, now, deadline));
        assertEquals(2, jobs.size());
        assertFalse(jobs.finish(first, now));
    }

    @Test
    public void operationCancelBindingRequiresSameControlAndOwner() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        Object control = new Object();
        Object other = new Object();
        TorrentSafStorageService.CreationJob job = jobs.admit(81, 7, OWNER, control, 811, SOURCE,
                false, 16384, false, new String[] {"http://a.i2p/announce"}, new int[] {0}, "", "",
                new String[0], now + 10_000, now);
        assertNotNull(job);
        assertEquals(job, jobs.findByOperation(811, control, OWNER, 7));
        assertNull(jobs.findByOperation(811, other, OWNER, 7));
        assertNull(jobs.findByOperation(811, control, SIBLING, 7));
        assertNull(jobs.findByOperation(812, control, OWNER, 7));
        assertNull(jobs.findByOperation(811, null, OWNER, 7));
        assertNull(jobs.findByOperation(811, control, OWNER, 8));
        assertNull(jobs.admit(82, 7, OWNER, null, 812, SOURCE, false, 16384, false,
                new String[] {"http://a.i2p/announce"}, new int[] {0}, "", "", new String[0],
                now + 10_000, now));
        assertTrue(jobs.cancelForControl(other, now).isEmpty());
        assertEquals(1, jobs.size());
        assertEquals(1, jobs.cancelForControl(control, now).size());
        assertEquals(0, jobs.size());
    }

    @Test
    public void creationAdmissionRejectsMalformedOrExpiredRequests() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        long deadline = now + 1000;
        assertNull(admit(jobs, 0, 7, OWNER, 1, now, deadline));
        assertNull(admit(jobs, 1, 0, OWNER, 1, now, deadline));
        assertNull(admit(jobs, 1, 7, null, 1, now, deadline));
        assertNull(admit(jobs, 1, 7, OWNER, 0, now, deadline));
        assertNull(admit(jobs, 1, 7, OWNER, 1, now, now));
        assertNull(jobs.admit(1, 7, OWNER, CONTROL, 1, null, false, 16384, false, new String[0],
                new int[0], "", "", new String[0], deadline, now));
        assertNull(jobs.admit(1, 7, OWNER, CONTROL, 1, SOURCE, false, 8192, false, new String[0],
                new int[0], "", "", new String[0], deadline, now));
        assertNull(jobs.admit(1, 7, OWNER, CONTROL, 1, SOURCE, false, 16384, false,
                new String[] {"http://a.i2p/announce"}, new int[] {0, 1}, "", "", new String[0],
                deadline, now));
        assertNull(jobs.admit(1, 7, OWNER, CONTROL, 1, SOURCE, false, 16384, false, new String[0],
                new int[0], null, "", new String[0], deadline, now));
        assertNull(jobs.admit(1, 7, OWNER, CONTROL, 1, SOURCE, false, 16384, false, new String[0],
                new int[0], "", "", null, deadline, now));
        assertEquals(0, jobs.size());
        assertNotNull(admit(jobs, 1, 7, OWNER, 1, now, deadline));
    }

    @Test
    public void runningJobStopsAcceptingProgressAndPublishesBoundedResult() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        long deadline = now + 10_000;
        TorrentSafStorageService.CreationJob job = admit(jobs, 21, 7, OWNER, 201, now, deadline);
        assertNotNull(job);
        assertFalse(jobs.publishResult(job, new byte[] {1}, now));
        assertTrue(jobs.markRunning(job, now));
        jobs.progress(job, 4096, now + 1);
        jobs.progress(job, 2048, now + 2);
        long[] status = jobs.status(job);
        assertArrayEquals(new long[] {TorrentSafStorageService.CREATION_RUNNING, 4096, 0}, status);
        assertFalse(jobs.publishResult(job, new byte[0], now + 3));
        assertFalse(jobs.publishResult(
                job, new byte[TorrentSafStorageService.MAX_CREATION_RESULT + 1], now + 3));
        byte[] result = new byte[40_000];
        for (int i = 0; i < result.length; ++i)
            result[i] = (byte) i;
        assertTrue(jobs.publishResult(job, result, now + 4));
        assertArrayEquals(new long[] {TorrentSafStorageService.CREATION_READY, 4096, 40_000},
                jobs.status(job));
        assertTrue(jobs.finish(job, now + 5));
        assertNull(jobs.status(job));
    }

    @Test
    public void resultChunksAreExactOrderedAndOneShot() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        TorrentSafStorageService.CreationJob job =
                admit(jobs, 31, 7, OWNER, 301, now, now + 10_000);
        assertNotNull(job);
        assertTrue(jobs.markRunning(job, now));
        byte[] result = new byte[TorrentSafPolicy.MAX_TRANSFER + 5];
        for (int i = 0; i < result.length; ++i)
            result[i] = (byte) (i * 7);
        assertTrue(jobs.publishResult(job, result, now + 1));
        assertNull(jobs.read(job, 1, 4));
        assertNull(jobs.read(job, 0, 0));
        assertNull(jobs.read(job, 0, TorrentSafPolicy.MAX_TRANSFER + 1));
        assertNull(jobs.read(job, 0, result.length));
        byte[] first = jobs.read(job, 0, TorrentSafPolicy.MAX_TRANSFER);
        assertNotNull(first);
        assertEquals(TorrentSafPolicy.MAX_TRANSFER, first.length);
        assertArrayEquals(
                java.util.Arrays.copyOfRange(result, 0, TorrentSafPolicy.MAX_TRANSFER), first);
        assertNull("a replayed offset must not return bytes again",
                jobs.read(job, 0, TorrentSafPolicy.MAX_TRANSFER));
        assertNull("oversize final chunk must be refused",
                jobs.read(job, TorrentSafPolicy.MAX_TRANSFER, 6));
        byte[] tail = jobs.read(job, TorrentSafPolicy.MAX_TRANSFER, 5);
        assertArrayEquals(
                java.util.Arrays.copyOfRange(result, TorrentSafPolicy.MAX_TRANSFER, result.length),
                tail);
        assertNull(jobs.read(job, result.length, 1));
        assertTrue(jobs.finish(job, now + 2));
        assertNull(jobs.read(job, result.length, 0));
        assertEquals(0, jobs.size());
    }

    @Test
    public void cancelAndFailureReleaseResultsWithoutReplay() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        TorrentSafStorageService.CreationJob queued =
                admit(jobs, 41, 7, OWNER, 401, now, now + 10_000);
        assertNotNull(queued);
        assertTrue(jobs.cancel(queued, now));
        assertFalse(jobs.markRunning(queued, now));
        assertFalse(jobs.publishResult(queued, new byte[] {1}, now));
        assertFalse(jobs.finish(queued, now));
        assertNull(jobs.status(queued));
        assertEquals(0, jobs.size());
        TorrentSafStorageService.CreationJob running =
                admit(jobs, 42, 7, OWNER, 402, now, now + 10_000);
        assertNotNull(running);
        assertTrue(jobs.markRunning(running, now));
        assertTrue(jobs.fail(running, now + 1));
        long[] failed = jobs.status(running);
        assertNotNull(failed);
        assertEquals(TorrentSafStorageService.CREATION_FAILED, failed[0]);
        assertEquals(0, failed[2]);
        assertFalse(jobs.publishResult(running, new byte[] {1}, now + 2));
        assertNull(jobs.read(running, 0, 1));
        assertTrue(jobs.finish(running, now + 3));
        assertNull(jobs.status(running));
        TorrentSafStorageService.CreationJob canceled =
                admit(jobs, 43, 7, OWNER, 403, now, now + 10_000);
        assertNotNull(canceled);
        assertTrue(jobs.cancel(canceled, now + 4));
        assertFalse(jobs.fail(canceled, now + 5));
        assertEquals(0, jobs.size());
    }

    @Test
    public void stallAndDeadlineFenceOnlyTheRegisteredJob() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        TorrentSafStorageService.CreationJob stalled =
                admit(jobs, 51, 7, OWNER, 501, now, now + 10 * 60_000);
        TorrentSafStorageService.CreationJob sibling =
                admit(jobs, 52, 7, OWNER, 502, now, now + 10 * 60_000);
        assertNotNull(stalled);
        assertNotNull(sibling);
        assertTrue(jobs.markRunning(stalled, now));
        assertTrue(jobs.markRunning(sibling, now));
        assertFalse(jobs.requestStallCancel(stalled, now + 1));
        assertTrue(jobs.requestStallCancel(
                stalled, now + TorrentSafStorageService.CREATION_STALL_CANCEL_MS));
        assertFalse(jobs.requestStallCancel(
                stalled, now + TorrentSafStorageService.CREATION_STALL_CANCEL_MS + 1));
        assertFalse(
                jobs.markStalled(stalled, now + TorrentSafStorageService.CREATION_STALL_CANCEL_MS));
        assertTrue(
                jobs.markStalled(stalled, now + TorrentSafStorageService.CREATION_STALL_FENCE_MS));
        // The sibling keeps running and remains publishable.
        assertTrue(jobs.activity(sibling, now + TorrentSafStorageService.CREATION_STALL_FENCE_MS));
        assertTrue(jobs.publishResult(sibling, new byte[] {9},
                now + TorrentSafStorageService.CREATION_STALL_FENCE_MS + 1));
        assertTrue(
                jobs.finish(sibling, now + TorrentSafStorageService.CREATION_STALL_FENCE_MS + 2));
        TorrentSafStorageService.CreationJob expiring =
                admit(jobs, 53, 7, OWNER, 503, now, now + 100);
        assertNotNull(expiring);
        assertTrue(jobs.markRunning(expiring, now));
        assertFalse(jobs.activity(expiring, now + 100));
        assertTrue(jobs.markExpired(expiring, now + 100));
        assertEquals(TorrentSafStorageService.CREATION_FAILED, jobs.status(expiring)[0]);
        // Both failed tombstones prune after their terminal TTL.
        assertEquals(2, jobs.size());
        long prunedAt = now + TorrentSafStorageService.CREATION_TERMINAL_TTL_MS
                + TorrentSafStorageService.CREATION_STALL_FENCE_MS + 100;
        assertNotNull(admit(jobs, 54, 7, OWNER, 504, prunedAt, prunedAt + 10_000));
        assertEquals(1, jobs.size());
    }

    @Test
    public void takeAllReleasesEveryJobResultAndToken() {
        TorrentSafStorageService.Creations jobs = serviceJobs();
        long now = 1000;
        TorrentSafStorageService.CreationJob job =
                admit(jobs, 61, 7, OWNER, 601, now, now + 10_000);
        assertNotNull(job);
        assertTrue(jobs.markRunning(job, now));
        assertTrue(jobs.publishResult(job, new byte[] {1, 2, 3}, now + 1));
        var dropped = jobs.takeAll();
        assertEquals(1, dropped.size());
        assertEquals(0, jobs.size());
        assertNull(jobs.status(job));
        assertNull(jobs.read(job, 0, 1));
        assertFalse(jobs.finish(job, now + 2));
    }

    @Test
    public void clientOwnerFencesGenerationAndCancellationWakesWaiter() throws Exception {
        var owner = new TorrentSafStorage.Creation(() -> false);
        assertFalse(owner.canceled());
        assertFalse(owner.isBound());
        assertEquals(0, owner.job());
        TorrentSafStorage.Session bound = new TorrentSafStorage.Session(null, 4, 1);
        assertTrue(owner.bind(bound, 71));
        assertEquals(71, owner.job());
        assertTrue(owner.isBound());
        // A second binding or a different generation cannot replace the
        // captured owner and token.
        assertFalse(owner.bind(bound, 72));
        assertFalse(owner.bind(new TorrentSafStorage.Session(null, 5, 1), 73));
        long started = System.nanoTime();
        owner.cancel();
        assertTrue(owner.canceled());
        assertFalse(owner.await(5000));
        assertTrue("cancel must wake a waiting worker promptly",
                System.nanoTime() - started < 1_000_000_000L);
        assertFalse(owner.bind(bound, 74));
        var revoked = new TorrentSafStorage.Creation(() -> true);
        assertTrue(revoked.canceled());
        assertFalse(revoked.bind(bound, 75));
    }

    @Test
    public void abandonedCreationRefusesLateTokenAndReturnsCapturedBinding() {
        var timeout = new TorrentSafStorage.Creation(() -> false);
        assertNull("abandonment without a token has nothing to cancel", timeout.abandon());
        TorrentSafStorage.Session late = new TorrentSafStorage.Session(null, 7, 1);
        assertFalse("a late token after timeout must be refused", timeout.bind(late, 91));
        assertNull(timeout.binding());

        var completed = new TorrentSafStorage.Creation(() -> false);
        TorrentSafStorage.Session admitted = new TorrentSafStorage.Session(null, 8, 2);
        assertTrue(completed.bind(admitted, 92));
        TorrentSafStorage.Creation.Binding captured = completed.abandon();
        assertNotNull(captured);
        assertSame(admitted, captured.session());
        assertEquals(92, captured.token());
        assertFalse(completed.bind(admitted, 93));
        assertFalse(completed.bind(new TorrentSafStorage.Session(null, 8, 3), 94));
    }

    @Test
    public void queuedCreationCancelIsGenerationFencedAndNeverRunsInline() {
        ArrayDeque<Runnable> queue = new ArrayDeque<>();
        Executor lane = queue::add;
        AtomicBoolean current = new AtomicBoolean(true);
        AtomicInteger calls = new AtomicInteger();
        TorrentSafStorage.Session captured = new TorrentSafStorage.Session(null, 9, 4);
        assertTrue(TorrentSafStorage.queueCreationCancel(lane, captured, 101, 102, current::get,
                (session, token, operation) -> {
                    assertSame(captured, session);
                    assertEquals(101, token);
                    assertEquals(102, operation);
                    calls.incrementAndGet();
                    return true;
                }));
        assertEquals("cancel must not run inline on the caller thread", 0, calls.get());
        current.set(false);
        queue.remove().run();
        assertEquals("a queued cancel is dropped after a generation change", 0, calls.get());

        current.set(true);
        assertTrue(TorrentSafStorage.queueCreationCancel(lane, captured, 103, 104, current::get,
                (session, token, operation) -> {
                    assertSame(captured, session);
                    assertEquals(103, token);
                    assertEquals(104, operation);
                    calls.incrementAndGet();
                    return true;
                }));
        queue.remove().run();
        assertEquals(1, calls.get());

        current.set(false);
        assertFalse(TorrentSafStorage.queueCreationCancel(lane, captured, 105, 106,
                current::get,
                (session, token, operation) -> {
                    fail("a stale generation must not be queued");
                    return false;
                }));
        assertTrue(queue.isEmpty());

        current.set(true);
        Executor rejecting = task -> {
            throw new RejectedExecutionException("bounded lane full");
        };
        assertFalse(TorrentSafStorage.queueCreationCancel(rejecting, captured, 107, 108,
                current::get,
                (session, token, operation) -> {
                    calls.incrementAndGet();
                    return true;
                }));
        assertEquals("a rejected queue must not bypass the IPC lane", 1, calls.get());
    }

    @Test
    public void creationAssemblyRejectsTruncationOversizeAndOrderErrors() {
        assertNull(TorrentSafStorage.CreationAssembly.create(0));
        assertNull(TorrentSafStorage.CreationAssembly.create(
                TorrentSafStorageService.MAX_CREATION_RESULT + 1));
        var assembly = TorrentSafStorage.CreationAssembly.create(TorrentSafPolicy.MAX_TRANSFER + 3);
        assertNotNull(assembly);
        byte[] first = new byte[TorrentSafPolicy.MAX_TRANSFER];
        java.util.Arrays.fill(first, (byte) 3);
        byte[] shortChunk = new byte[TorrentSafPolicy.MAX_TRANSFER - 1];
        assertFalse(assembly.append(shortChunk));
        assertEquals(0, assembly.offset());
        byte[] oversized = new byte[TorrentSafPolicy.MAX_TRANSFER + 1];
        assertFalse(assembly.append(oversized));
        assertEquals(0, assembly.offset());
        assertNull(assembly.take());
        assertTrue(assembly.append(first));
        assertEquals(TorrentSafPolicy.MAX_TRANSFER, assembly.offset());
        assertEquals(3, assembly.remaining());
        assertFalse(assembly.append(new byte[2]));
        assertFalse(assembly.append(new byte[4]));
        assertEquals(TorrentSafPolicy.MAX_TRANSFER, assembly.offset());
        byte[] tail = new byte[] {4, 5, 6};
        assertTrue(assembly.append(tail));
        assertTrue(assembly.complete());
        assertFalse(assembly.append(new byte[0]));
        byte[] result = assembly.take();
        assertNotNull(result);
        assertEquals(TorrentSafPolicy.MAX_TRANSFER + 3, result.length);
        assertEquals(3, result[0]);
        assertEquals(4, result[TorrentSafPolicy.MAX_TRANSFER]);
        assertEquals(6, result[TorrentSafPolicy.MAX_TRANSFER + 2]);
    }

    @Test
    public void pieceSizeMatchesNativeSixteenKiBThroughSixtyFourMiB() {
        assertEquals(16 * 1024, TorrentSafCreator.MIN_PIECE_LENGTH);
        assertEquals(64 * 1024 * 1024, TorrentSafCreator.MAX_PIECE_LENGTH);
        assertTrue(TorrentSafCreator.validPieceLength(16 * 1024));
        assertTrue(TorrentSafCreator.validPieceLength(32 * 1024));
        assertTrue(TorrentSafCreator.validPieceLength(1024 * 1024));
        assertTrue(TorrentSafCreator.validPieceLength(4 * 1024 * 1024));
        assertTrue(TorrentSafCreator.validPieceLength(64 * 1024 * 1024));
        for (int invalid : new int[] {-1, 0, 8192, 16383, 16385, 3 * 1024 * 1024,
                     64 * 1024 * 1024 + 1, Integer.MIN_VALUE, Integer.MAX_VALUE})
            assertFalse("size " + invalid, TorrentSafCreator.validPieceLength(invalid));
    }
}
