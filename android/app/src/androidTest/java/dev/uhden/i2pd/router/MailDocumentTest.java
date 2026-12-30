/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional mail document transfer fixtures.
 */
package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailViews.NoDocument.CANCELED;
import static dev.uhden.i2pd.router.MailViews.NoDocument.REFUSED;
import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.OperationCanceledException;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.Os;
import android.system.OsConstants;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

import org.junit.Test;
import org.junit.runner.RunWith;

/** Synthetic provider and picker intent checks. No system picker. */
@RunWith(AndroidJUnit4.class)
public final class MailDocumentTest {
    private static TorrentSafFixtureProvider provider() {
        var fixture = new TorrentSafFixtureProvider();
        var info = new ProviderInfo();
        info.authority = TorrentSafFixtureProvider.AUTHORITY;
        info.exported = true;
        info.grantUriPermissions = true;
        info.readPermission = info.writePermission = "android.permission.MANAGE_DOCUMENTS";
        fixture.attachInfo(InstrumentationRegistry.getInstrumentation().getTargetContext(), info);
        fixture.configure(TorrentSafFixtureProvider.NORMAL, "open");
        return fixture;
    }

    @Test
    public void requestOnlyLocalTextFilesWithoutLaunchingThePicker() {
        var context = InstrumentationRegistry.getInstrumentation().getTargetContext();
        var open = new MailViews.OpenText().createIntent(context, new String[] {"text/plain"});
        var save = new MailViews.CreateText().createIntent(context, "attachment.txt");
        assertTrue(open.getBooleanExtra(Intent.EXTRA_LOCAL_ONLY, false));
        assertTrue(save.getBooleanExtra(Intent.EXTRA_LOCAL_ONLY, false));
        assertEquals(Intent.ACTION_OPEN_DOCUMENT, open.getAction());
        assertEquals(Intent.ACTION_CREATE_DOCUMENT, save.getAction());
        assertEquals("text/plain", save.getType());
        assertEquals("attachment.txt", save.getStringExtra(Intent.EXTRA_TITLE));
    }

    @Test
    public void pickerNeedsTheRequestedGrantOnOneDocument() {
        var open = new MailViews.OpenText();
        var save = new MailViews.CreateText();
        var uri = DocumentsContract.buildDocumentUri(TorrentSafFixtureProvider.AUTHORITY, "item");
        var picked = new MailViews.Document(uri);
        assertFalse(picked.toString().contains("item"));
        var result = new Intent().setData(uri);
        assertEquals(REFUSED, open.parseResult(Activity.RESULT_OK, result));
        result.setFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        assertEquals(picked, open.parseResult(Activity.RESULT_OK, result));
        assertEquals(REFUSED, save.parseResult(Activity.RESULT_OK, result));
        result.setFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        assertEquals(REFUSED, open.parseResult(Activity.RESULT_OK, result));
        assertEquals(REFUSED, save.parseResult(Activity.RESULT_OK, result));
        result.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        assertEquals(picked, save.parseResult(Activity.RESULT_OK, result));
        assertEquals(CANCELED, save.parseResult(Activity.RESULT_CANCELED, result));
        assertEquals(REFUSED, open.parseResult(Activity.RESULT_OK, null));
        assertEquals(REFUSED, save.parseResult(Activity.RESULT_OK,
                new Intent(result).addFlags(Intent.FLAG_GRANT_PREFIX_URI_PERMISSION)));
        var tree = DocumentsContract.buildTreeDocumentUri(TorrentSafFixtureProvider.AUTHORITY, "root");
        for (Uri invalid : new Uri[] {null, tree,
                     DocumentsContract.buildDocumentUriUsingTree(tree, "item"),
                     DocumentsContract.buildRootUri(TorrentSafFixtureProvider.AUTHORITY, "root"),
                     DocumentsContract.buildChildDocumentsUri(TorrentSafFixtureProvider.AUTHORITY, "item"),
                     Uri.parse("file:///synthetic.txt"), Uri.parse("content:///document/item"),
                     Uri.parse("content://untrusted%0aexample/document/item")}) {
            result.setData(invalid);
            assertEquals(REFUSED, open.parseResult(Activity.RESULT_OK, result));
            assertEquals(REFUSED, save.parseResult(Activity.RESULT_OK, result));
        }
    }

    @Test
    public void exactBytesRequireAnEmptyDestinationAndAnUnshiftedSource() throws Exception {
        var fixture = provider();
        byte[] source = "synthetic\n文件".getBytes(StandardCharsets.UTF_8);
        try (var witness = fixture.openDocument(TorrentSafFixtureProvider.EMPTY, "rw",
                     new CancellationSignal())) {
            MailTask.Document copy = (access, cancellation) ->
                    ParcelFileDescriptor.dup(witness.getFileDescriptor());
            assertNull(new MailTask(MailTask.Kind.EXPORT).transfer(copy, source));
            assertEquals(source.length, witness.getStatSize());
            assertThrows(IOException.class,
                    () -> new MailTask(MailTask.Kind.EXPORT).transfer(copy, source));
            Os.lseek(witness.getFileDescriptor(), 1, OsConstants.SEEK_SET);
            assertThrows(IOException.class,
                    () -> new MailTask(MailTask.Kind.IMPORT).transfer(copy, null));
            Os.lseek(witness.getFileDescriptor(), 0, OsConstants.SEEK_SET);
            assertArrayEquals(source, new MailTask(MailTask.Kind.IMPORT).transfer(copy, null));
        } finally {
            fixture.configure(TorrentSafFixtureProvider.NORMAL, "open");
        }
    }

    @Test
    public void refusalNeverTruncatesOrRetriesAWrite() {
        var fixture = provider();
        byte[] source = "text".getBytes(StandardCharsets.UTF_8);
        try {
            for (int fault : new int[] {TorrentSafFixtureProvider.REVOKED,
                         TorrentSafFixtureProvider.FAILS_WRITE, TorrentSafFixtureProvider.PIPE}) {
                fixture.configure(fault, "open");
                var opened = new AtomicBoolean();
                MailTask.Document doc = (access, signal) -> {
                    assertFalse(opened.getAndSet(true));
                    assertEquals("rw", access);
                    return fixture.openDocument(TorrentSafFixtureProvider.EMPTY, access, signal);
                };
                assertThrows(IOException.class,
                        () -> new MailTask(MailTask.Kind.EXPORT).transfer(doc, source));
                assertTrue(opened.get());
            }
        } finally {
            fixture.configure(TorrentSafFixtureProvider.NORMAL, "open");
        }
    }

    @Test
    public void stoppedViewCancelsAnInProgressOpen() throws Exception {
        var fixture = provider();
        fixture.configure(TorrentSafFixtureProvider.COOPERATIVE, "open");
        var task = new MailTask(MailTask.Kind.IMPORT);
        var stopped = new CountDownLatch(1);
        try {
            assertTrue(task.start(() -> {
                try {
                    task.transfer((access, signal) -> fixture.openDocument(
                            TorrentSafFixtureProvider.PART_ONE, access, signal), null);
                } catch (IOException | OperationCanceledException canceled) {
                    stopped.countDown();
                }
            }, () -> {}));
            assertTrue(fixture.awaitEntered());
            task.cancel();
            assertTrue(stopped.await(3, TimeUnit.SECONDS));
            assertEquals(1, fixture.cancellations());
        } finally {
            fixture.unblock();
        }
    }
}
