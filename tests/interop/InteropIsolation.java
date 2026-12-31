/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated network settings for the two mixed-router fixtures.
 */

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Properties;
import java.util.regex.Pattern;
import net.i2p.data.router.RouterInfo;

final class InteropIsolation {
    static final int NETWORK_ID = 42;
    private static final Pattern UNPRIVILEGED_IDS =
            Pattern.compile("([1-9][0-9]*)(?:\\s+\\1){3}");

    private InteropIsolation() {
    }

    static byte[] readFixtureFile(Path path, int maximum) throws IOException {
        if (!Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("fixture must be a regular file");
        try (var input = Files.newInputStream(path, LinkOption.NOFOLLOW_LINKS)) {
            byte[] bytes = input.readNBytes(maximum + 1);
            if (bytes.length == 0 || bytes.length > maximum)
                throw new IOException("invalid fixture length");
            return bytes;
        }
    }

    private static RouterInfo signedRouterInfo(byte[] bytes) throws Exception {
        var input = new ByteArrayInputStream(bytes);
        var info = new RouterInfo();
        info.readBytes(input, true);
        if (input.read() != -1 || info.getIdentity() == null
                || info.getIdentity().calculateHash() == null || info.getNetworkId() != NETWORK_ID)
            throw new IOException("invalid private RouterInfo");
        // Native may still have unpublished addresses during preparation.
        for (var address : info.getAddresses())
            if (address.getHost() != null && !"127.0.0.1".equals(address.getHost()))
                throw new IOException("non-loopback RouterInfo address");
        return info;
    }

    static RouterInfo readRouterInfo(Path path) throws Exception {
        return signedRouterInfo(readFixtureFile(path, RouterInfo.MAX_UNCOMPRESSED_SIZE));
    }

    static void setStandaloneDirectories(Path root) {
        for (String name : List.of("base", "config", "router", "app", "log", "pid"))
            System.setProperty("i2p.dir." + name, root.toString());
        System.setProperty("I2P_DISABLE_OUTPUT_OVERRIDE", "true");
    }

    static void runPeerInfo(String[] args) throws Exception {
        if (args.length != 3)
            throw new IllegalArgumentException("peer arguments");
        var source = Path.of(args[1]).toAbsolutePath().normalize();
        var target = Path.of(args[2]).toAbsolutePath().normalize();
        setStandaloneDirectories(target);
        switch (args[0]) {
        case "seed" -> seedPeer(source, target);
        case "verify" -> verifyPair(source, target);
        default -> throw new IllegalArgumentException("unknown peer operation");
        }
    }

    private static void seedPeer(Path source, Path targetRoot) throws Exception {
        byte[] bytes = readFixtureFile(source, RouterInfo.MAX_UNCOMPRESSED_SIZE);
        var peer = signedRouterInfo(bytes).getIdentity().calculateHash();
        var local = readRouterInfo(targetRoot.resolve("router.info")).getIdentity().calculateHash();
        if (peer.equals(local))
            throw new IOException("reused router identity");
        String b64 = peer.toBase64();
        var shard = targetRoot.resolve("netDb").resolve("r" + b64.charAt(0));
        Files.createDirectories(shard);
        // Install the exact bytes that passed signature verification. Each
        // direction starts from a fresh profile with no previous peer.
        Files.write(shard.resolve("routerInfo-" + b64 + ".dat"), bytes,
                StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
        Files.writeString(targetRoot.resolve("seeded-peer"), b64 + "\n",
                StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
    }

    private static void verifyPeer(Path sourceRoot, Path targetRoot) throws Exception {
        var peer = readRouterInfo(sourceRoot.resolve("router.info")).getIdentity().calculateHash();
        byte[] expected = (peer.toBase64() + "\n").getBytes(StandardCharsets.US_ASCII);
        if (!Arrays.equals(expected, readFixtureFile(targetRoot.resolve("seeded-peer"), 45)))
            throw new IOException("router identity changed after seeding");
    }

    private static void verifyPair(Path javaRoot, Path nativeRoot) throws Exception {
        // Check the final signed files only after both writers have stopped.
        verifyPeer(javaRoot, nativeRoot);
        verifyPeer(nativeRoot, javaRoot);
    }

    // Both fixtures have exactly one eligible remote hop. Limit exploratory
    // builds so they share that peer with the application tunnels.
    static void configureExploratoryPools(Properties props) {
        for (String pool : List.of("router.inboundPool.", "router.outboundPool.")) {
            props.setProperty(pool + "length", "1");
            props.setProperty(pool + "lengthVariance", "0");
            props.setProperty(pool + "quantity", "1");
            props.setProperty(pool + "backupQuantity", "0");
        }
    }

    // Check this JVM before it starts a router or connects to an I2CP
    // listener. Keep this in sync with Openi2pd::InteropIsolation.
    static void requirePrivateNetwork() throws IOException {
        if (!Files.isSameFile(Path.of("/run/netns/interop"), Path.of("/proc/self/ns/net")))
            throw new IOException("designated interop network namespace required");
        var devices = Files.readAllLines(Path.of("/proc/self/net/dev")).stream()
                .filter(line -> line.contains(":"))
                .map(line -> line.substring(0, line.indexOf(':')).strip())
                .toList();
        if (!devices.equals(List.of("lo")))
            throw new IOException("loopback-only network namespace required");

        var fields = new HashMap<String, String>();
        for (String line : Files.readAllLines(Path.of("/proc/self/status"))) {
            int colon = line.indexOf(':');
            if (colon > 0 && fields.put(line.substring(0, colon),
                    line.substring(colon + 1).strip()) != null)
                throw new IOException("duplicate process status field");
        }
        if (!"1".equals(fields.get("NoNewPrivs")) || !"".equals(fields.get("Groups"))
                || !UNPRIVILEGED_IDS.matcher(fields.getOrDefault("Uid", "")).matches()
                || !UNPRIVILEGED_IDS.matcher(fields.getOrDefault("Gid", "")).matches())
            throw new IOException("unprivileged process required");
        for (String key : List.of("CapInh", "CapPrm", "CapEff", "CapBnd", "CapAmb"))
            if (!fields.getOrDefault(key, "").matches("0+"))
                throw new IOException("empty capability sets required");
    }

    static void prepareEmptyFile(Path file) throws IOException {
        if (Files.notExists(file, LinkOption.NOFOLLOW_LINKS))
            Files.createFile(file);
        else if (!Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS) || Files.size(file) != 0)
            throw new IOException("empty client configuration required");
    }

    // Match the Perl driver's lstat containment: the directory itself,
    // not a symlink, must be owned by this effective UID with no group or
    // other permission bits.
    static void requirePrivateDirectory(Path directory) throws IOException {
        if (!Files.isDirectory(directory, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("unsafe private directory");
        var uid = Files.getAttribute(directory, "unix:uid", LinkOption.NOFOLLOW_LINKS);
        var mode = Files.getAttribute(directory, "unix:mode", LinkOption.NOFOLLOW_LINKS);
        if (!(uid instanceof Number owner) || !(mode instanceof Number bits)
                || owner.longValue() != effectiveUid()
                || (bits.intValue() & 0077) != 0)
            throw new IOException("unsafe private directory");
    }

    private static long effectiveUid() throws IOException {
        String uid = null;
        for (String line : Files.readAllLines(Path.of("/proc/self/status"))) {
            if (!line.startsWith("Uid:"))
                continue;
            if (uid != null)
                throw new IOException("duplicate process status field");
            uid = line.substring(4).strip();
        }
        if (uid == null || !UNPRIVILEGED_IDS.matcher(uid).matches())
            throw new IOException("unprivileged process required");
        return Long.parseLong(uid.split("\\s+")[1]);
    }

    // Java loads both the legacy file and clients.config.d on each start.
    // Reject a populated profile even when the main client file is empty.
    static void prepareClientFiles(Path root) throws IOException {
        prepareEmptyFile(root.resolve("hosts.txt"));
        prepareEmptyFile(root.resolve("clients.config"));
        Path split = root.resolve("clients.config.d");
        if (Files.notExists(split, LinkOption.NOFOLLOW_LINKS))
            return;
        if (!Files.isDirectory(split, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("invalid client configuration directory");
        try (var entries = Files.list(split)) {
            if (entries.findAny().isPresent())
                throw new IOException("unexpected additional client configuration");
        }
    }
}
