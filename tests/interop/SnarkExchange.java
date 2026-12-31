/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * CI counterpart for clients/snark-exchange.pl. Use the pinned I2PSnark
 * classes for the peer and a separate I2P Streaming destination for the
 * two-member tracker. No HTTP listener is exposed on the host.
 */

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.SocketTimeoutException;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;
import java.util.Properties;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import net.i2p.I2PAppContext;
import net.i2p.client.I2PClient;
import net.i2p.client.streaming.I2PSocket;
import net.i2p.client.streaming.I2PSocketManager;
import net.i2p.client.streaming.I2PSocketManagerFactory;
import net.i2p.data.Hash;
import org.klomp.snark.BandwidthManager;
import org.klomp.snark.MagnetURI;
import org.klomp.snark.MetaInfo;
import org.klomp.snark.Peer;
import org.klomp.snark.PeerID;
import org.klomp.snark.Snark;
import org.klomp.snark.SnarkManager;
import org.klomp.snark.Storage;
import org.klomp.snark.TrackerClient;
import org.klomp.snark.bencode.InvalidBEncodingException;

public final class SnarkExchange {
    private static final int SIZE = 8 * 1024 * 1024 + 37;
    private static final int I2CP_PORT = 28655;
    private final Path root;
    private final long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(1400);
    private final Map<String, Swarm> swarms = new ConcurrentHashMap<>();
    private volatile boolean closing;
    private volatile boolean listening;
    private volatile boolean trackerFailed;
    private volatile Throwable trackerFailure;
    private String trackerHost;
    private String announce;
    // Only the tracker thread learns these across successive topics.
    private Hash seedIdentity;
    private Hash sinkIdentity;

    private SnarkExchange(Path root) {
        this.root = root;
    }

    private static void require(boolean valid) throws IOException {
        if (!valid)
            throw new IOException("invalid Snark fixture state");
    }

    private void await(BooleanSupplier ready) throws Exception {
        while (!ready.getAsBoolean()) {
            require(!trackerFailed && deadline - System.nanoTime() > 0);
            Thread.sleep(100);
        }
        require(!trackerFailed && deadline - System.nanoTime() > 0);
    }

    private void awaitFile(String name) throws Exception {
        await(() -> Files.isRegularFile(root.resolve(name), LinkOption.NOFOLLOW_LINKS));
    }

    private void requireSignal(String name) throws IOException {
        require(InteropIsolation.readFixtureFile(root.resolve(name), 1)[0] == '1');
    }

    private void publish(String name, String value) throws IOException {
        require(Files.notExists(root.resolve(name), LinkOption.NOFOLLOW_LINKS));
        Path marker = Files.createTempFile(root, ".stage-", ".tmp");
        try {
            Files.writeString(marker, value, StandardCharsets.US_ASCII);
            Files.move(marker, root.resolve(name), StandardCopyOption.ATOMIC_MOVE);
        } finally {
            Files.deleteIfExists(marker);
        }
    }

    private static Properties options() {
        var opts = new Properties();
        for (String end : List.of("inbound.", "outbound.")) {
            opts.setProperty(end + "length", "1");
            opts.setProperty(end + "lengthVariance", "0");
            opts.setProperty(end + "quantity", "1");
            opts.setProperty(end + "backupQuantity", "0");
        }
        opts.setProperty(I2PClient.PROP_SIGTYPE, "EdDSA_SHA512_Ed25519");
        opts.setProperty("i2cp.leaseSetType", "3");
        opts.setProperty("i2cp.leaseSetEncType", "4");
        opts.setProperty("shouldBundleReplyInfo", "true");
        opts.setProperty("i2p.streaming.writeTimeout", "10000");
        // A single destination serves three consecutive torrents, including
        // reconnects after magnet metadata and per-torrent unannounces.
        opts.setProperty("i2p.streaming.maxConnsPerMinute", "24");
        opts.setProperty("i2p.streaming.maxTotalConnsPerMinute", "48");
        opts.setProperty("i2p.streaming.maxConnsPerHour", "96");
        return opts;
    }

    private record ManagerHandle(SnarkManager manager) implements AutoCloseable {
        @Override
        public void close() {
            // The directory monitor was never started. Shut down the
            // transfers and I2CP session independently of that monitor.
            if (manager != null)
                manager.stopAllTorrents(true);
        }
    }

    private ManagerHandle openPeer(String role, char implementation) throws Exception {
        if (implementation == 'N')
            return new ManagerHandle(null);
        // Embed the manager without a directory monitor. Only explicit
        // addTorrent/addMagnet calls below may admit a transfer.
        var manager = new SnarkManager(I2PAppContext.getGlobalContext(), "/" + role, role);
        require(Files.isSameFile(root.resolve(role), manager.getDataDir().toPath()));
        // Apply both bandwidth caps in the actual manager (512 KB/s) and
        // disable autostart, public discovery, ratings and comments before
        // opening the local I2CP session.
        manager.updateConfig(null, false, false, false, null, null, null, null, null,
                null, null, null, "", null, "512", "512", false, false, null, null,
                false, false, null, false);
        var util = manager.util();
        util.setOpenTrackers(List.of());
        util.setUDPEnabled(false);
        // I2PSnarkUtil.connect() applies its own 2.14.1 LeaseSet preferences.
        util.setI2CPConfig("127.0.0.1", I2CP_PORT, options());
        require(!util.shouldUseOpenTrackers() && !util.shouldUseDHT() && util.getBackupTrackers().isEmpty());
        var peer = new ManagerHandle(manager);
        try {
            require(util.connect() && util.getDHT() == null);
            return peer;
        } catch (Exception failure) {
            peer.close();
            throw failure;
        }
    }

    private static Hash identity(SnarkManager peer) {
        return peer == null ? null : peer.util().getSocketManager().getSession().getMyDestination().calculateHash();
    }

    // The tracker learns native identities from authenticated I2P streams.
    // Bind Java roles to the exact independently opened Snark destinations.
    private static final class Swarm {
        final String name;
        final byte[] topic;
        final int piece;
        final SnarkManager seedManager;
        final SnarkManager sinkManager;
        volatile Hash seed;
        volatile Hash sink;
        volatile boolean registered;
        volatile boolean discovered;
        boolean stopped;
        boolean restarted;
        volatile boolean seedClosed;
        volatile boolean sinkClosed;

        Swarm(String name, byte[] topic, SnarkManager source, SnarkManager target) {
            this.name = name;
            this.topic = topic;
            seedManager = source;
            sinkManager = target;
            piece = name.equals("bundle") && source != null ? 131_072 : 262_144;
            seed = identity(source);
            sink = identity(target);
        }
    }

    private Map<String, String> readAnnounce(I2PSocket socket) throws IOException {
        require(socket.getLocalPort() == 80);
        socket.setReadTimeout(10_000);
        var input = socket.getInputStream();
        var header = new StringBuilder();
        long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(10);
        while (true) {
            require(header.length() < 8192 && end - System.nanoTime() > 0);
            int next = input.read();
            require(next == '\r' || next == '\n' || (next >= 32 && next <= 126));
            header.append((char) next);
            if (next == '\n' && header.length() >= 4
                    && header.substring(header.length() - 4).equals("\r\n\r\n"))
                break;
        }
        String[] lines = header.toString().split("\r\n");
        require(lines.length >= 2 && lines[0].startsWith("GET /announce?")
                && lines[0].endsWith(" HTTP/1.1"));
        boolean host = false;
        for (int i = 1; i < lines.length; ++i) {
            if (lines[i].regionMatches(true, 0, "Host:", 0, 5)) {
                require(!host && lines[i].substring(5).strip().equals(trackerHost));
                host = true;
            }
        }
        require(host);
        String query = lines[0].substring("GET /announce?".length(), lines[0].length() - " HTTP/1.1".length());
        var values = new HashMap<String, String>();
        for (String pair : query.split("&", -1)) {
            int split = pair.indexOf('=');
            require(split > 0 && values.size() < 16);
            String value = URLDecoder.decode(pair.substring(split + 1), StandardCharsets.ISO_8859_1);
            require(values.putIfAbsent(pair.substring(0, split), value) == null);
        }
        require("6881".equals(values.get("port")) && "1".equals(values.get("compact"))
                && values.getOrDefault("info_hash", "").length() == 20
                && values.getOrDefault("peer_id", "").length() == 20
                && (socket.getPeerDestination().toBase64() + ".i2p").equals(values.get("ip")));
        return values;
    }

    private void reply(I2PSocket socket) throws IOException {
        var values = readAnnounce(socket);
        byte[] topic = values.get("info_hash").getBytes(StandardCharsets.ISO_8859_1);
        var swarm = swarms.get(HexFormat.of().formatHex(topic));
        require(swarm != null);
        Hash remote = socket.getPeerDestination().calculateHash();
        String event = values.getOrDefault("event", "");
        String left = values.get("left");
        require(!remote.toBase32().equals(trackerHost) && List.of("", "started", "completed", "stopped").contains(event));
        require(left != null && left.matches("0|[1-9][0-9]{0,6}") && Integer.parseInt(left) <= SIZE);
        boolean stop = "stopped".equals(event);
        if (("completed".equals(event) || stop) && !"0".equals(left))
            throw new IOException("terminal-announce name=" + swarm.name + " event=" + event
                    + " left=" + left);
        boolean first = !swarm.registered;
        if (first) {
            // Native promotion of an already complete payload can queue the
            // completed announce while initial discovery is being released.
            boolean leftZero = "0".equals(left);
            boolean eventOk = "started".equals(event)
                    || (swarm.seed == null && "completed".equals(event));
            boolean seedOk = swarm.seed == null || remote.equals(swarm.seed);
            boolean sinkOk = !remote.equals(swarm.sink);
            if (!(leftZero && eventOk && seedOk && sinkOk))
                throw new IOException("first-announce left=" + left + " event="
                        + (event.isEmpty() ? "none" : event) + " leftZero=" + leftZero
                        + " eventOk=" + eventOk + " seedOk=" + seedOk + " sinkOk=" + sinkOk);
            if (seedIdentity != null && !seedIdentity.equals(remote))
                throw new IOException("seed-identity mismatch");
            seedIdentity = swarm.seed = remote;
        }
        boolean fetch = !remote.equals(swarm.seed);
        if (fetch) {
            require(swarm.sink == null || remote.equals(swarm.sink));
            if (!swarm.discovered) {
                requireSignal(swarm.name + ".fetch");
                require("started".equals(event) && values.getOrDefault("numwant", "").matches("[1-9][0-9]{0,2}"));
                String expectedLeft = swarm.name.equals("metadata") ? "1" : Integer.toString(SIZE);
                if (!expectedLeft.equals(left))
                    throw new IOException("initial-announce name=" + swarm.name + " left=" + left
                            + " expected=" + expectedLeft);
                require(sinkIdentity == null || sinkIdentity.equals(remote));
                sinkIdentity = swarm.sink = remote;
            }
        } else {
            require("0".equals(left));
        }
        boolean pause = fetch && swarm.name.equals("bundle") && stop && !swarm.stopped;
        if (stop)
            requireSignal(pause ? "bundle.pause" : swarm.name + ".finish");
        boolean repair = fetch && swarm.name.equals("bundle") && swarm.stopped && !swarm.restarted && !stop;
        if (repair) {
            requireSignal("bundle.damaged");
            require("started".equals(event) && Integer.toString(swarm.piece).equals(left)
                    && values.getOrDefault("numwant", "").matches("[1-9][0-9]{0,2}"));
        }
        byte[] peers = fetch && !stop && !"0".equals(left) ? swarm.seed.getData() : new byte[0];
        byte[] prefix = ("d8:completei1e10:incompletei" + (fetch ? 1 : 0)
                + "e8:intervali900e5:peers" + peers.length + ":").getBytes(StandardCharsets.US_ASCII);
        var out = socket.getOutputStream();
        out.write(("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                + (prefix.length + peers.length + 1) + "\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        out.write(prefix);
        out.write(peers);
        out.write('e');
        out.flush();
        // A flush alone can race the receiver's next announce. Native
        // releases the outstanding request before closing its stream.
        // Both readers know the exact response length and close first.
        if (stop)
            require(socket.getInputStream().read() == -1);
        if (first) {
            swarm.registered = true;
            publish(swarm.name + ".registered", "1");
        } else if (fetch && !swarm.discovered) {
            swarm.discovered = true;
            publish(swarm.name + ".discovered", "1");
        } else if (pause) {
            swarm.stopped = true;
            publish("bundle.stopped", "1");
        } else if (repair) {
            swarm.restarted = true;
            publish("bundle.rediscovered", "1");
        } else if (stop) {
            if (fetch)
                swarm.sinkClosed = true;
            else
                swarm.seedClosed = true;
        }
    }

    private void serve(I2PSocketManager tracker) {
        try {
            var server = tracker.getServerSocket();
            server.setSoTimeout(1000);
            listening = true;
            int requests = 0;
            while (!closing) {
                I2PSocket socket;
                try {
                    socket = server.accept();
                } catch (SocketTimeoutException idle) {
                    continue;
                }
                try (socket) {
                    require(socket != null && ++requests <= 96);
                    reply(socket);
                }
            }
        } catch (Throwable failure) {
            trackerFailure = failure;
            recordFailure(failure);
            trackerFailed = true;
        }
    }

    private void requireMetainfo(Swarm swarm, MetaInfo info) throws IOException {
        require(announce.equals(info.getAnnounce()) && info.getWebSeedURLs() == null
                && (info.getAnnounceList() == null || info.getAnnounceList().equals(List.of(List.of(announce))))
                && Arrays.equals(info.getInfoHash(), swarm.topic) && swarm.name.equals(info.getName())
                && info.getTotalLength() == SIZE && info.getPieceLength(0) == swarm.piece
                && info.isPrivate() != swarm.name.equals("metadata"));
    }

    private Snark start(Swarm swarm, SnarkManager manager, boolean source) throws Throwable {
        if (manager == null)
            return null;
        var data = manager.getDataDir().toPath();
        Path target = data.resolve(swarm.name);
        Path output = data.resolve(swarm.name + ".torrent");
        require(Files.notExists(output, LinkOption.NOFOLLOW_LINKS));
        if (!source)
            require(Files.notExists(target, LinkOption.NOFOLLOW_LINKS));
        Snark transfer;
        if (!source && swarm.name.equals("metadata")) {
            var magnet = new MagnetURI(manager.util(), "magnet:?xt=urn:btih:"
                    + HexFormat.of().formatHex(swarm.topic) + "&tr=" + announce);
            require(List.of(announce).equals(magnet.getTrackerURLs()));
            transfer = manager.addMagnet(magnet, false, false, data.toFile(), null);
            require(transfer != null && transfer.getMetaInfo() == null && transfer.getStorage() == null);
        } else {
            MetaInfo info;
            if (source && swarm.name.equals("bundle")) {
                try (var creator = new Storage(manager.util(), target.toFile(), announce, null, null, true, null)) {
                    info = creator.getMetaInfo();
                }
            } else {
                Path input = source ? root.resolve(swarm.name + "-input.torrent")
                        : root.resolve("seed").resolve(swarm.name + ".torrent");
                info = new MetaInfo(new ByteArrayInputStream(InteropIsolation.readFixtureFile(input, 8192)));
            }
            requireMetainfo(swarm, info);
            require(manager.addTorrent(info, null, output.toString(), target.toFile(), true));
            transfer = manager.getTorrentByInfoHash(swarm.topic);
            require(transfer != null && transfer.getStorage().complete() == source);
            if (source)
                require(!transfer.getStorage().recheck() && transfer.getStorage().complete());
            else
                require(transfer.getStorage().getBitField().count() == 0);
        }
        require(transfer.isStopped() && Arrays.equals(transfer.getInfoHash(), swarm.topic));
        transfer.startTorrent();
        require(!transfer.isStopped());
        return transfer;
    }

    private Snark replaceReceiver(Swarm swarm, SnarkManager manager, Snark old) throws Throwable {
        require(manager != null && old != null);
        var data = manager.getDataDir().toPath();
        Path target = data.resolve(swarm.name);
        Path saved = data.resolve(swarm.name + ".torrent");
        String savedName = saved.toFile().getCanonicalPath();
        require(Files.isRegularFile(saved, LinkOption.NOFOLLOW_LINKS));
        // Parse the saved metainfo before removing the stopped receiver.
        MetaInfo info = new MetaInfo(new ByteArrayInputStream(InteropIsolation.readFixtureFile(saved, 8192)));
        requireMetainfo(swarm, info);
        require(old.isStopped() && Arrays.equals(old.getInfoHash(), swarm.topic));
        // Remove every manager index and status entry for the old receiver,
        // then recreate the canonical saved .torrent and Snark.
        manager.stopTorrent(old, true);
        require(manager.getTorrentByInfoHash(swarm.topic) == null
                && manager.getTorrent(savedName) == null);
        require(Files.isRegularFile(saved, LinkOption.NOFOLLOW_LINKS));
        Files.delete(saved);
        require(manager.addTorrent(info, null, savedName, target.toFile(), true));
        Snark fresh = manager.getTorrentByInfoHash(swarm.topic);
        require(fresh != null && fresh != old && fresh.getStorage() != null
                && fresh.isStopped() && !fresh.isChecking()
                && manager.getTorrent(savedName) == fresh
                && Arrays.equals(fresh.getInfoHash(), swarm.topic)
                && !Arrays.equals(fresh.getID(), old.getID()));
        requireMetainfo(swarm, fresh.getMetaInfo());
        // The manager keeps the same destination, preserving the tracker
        // role binding, while the fresh Snark has a new peer id and fresh
        // coordinator, tracker and storage state.
        require(identity(manager).equals(swarm.sink));
        return fresh;
    }

    private static boolean transferred(Snark transfer, boolean seed, long minimum) {
        return transfer == null || (!transfer.isStopped() && transfer.getStorage() != null
                && !transfer.isChecking() && transfer.getStorage().complete()
                && (seed ? transfer.getUploaded() : transfer.getDownloaded()) >= minimum);
    }

    private static void recheck(Snark transfer, Swarm swarm) throws IOException {
        if (transfer == null)
            return;
        transfer.stopTorrent();
        try (var storage = transfer.getStorage()) {
            require(transfer.isStopped() && !storage.recheck() && storage.complete()
                    && storage.getBitField().count() == transfer.getPieces()
                    && Arrays.equals(transfer.getMetaInfo().getInfoHash(), swarm.topic));
        }
    }

    private record Traffic(long uploaded, long downloaded) {
    }

    // Pinned 2.14.1 SyntheticREDQueue can retain an over-limit burst estimate
    // across a quiet phase and delay automatic unchoking. Reset the estimator
    // between fixtures and after each baseline while keeping both 512 KB/s caps.
    private static void clearBandwidth(SnarkManager manager) {
        if (manager != null && manager.getBandwidthListener() instanceof BandwidthManager bandwidth)
            bandwidth.clear();
    }

    private static void resetBandwidth(SnarkManager source, SnarkManager target) {
        clearBandwidth(source);
        clearBandwidth(target);
    }

    // Pinned 2.14.1 PeerState drops its request pipeline to zero when the
    // estimated rate briefly exceeds 1.3 times the cap, and has no timer to
    // restart it once the transfer becomes idle. Resend outstanding requests
    // and refill the pipeline through the private PeerState.request(boolean)
    // entry point after byte progress stalls.
    private static final Field PEER_STATE = peerStateField();
    private static final Method PEER_STATE_REQUEST = peerStateRequestMethod();
    private static final Field SNARK_COORDINATOR = snarkCoordinatorField();
    private static final Method COORDINATOR_ADD_PEER = coordinatorAddPeerMethod();

    private static Field peerStateField() {
        try {
            Field state = org.klomp.snark.Peer.class.getDeclaredField("state");
            state.setAccessible(true);
            return state;
        } catch (ReflectiveOperationException unavailable) {
            throw new ExceptionInInitializerError(unavailable);
        }
    }

    private static Method peerStateRequestMethod() {
        try {
            Method request = Class.forName("org.klomp.snark.PeerState")
                    .getDeclaredMethod("request", boolean.class);
            request.setAccessible(true);
            return request;
        } catch (ReflectiveOperationException unavailable) {
            throw new ExceptionInInitializerError(unavailable);
        }
    }

    private static void retryStalledRequests(Snark transfer) {
        if (transfer == null)
            return;
        for (Peer peer : transfer.getPeerList()) {
            try {
                Object state = PEER_STATE.get(peer);
                if (state != null)
                    PEER_STATE_REQUEST.invoke(state, true);
            } catch (ReflectiveOperationException ignored) {
            }
        }
    }

    private static Field snarkCoordinatorField() {
        try {
            Field coordinator = Snark.class.getDeclaredField("coordinator");
            coordinator.setAccessible(true);
            return coordinator;
        } catch (ReflectiveOperationException unavailable) {
            throw new ExceptionInInitializerError(unavailable);
        }
    }

    private static Method coordinatorAddPeerMethod() {
        try {
            Method addPeer = Class.forName("org.klomp.snark.PeerCoordinator")
                    .getDeclaredMethod("addPeer", Peer.class);
            addPeer.setAccessible(true);
            return addPeer;
        } catch (ReflectiveOperationException unavailable) {
            throw new ExceptionInInitializerError(unavailable);
        }
    }

    // The pinned tracker floors announces at 15 minutes, so a lost Java
    // peer cannot recover through the tracker inside one fixture. Re-add
    // the destination recorded by the tracker through the same coordinator
    // path the tracker uses when a stalled transfer has no peers.
    private void reconnectJavaPeer(Snark transfer, SnarkManager manager, Hash remote) {
        if (transfer == null || manager == null || remote == null
                || transfer.isStopped() || transfer.isChecking()
                || !transfer.getPeerList().isEmpty())
            return;
        try {
            Object coordinator = SNARK_COORDINATOR.get(transfer);
            if (coordinator == null)
                return;
            Peer peer = new Peer(new PeerID(remote.getData(), manager.util()),
                    transfer.getID(), transfer.getInfoHash(), transfer.getMetaInfo());
            if (Boolean.TRUE.equals(COORDINATOR_ADD_PEER.invoke(coordinator, peer)))
                clearBandwidth(manager);
        } catch (ReflectiveOperationException | InvalidBEncodingException ignored) {
        }
    }

    private Traffic measure(String marker, Swarm swarm, Snark seed, Snark sink, long up, long down) throws Exception {
        return measure(marker, swarm, seed, sink, up, down, 390, 0);
    }

    private static String peerState(Snark transfer) {
        if (transfer == null)
            return "none";
        int interested = 0, interesting = 0, choking = 0, choked = 0, complete = 0;
        long uploaded = 0, downloaded = 0;
        for (var peer : transfer.getPeerList()) {
            if (peer.isInterested())
                ++interested;
            if (peer.isInteresting())
                ++interesting;
            if (peer.isChoking())
                ++choking;
            if (peer.isChoked())
                ++choked;
            if (peer.isCompleted())
                ++complete;
            uploaded += peer.getUploaded();
            downloaded += peer.getDownloaded();
        }
        return "up=" + transfer.getUploaded() + " down=" + transfer.getDownloaded()
                + " peers=" + transfer.getPeerList().size()
                + " interested=" + interested + " interesting=" + interesting
                + " choking=" + choking + " choked=" + choked + " complete=" + complete
                + " peerUp=" + uploaded + " peerDown=" + downloaded
                + " stopped=" + transfer.isStopped() + " checking=" + transfer.isChecking();
    }

    private Traffic measure(String marker, Swarm swarm, Snark seed, Snark sink, long up, long down,
            long timeoutSeconds, long sinkBase) throws Exception {
        long downDelta = down - sinkBase;
        require(downDelta >= 0);
        long localDeadline = timeoutSeconds > 0
                ? System.nanoTime() + TimeUnit.SECONDS.toNanos(timeoutSeconds) : Long.MAX_VALUE;
        long lastProgress = -1;
        long lastProgressAt = System.nanoTime();
        long lastReconnectAt = -1;
        while (!(transferred(seed, true, up) && transferred(sink, false, downDelta))) {
            require(!trackerFailed && deadline - System.nanoTime() > 0);
            long now = System.nanoTime();
            if (now >= localDeadline) {
                String storageState = sink == null || sink.getStorage() == null ? "none"
                        : "complete=" + sink.getStorage().complete()
                        + " bitfield=" + sink.getStorage().getBitField().count()
                        + " pieces=" + sink.getPieces();
                throw new IOException("measure-timeout marker=" + marker
                        + " upTarget=" + up + " downTarget=" + down
                        + " seed[" + peerState(seed) + "]"
                        + " sink[" + peerState(sink) + "]"
                        + " storage=" + storageState);
            }
            long progress = (seed == null ? 0 : seed.getUploaded() + seed.getDownloaded())
                    + (sink == null ? 0 : sink.getUploaded() + sink.getDownloaded());
            if (progress != lastProgress) {
                lastProgress = progress;
                lastProgressAt = now;
            } else if (now - lastProgressAt >= TimeUnit.SECONDS.toNanos(10)) {
                retryStalledRequests(seed);
                retryStalledRequests(sink);
                // Wait for the receiver's initial tracker announce before any
                // direct reconnect; otherwise a fast outbound peer can change
                // the announced left count before discovery completes.
                if (swarm.discovered
                        && (lastReconnectAt < 0 || now - lastReconnectAt >= TimeUnit.SECONDS.toNanos(10))) {
                    // One initiator avoids crossed parallel retries in JJ;
                    // the Java receiver drives reconnects, or the Java seed
                    // when the receiver is native.
                    if (swarm.sinkManager != null)
                        reconnectJavaPeer(sink, swarm.sinkManager, swarm.seed);
                    else
                        reconnectJavaPeer(seed, swarm.seedManager, swarm.sink);
                    lastReconnectAt = now;
                }
                lastProgressAt = now;
            }
            Thread.sleep(100);
        }
        require(!trackerFailed && deadline - System.nanoTime() > 0);
        var counts = new Traffic(seed == null ? 0 : seed.getUploaded(),
                sink == null ? 0 : sinkBase + sink.getDownloaded());
        publish(marker, counts.uploaded() + " " + counts.downloaded());
        return counts;
    }

    private Snark repair(Swarm swarm, Snark seed, Snark sink, Traffic baseline,
            SnarkManager target) throws Throwable {
        // Only the stopped receiver's first byte of nested/b.bin changes.
        // The rejected piece must include the last seven bytes of a.bin.
        awaitFile("bundle.pause");
        recheck(sink, swarm);
        // Let the seeder observe the stopped receiver's closed stream
        // before the repaired peer reconnects; Java rejects a second
        // connection from a peer ID that is still present. This barrier
        // applies to JN as well, where only the Java seed is in-process.
        await(() -> seed == null || seed.getPeerList().isEmpty());
        publish("bundle.paused", "1");
        awaitFile("bundle.damaged");
        if (sink != null) {
            sink = replaceReceiver(swarm, target, sink);
            var storage = sink.getStorage();
            int shared = 1_048_583 / swarm.piece;
            require(sink.isStopped() && !storage.complete()
                    && storage.getBitField().count() == sink.getPieces() - 1
                    && !storage.getBitField().get(shared));
            // In 2.14.1 a recheck on an existing complete Storage can cache
            // completeness before lowering the piece counter, which makes
            // later writes open the files read-only. A fresh Storage created
            // from the saved .torrent after the damage starts with the missing
            // piece; a stable recheck confirms that state and keeps writes
            // writable without reusing the old receiver's Snark or tracker.
            require(!storage.recheck() && !storage.complete()
                    && storage.getBitField().count() == sink.getPieces() - 1
                    && !storage.getBitField().get(shared));
            // The fresh Snark has no TrackerClient yet and already owns the
            // saved metainfo; keep this explicit handoff as a static guard
            // before its first start.
            sink.replaceMetaInfo(sink.getMetaInfo());
            sink.startTorrent();
            require(!sink.isStopped());
        }
        awaitFile("bundle.rediscovered");
        measure("bundle.repaired", swarm, seed, sink, baseline.uploaded() + swarm.piece,
                baseline.downloaded() + swarm.piece, 180, baseline.downloaded());
        return sink;
    }

    private void exchange(String name, SnarkManager source, SnarkManager target) throws Throwable {
        awaitFile(name + ".topic");
        var hash = new String(InteropIsolation.readFixtureFile(root.resolve(name + ".topic"), 40),
                StandardCharsets.US_ASCII);
        require(hash.matches("[0-9a-f]{40}"));
        var swarm = new Swarm(name, HexFormat.of().parseHex(hash), source, target);
        require(swarms.putIfAbsent(hash, swarm) == null);
        publish(name + ".armed", "1");
        resetBandwidth(source, target);
        var seed = start(swarm, source, true);
        awaitFile(name + ".fetch");
        var sink = start(swarm, target, false);
        if (sink != null && name.equals("metadata")) {
            // gotMetaInfo() updates the manager's canonical filename index
            // only after it has closed the newly written torrent file.
            Snark receivedSink = sink;
            String saved = root.resolve("sink").resolve(name + ".torrent").toString();
            await(() -> target.getTorrent(saved) == receivedSink);
            require(sink.getMetaInfo() != null && sink.getStorage() != null);
            MetaInfo received = sink.getMetaInfo();
            require(Arrays.equals(received.getInfoHash(), swarm.topic) && name.equals(received.getName())
                    && received.getTotalLength() == SIZE && received.getPieceLength(0) == swarm.piece
                    && !received.isPrivate() && received.getWebSeedURLs() == null);
            publish("metadata.received", Integer.toString(received.getInfoBytesLength()));
        }
        var baseline = measure(name + ".traffic", swarm, seed, sink, SIZE, SIZE);
        resetBandwidth(source, target);
        if (name.equals("bundle"))
            sink = repair(swarm, seed, sink, baseline, target);
        awaitFile(name + ".finish");
        recheck(sink, swarm);
        recheck(seed, swarm);
        // Both clients unannounce asynchronously. Drain their streams
        // before tearing down the tracker or opening the next topic.
        await(() -> swarm.seedClosed && swarm.sinkClosed);
        publish(name + ".checked", "1");
    }

    private void run(String roles) throws Throwable {
        // A syntactically complete dictionary without a name must fail with
        // the pinned parser's typed rejection before any peer is started.
        try {
            new MetaInfo(new ByteArrayInputStream("d4:infodee".getBytes(StandardCharsets.US_ASCII)));
            throw new IOException("invalid metainfo accepted");
        } catch (InvalidBEncodingException expected) {
            publish("invalid-rejected", "1");
        }
        var tracker = I2PSocketManagerFactory.createManager("127.0.0.1", I2CP_PORT, options());
        require(tracker != null);
        var worker = new Thread(() -> serve(tracker), "snark-test-tracker");
        try {
            Hash address = tracker.getSession().getMyDestination().calculateHash();
            trackerHost = address.toBase32();
            announce = "http://" + trackerHost + "/announce";
            require(TrackerClient.isValidAnnounce(announce));
            worker.start();
            await(() -> listening);
            ManagerHandle sender = null, receiver = null;
            try {
                sender = openPeer("seed", roles.charAt(0));
                receiver = openPeer("sink", roles.charAt(1));
                var source = sender.manager();
                var target = receiver.manager();
                require(!address.equals(identity(source)) && !address.equals(identity(target))
                        && (source == null || !identity(source).equals(identity(target))));
                publish("tracker", trackerHost);
                for (String name : List.of("sample.bin", "bundle", "metadata"))
                    exchange(name, source, target);
                awaitFile("verified");
                requireSignal("verified");
            } catch (Throwable failure) {
                // Record the exchange failure before closing the peers;
                // a best-effort stop may issue a late tracker announce.
                recordFailure(failure);
                throw failure;
            } finally {
                if (receiver != null)
                    receiver.close();
                if (sender != null)
                    sender.close();
            }
        } finally {
            closing = true;
            try {
                worker.join(15_000);
            } finally {
                tracker.destroySocketManager();
            }
        }
        if (trackerFailure != null)
            throw trackerFailure;
        require(!worker.isAlive() && !trackerFailed && swarms.size() == 3);
        for (Swarm swarm : swarms.values()) {
            require(swarm.registered && swarm.discovered && !swarm.seed.equals(swarm.sink));
            if (swarm.name.equals("bundle"))
                require(swarm.stopped && swarm.restarted);
        }
        publish("complete", "1");
    }

    private synchronized void recordFailure(Throwable failure) {
        try {
            Path failurePath = root.resolve("failure");
            if (Files.exists(failurePath, LinkOption.NOFOLLOW_LINKS))
                return;
            var text = new StringBuilder(failure.getClass().getSimpleName());
            String detail = failure.getMessage();
            if (detail != null && !detail.isEmpty() && detail.length() <= 512
                    && detail.chars().allMatch(ch ->
                            (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                                    || (ch >= '0' && ch <= '9') || " _.:=,[]-".indexOf(ch) >= 0))
                text.append(" detail=").append(detail);
            StackTraceElement[] frames = failure.getStackTrace();
            for (int i = 0; i < Math.min(frames.length, 4); ++i) {
                StackTraceElement frame = frames[i];
                text.append(' ').append(frame.getClassName()).append('.')
                        .append(frame.getMethodName()).append(':').append(frame.getLineNumber());
            }
            Files.writeString(failurePath, text.toString(), StandardCharsets.US_ASCII);
        } catch (Throwable ignored) {
        }
    }

    public static void main(String[] args) {
        SnarkExchange exchange = null;
        try {
            InteropIsolation.requirePrivateNetwork();
            require(args.length == 3 && args[0].equals("--isolated-netid-42") && args[2].matches("[JN]{2}"));
            Path root = Path.of(args[1]).toAbsolutePath().normalize();
            require(root.getFileName().toString().equals("lab") && root.toRealPath().equals(root));
            InteropIsolation.requirePrivateDirectory(root);
            InteropIsolation.requirePrivateDirectory(root.resolve("seed"));
            InteropIsolation.requirePrivateDirectory(root.resolve("sink"));
            InteropIsolation.setStandaloneDirectories(root);
            InteropIsolation.prepareClientFiles(root);
            System.setProperty("time.disabled", "true");
            exchange = new SnarkExchange(root);
            exchange.run(args[2]);
            System.exit(0);
        } catch (Throwable failure) {
            // Router, tracker and peer exceptions can contain destination data.
            if (exchange != null)
                exchange.recordFailure(failure);
            System.exit(1);
        }
    }
}
