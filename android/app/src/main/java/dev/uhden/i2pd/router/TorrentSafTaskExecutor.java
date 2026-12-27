/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded service SAF task admission.
 *
 */

package dev.uhden.i2pd.router;

import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/*
 * The router service and the storage broker own separate serial workers.
 * Bound each queue independently of the lifetime of the calling client.
 */
final class TorrentSafTaskExecutor {
    static final int MAX_QUEUED_TASKS = 16;

    private TorrentSafTaskExecutor() {
    }

    /**
     * Return a new owner-scoped executor. Saturation and shutdown throw
     * {@link java.util.concurrent.RejectedExecutionException}; callers
     * publish their typed fallback through the owner's epoch fence.
     * Provider work never falls back to running on the submitting UI
     * thread. Destruction uses shutdownNow to discard queued work and
     * interrupt the active task; providers may ignore interruption.
     */
    static ThreadPoolExecutor create() {
        return serial(new ArrayBlockingQueue<>(MAX_QUEUED_TASKS), "openi2pd-saf");
    }

    // Canceling a creation frees its registry slot immediately. Its queued
    // task may still hold metadata until the current hash operation ends.
    static ThreadPoolExecutor createBrokerWorker() {
        return serial(new ArrayBlockingQueue<>(TorrentSafStorageService.MAX_CREATION_JOBS),
                "saf-creation");
    }

    private static ThreadPoolExecutor serial(ArrayBlockingQueue<Runnable> queue, String name) {
        return new ThreadPoolExecutor(1, 1, 0L, TimeUnit.SECONDS,
                queue, runnable -> {
                    Thread thread = new Thread(runnable, name);
                    thread.setDaemon(true);
                    return thread;
                }, new ThreadPoolExecutor.AbortPolicy());
    }
}
