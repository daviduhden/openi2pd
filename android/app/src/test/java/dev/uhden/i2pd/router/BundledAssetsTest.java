/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: BundledAssetsTest.
 *
 * Exercise interrupted asset installation and retry without an Android device.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

public class BundledAssetsTest {
    @Rule public final TemporaryFolder folder = new TemporaryFolder();

    private static String[] list(String path) {
        return switch (path) {
            case "certificates", "addressbook", "tunnels.d" -> new String[] {"default"};
            default -> new String[0];
        };
    }

    @Test
    public void interruptedCopyRetriesWithoutOverwritingEdits() throws IOException {
        Path root = folder.getRoot().toPath();
        Path marker = root.resolve("assets.ready");
        Files.write(marker, new byte[] {'1', '0'});
        Path edited = root.resolve("i2pd.conf");
        Files.write(edited, new byte[] {7});
        byte[] content = {1, 2, 3};
        var partial = new InputStream() {
            private boolean started;

            @Override
            public int read() throws IOException {
                if (started)
                    throw new InterruptedIOException();
                started = true;
                return 1;
            }
        };
        var interrupted = new BundledAssets(BundledAssetsTest::list, name ->
                name.equals("tunnels.d/default") ? partial : new ByteArrayInputStream(content));
        assertThrows(InterruptedIOException.class, () -> interrupted.install(root.toFile(), "1"));
        assertFalse(Files.exists(marker));
        try (var files = Files.list(root.resolve("tunnels.d"))) {
            assertTrue(files.findAny().isEmpty());
        }
        assertArrayEquals(content, Files.readAllBytes(root.resolve("tunnels.conf")));

        var retry = new BundledAssets(BundledAssetsTest::list, name -> new ByteArrayInputStream(content));
        retry.install(root.toFile(), "1");
        assertArrayEquals(content, Files.readAllBytes(root.resolve("tunnels.d/default")));
        assertArrayEquals(new byte[] {7}, Files.readAllBytes(edited));
        assertArrayEquals(new byte[] {'1'}, Files.readAllBytes(marker));
        new BundledAssets(path -> { throw new AssertionError(path); }, name -> partial)
                .install(root.toFile(), "1");
    }

    @Test
    public void certificateRefreshDoesNotFollowDirectoryLink() throws IOException {
        Path root = folder.newFolder("router").toPath();
        Path outside = folder.newFolder("outside").toPath();
        Path edited = Files.write(outside.resolve("edited"), new byte[] {7});
        Files.createSymbolicLink(root.resolve("certificates"), outside);
        var assets = new BundledAssets(BundledAssetsTest::list,
                name -> new ByteArrayInputStream(new byte[] {1}));
        assets.install(root.toFile(), "1");
        assertArrayEquals(new byte[] {7}, Files.readAllBytes(edited));
        assertFalse(Files.exists(outside.resolve("default")));
        assertFalse(Files.isSymbolicLink(root.resolve("certificates")));
        assertArrayEquals(new byte[] {1}, Files.readAllBytes(root.resolve("certificates/default")));
    }

    @Test
    public void stalledAssetCannotPublishMarker() throws IOException {
        Path root = folder.getRoot().toPath();
        var assets = new BundledAssets(BundledAssetsTest::list, name ->
                new ByteArrayInputStream(new byte[0]) {
                    @Override
                    public synchronized int read(byte[] bytes, int offset, int length) {
                        return 0;
                    }
                });
        assertThrows(IOException.class, () -> assets.install(root.toFile(), "1"));
        assertFalse(Files.exists(root.resolve("assets.ready")));
    }
}
