/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: BundledAssets.
 *
 * Install packaged defaults under one app-owned directory. Only a
 * completed pass publishes the version marker. Call under assetsLock.
 */

package dev.uhden.i2pd.router;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;

final class BundledAssets {
    interface Listing {
        String[] list(String path) throws IOException;
    }

    interface Source {
        InputStream open(String path) throws IOException;
    }

    private final Listing listing;
    private final Source source;

    BundledAssets(Listing listing, Source source) {
        this.listing = listing;
        this.source = source;
    }

    void install(File directory, String version) throws IOException {
        Path root = directory.toPath();
        Files.createDirectories(root);
        if (!Files.isDirectory(root, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("Invalid asset root");
        Path marker = root.resolve("assets.ready");
        byte[] expected = version.getBytes(StandardCharsets.UTF_8);
        if (Files.isRegularFile(marker, LinkOption.NOFOLLOW_LINKS)) {
            try (InputStream input = Files.newInputStream(marker, LinkOption.NOFOLLOW_LINKS)) {
                if (matches(input, expected))
                    return;
            }
            Files.delete(marker);
        } else if (Files.exists(marker, LinkOption.NOFOLLOW_LINKS)) {
            throw new IOException("Invalid asset marker");
        }

        // Continue installing independent defaults even if one tree fails.
        IOException failure = null;
        for (String name : new String[] {
                    "addressbook", "certificates", "tunnels.d", "i2pd.conf", "tunnels.conf"}) {
            try {
                if (name.equals("certificates"))
                    removeCertificates(root.resolve(name));
                copy(root, name);
            } catch (IOException error) {
                if (failure == null)
                    failure = error;
            }
        }
        if (failure != null)
            throw failure;
        publish(marker, new ByteArrayInputStream(expected));
    }

    private static boolean matches(InputStream input, byte[] expected) throws IOException {
        for (byte value : expected) {
            if (input.read() != (value & 0xff))
                return false;
        }
        return input.read() == -1;
    }

    private void copy(Path root, String name) throws IOException {
        Path target = root.resolve(name);
        String[] children = listing.list(name);
        if (children == null)
            throw new IOException("Unable to list bundled assets");
        if (children.length == 0) {
            if (Files.isRegularFile(target, LinkOption.NOFOLLOW_LINKS))
                return;
            if (Files.exists(target, LinkOption.NOFOLLOW_LINKS))
                throw new IOException("Invalid asset file");
            publish(target, source.open(name));
            return;
        }
        if (!Files.isDirectory(target, LinkOption.NOFOLLOW_LINKS))
            Files.createDirectory(target);
        for (String child : children) {
            if (child.isEmpty() || child.equals(".") || child.contains("..")
                    || child.contains("/") || child.contains("\\"))
                throw new IOException("Invalid bundled asset path");
            copy(root, name + '/' + child);
        }
    }

    // Close both streams before moving the complete file into place.
    // A failed copy must never look like an existing operator edit.
    private static void publish(Path target, InputStream input) throws IOException {
        Path temporary = null;
        try {
            try (input) {
                temporary = Files.createTempFile(target.getParent(), ".asset-", ".tmp");
                try (OutputStream output = Files.newOutputStream(temporary, LinkOption.NOFOLLOW_LINKS)) {
                    byte[] buffer = new byte[8192];
                    for (int count; (count = input.read(buffer)) != -1;) {
                        if (count <= 0 || count > buffer.length)
                            throw new IOException("Invalid asset read count");
                        output.write(buffer, 0, count);
                    }
                }
            }
            Files.move(temporary, target);
        } finally {
            if (temporary != null)
                Files.deleteIfExists(temporary);
        }
    }

    private static void removeCertificates(Path path) throws IOException {
        if (Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS)) {
            File[] files = path.toFile().listFiles();
            if (files == null)
                throw new IOException("Unable to list obsolete certificates");
            for (File child : files)
                removeCertificates(child.toPath());
        }
        Files.deleteIfExists(path);
    }
}
