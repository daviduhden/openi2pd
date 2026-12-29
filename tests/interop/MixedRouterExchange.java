/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only mixed Java/native router harness.
 *
 * Three modes:
 *   server <root> <base> <ntcpPort> <udpPort> <i2cpPort>
 *   seed <sourceRouterInfo> <targetDataRoot>
 *   client <base> <clientRoot> <javaI2cpPort> <nativeI2cpPort>
 *
 * The server starts a real Java 2.14.1 router in an isolated private
 * network and writes a ready marker once router.info, router.keys.dat
 * and the I2CP listener exist. The seed mode copies a signed RouterInfo
 * into the canonical netDb shard of a target router. The client uses
 * Java I2CP clients against both routers and requires bidirectional
 * application payload delivery. It does not read credentials, start a
 * web console or contact the public network.
 */

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.Properties;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;
import net.i2p.client.I2PClient;
import net.i2p.client.I2PClientFactory;
import net.i2p.client.I2PSession;
import net.i2p.client.I2PSessionException;
import net.i2p.client.I2PSessionListener;
import net.i2p.crypto.SigType;
import net.i2p.data.DataHelper;
import net.i2p.data.Destination;
import net.i2p.data.router.RouterInfo;
import net.i2p.router.Router;

public final class MixedRouterExchange {
    private static final int NETWORK_ID = 42;

    private static void require(boolean condition, String phase) {
        if (!condition)
            throw new IllegalStateException(phase);
    }

    private static Properties baseProperties(Path root, Path base) {
        var props = new Properties();
        props.setProperty("i2p.dir.base", base.toString());
        props.setProperty("i2p.dir.config", root.toString());
        props.setProperty("i2p.dir.router", root.toString());
        props.setProperty("i2p.dir.app", root.toString());
        props.setProperty("i2p.dir.log", root.toString());
        props.setProperty("i2p.dir.pid", root.toString());
        props.setProperty("router.configLocation", root.resolve("router.config").toString());
        props.setProperty("router.clientConfigFile", root.resolve("clients.config").toString());
        props.setProperty("router.networkDatabase.dbDir", "/netDb");
        props.setProperty("router.info.location", "/router.info");
        props.setProperty("router.keys.location", "/router.keys");
        props.setProperty("router.keyBackupDir", "/keyBackup");
        props.setProperty("router.profileDir", "/peerProfiles");
        props.setProperty("router.sessionKeys.location", "/sessionKeys.dat");
        props.setProperty("router.tunnelPoolFile", "/tunnelPool.dat");
        props.setProperty("router.pingFile", root.resolve("router.ping").toString());
        props.setProperty("router.networkID", Integer.toString(NETWORK_ID));
        props.setProperty("router.floodfillParticipant", "true");
        props.setProperty("router.hideFloodfillParticipant", "false");
        props.setProperty("router.reseedDisable", "true");
        // A private network ID alone does not disable host discovery
        // or time synchronization. Apply this on every router start.
        props.setProperty("time.disabled", "true");
        props.setProperty("i2np.upnp.enable", "false");
        // The reference installer resource blocklist includes the bogon
        // 127.0.0.0/8 range; disable it for this isolated loopback test.
        props.setProperty("router.blocklist.enable", "false");
        props.setProperty("router.rejectStartupTime", "0");
        // Isolated loopback has no third router for a SSU2 peer test. Keep
        // the Java router reachable instead of letting it demote itself to
        // firewalled and withdraw its published transport addresses.
        props.setProperty("i2np.udp.status", "ok");
        // The native tunnel pool defaults to high-bandwidth peer selection.
        // Advertise the Java test router as high bandwidth so the sole peer
        // remains selectable in an isolated two-router network.
        props.setProperty("router.forceBandwidthClass", "X");
        props.setProperty("i2np.allowLocal", "true");
        props.setProperty("i2np.ntcp.hostname", "127.0.0.1");
        props.setProperty("i2np.udp.host", "127.0.0.1");
        props.setProperty("i2np.ntcp.ipv6", "disable");
        props.setProperty("i2np.udp.ipv6", "disable");
        props.setProperty("i2cp.hostname", "127.0.0.1");
        return props;
    }

    private static Properties loadRouterProperties(
            Path root, Path base, int ntcpPort, int udpPort, int i2cpPort) throws IOException {
        var props = new Properties();
        var config = root.resolve("router.config");
        if (Files.isRegularFile(config)) {
            try (var input = new FileInputStream(config.toFile())) {
                DataHelper.loadProps(props, input);
            }
        }
        props.putAll(baseProperties(root, base));
        props.setProperty("i2np.ntcp.port", Integer.toString(ntcpPort));
        props.setProperty("i2np.udp.port", Integer.toString(udpPort));
        props.setProperty("i2np.udp.internalPort", Integer.toString(udpPort));
        props.setProperty("i2cp.port", Integer.toString(i2cpPort));
        return props;
    }

    private static void installSystemProperties(Properties props) {
        for (var name : props.stringPropertyNames())
            if (name.startsWith("i2p.dir.") || name.equals("router.configLocation")
                    || name.equals("router.pingFile"))
                System.setProperty(name, props.getProperty(name));
        System.setProperty("I2P_DISABLE_OUTPUT_OVERRIDE", "true");
    }

    private static RouterInfo readRouterInfo(Path path) throws Exception {
        var info = new RouterInfo();
        try (var input = new FileInputStream(path.toFile())) {
            info.readBytes(input);
        }
        require(info.verifySignature(), "RouterInfo signature");
        require(info.getIdentity() != null && info.getIdentity().calculateHash() != null,
                "RouterInfo identity");
        return info;
    }

    private static boolean hasPublishedTransport(RouterInfo info, String style, int port) {
        for (var address : info.getAddresses())
            if (style.equals(address.getTransportStyle()) && address.getPort() == port
                    && address.getIP() != null && address.getHost() != null)
                return true;
        return false;
    }

    private static String describeTransports(RouterInfo info) {
        var text = new StringBuilder();
        for (var address : info.getAddresses()) {
            if (text.length() > 0)
                text.append(',');
            text.append(address.getTransportStyle())
                    .append(':')
                    .append(address.getHost())
                    .append(':')
                    .append(address.getPort());
        }
        return text.toString();
    }

    private static void runServer(String[] args) throws Exception {
        require(args.length == 6, "server arguments");
        var root = Path.of(args[1]).toAbsolutePath().normalize();
        var base = Path.of(args[2]).toAbsolutePath().normalize();
        int ntcpPort = Integer.parseInt(args[3]);
        int udpPort = Integer.parseInt(args[4]);
        int i2cpPort = Integer.parseInt(args[5]);
        Files.createDirectories(root);
        Files.writeString(root.resolve("hosts.txt"), "");
        if (!Files.exists(root.resolve("clients.config")))
            Files.writeString(root.resolve("clients.config"), "");
        var config = root.resolve("router.config");
        var props = loadRouterProperties(root, base, ntcpPort, udpPort, i2cpPort);
        DataHelper.storeProps(props, config.toFile());
        installSystemProperties(props);
        var router = new Router(config.toString(), props);
        router.setKillVMOnEnd(false);
        // runRouter() queues the startup job and returns; the router's own
        // non-daemon threads keep the process alive while we wait for it.
        router.runRouter();
        var infoPath = root.resolve("router.info");
        var keysPath = root.resolve("router.keys.dat");
        var ready = root.resolve("ready");
        // Do not probe the NTCP2 listener with a TCP connect/close: Java's
        // EventPumper counts the resulting EOF as a blocked inbound IP for
        // 43 minutes. Wait for the router's own service state instead.
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(120);
        while (System.nanoTime() < deadline) {
            RouterInfo parsed = null;
            try {
                if (Files.isRegularFile(infoPath) && Files.size(infoPath) > 0) {
                    RouterInfo memory = router.getRouterInfo();
                    parsed = memory != null ? memory : readRouterInfo(infoPath);
                }
            } catch (Exception malformed) {
                // RouterInfo may be mid-rebuild; retry until the deadline.
            }
            boolean servicesStarted = router.getContext().commSystem().isRunning()
                    && router.getContext().clientManager().isAlive();
            if (servicesStarted && parsed != null && Files.isRegularFile(keysPath)
                    && Files.size(keysPath) > 0 && parsed.getNetworkId() == NETWORK_ID
                    && parsed.getAddresses() != null
                    && hasPublishedTransport(parsed, "NTCP2", ntcpPort)
                    && hasPublishedTransport(parsed, "SSU2", udpPort)) {
                // Bind before publishing readiness. HELLO never creates an I2CP session.
                var bridge = new net.i2p.sam.SAMBridge(router.getContext(), null,
                        new String[] { root.resolve("sam.keys").toString(), "127.0.0.1", "28657" });
                bridge.startup();
                Files.writeString(ready, parsed.getIdentity().calculateHash().toBase64() + "\n");
                System.out.println("ROUTER_READY " + parsed.getIdentity().calculateHash().toBase64()
                        + " " + describeTransports(parsed) + " caps=" + parsed.getCapabilities());
                System.out.flush();
                break;
            }
            Thread.sleep(500);
        }
        if (!Files.isRegularFile(ready))
            throw new IllegalStateException("Java router did not become ready");
        // Stay alive until the supervisor stops the process; the Router
        // shutdown hook performs an orderly close on SIGTERM.
        while (true)
            Thread.sleep(1000);
    }

    private static void runSeed(String[] args) throws Exception {
        require(args.length == 3, "seed arguments");
        var source = Path.of(args[1]).toAbsolutePath().normalize();
        var targetRoot = Path.of(args[2]).toAbsolutePath().normalize();
        // Keep the seed JVM away from the user's default profile.
        System.setProperty("i2p.dir.base", targetRoot.toString());
        System.setProperty("i2p.dir.config", targetRoot.toString());
        System.setProperty("i2p.dir.router", targetRoot.toString());
        System.setProperty("i2p.dir.app", targetRoot.toString());
        System.setProperty("i2p.dir.log", targetRoot.toString());
        System.setProperty("I2P_DISABLE_OUTPUT_OVERRIDE", "true");
        var info = readRouterInfo(source);
        String b64 = info.getIdentity().calculateHash().toBase64();
        var shard = targetRoot.resolve("netDb").resolve("r" + b64.charAt(0));
        Files.createDirectories(shard);
        Files.copy(source, shard.resolve("routerInfo-" + b64 + ".dat"),
                StandardCopyOption.REPLACE_EXISTING);
        System.out.println("SEEDED " + b64 + " caps=" + info.getCapabilities()
                + " addresses=" + describeTransports(info));
    }

    private static Properties sessionOptions(int port) {
        var props = new Properties();
        props.setProperty(I2PClient.PROP_TCP_HOST, "127.0.0.1");
        props.setProperty(I2PClient.PROP_TCP_PORT, Integer.toString(port));
        props.setProperty(I2PClient.PROP_FAST_RECEIVE, "true");
        props.setProperty(I2PClient.PROP_RELIABILITY, I2PClient.PROP_RELIABILITY_BEST_EFFORT);
        props.setProperty("i2cp.leaseSetType", "3");
        props.setProperty("i2p.streaming.profile", "2");
        props.setProperty("i2cp.leaseSetEncType", "4");
        props.setProperty("inbound.length", "1");
        props.setProperty("outbound.length", "1");
        props.setProperty("inbound.lengthVariance", "0");
        props.setProperty("outbound.lengthVariance", "0");
        props.setProperty("inbound.quantity", "1");
        props.setProperty("outbound.quantity", "1");
        return props;
    }

    private static final class Receiver implements I2PSessionListener {
        final CountDownLatch received = new CountDownLatch(1);
        final AtomicReference<byte[]> payload = new AtomicReference<>();
        final AtomicReference<Throwable> failure = new AtomicReference<>();

        @Override
        public void messageAvailable(I2PSession session, int msgId, long size) {
            try {
                byte[] data = session.receiveMessage(msgId);
                if (data == null)
                    throw new IOException("null payload");
                payload.set(data);
                received.countDown();
            } catch (Throwable error) {
                failure.compareAndSet(null, error);
                received.countDown();
            }
        }

        @Override
        public void reportAbuse(I2PSession session, int severity) {
        }

        @Override
        public void disconnected(I2PSession session) {
        }

        @Override
        public void errorOccurred(I2PSession session, String message, Throwable error) {
            failure.compareAndSet(null, error != null ? error : new IOException(message));
            received.countDown();
        }
    }

    private static final class Connected {
        final I2PSession session;
        final Destination destination;
        final Receiver receiver;

        Connected(I2PSession session, Destination destination, Receiver receiver) {
            this.session = session;
            this.destination = destination;
            this.receiver = receiver;
        }
    }

    private static long remainingNanos(long deadlineNanos) {
        return Math.max(0L, deadlineNanos - System.nanoTime());
    }

    private static long remainingSeconds(long deadlineNanos, long capSeconds) {
        long seconds = TimeUnit.NANOSECONDS.toSeconds(remainingNanos(deadlineNanos));
        return Math.max(1L, Math.min(capSeconds, seconds));
    }

    private static I2PSession connectWithin(I2PSession session, long deadlineNanos)
            throws Exception {
        ExecutorService executor = Executors.newSingleThreadExecutor(runnable -> {
            var thread = new Thread(runnable, "MixedClientConnect");
            thread.setDaemon(true);
            return thread;
        });
        Future<?> future = executor.submit(() -> {
            session.connect();
            return null;
        });
        try {
            future.get(remainingSeconds(deadlineNanos, 60), TimeUnit.SECONDS);
            return session;
        } catch (TimeoutException timeout) {
            future.cancel(true);
            try {
                session.destroySession();
            } catch (Throwable ignored) {
            }
            throw new I2PSessionException("I2CP connect deadline exceeded");
        } catch (ExecutionException failure) {
            future.cancel(true);
            try {
                session.destroySession();
            } catch (Throwable ignored) {
            }
            throw new I2PSessionException("I2CP connect failed", failure.getCause());
        } finally {
            executor.shutdownNow();
        }
    }

    private static Connected openSession(int port, String label, long overallDeadline)
            throws Exception {
        I2PClient client = I2PClientFactory.createClient();
        Exception lastFailure = null;
        while (System.nanoTime() < overallDeadline) {
            I2PSession session = null;
            try {
                var keys = new ByteArrayOutputStream();
                Destination destination =
                        client.createDestination(keys, SigType.EdDSA_SHA512_Ed25519);
                session = client.createSession(
                        new ByteArrayInputStream(keys.toByteArray()), sessionOptions(port));
                var receiver = new Receiver();
                session.addSessionListener(receiver, I2PSession.PROTO_ANY, I2PSession.PORT_ANY);
                connectWithin(session, overallDeadline);
                System.out.println(label + " I2CP session connected "
                        + session.getMyDestination().calculateHash().toBase64());
                return new Connected(session, destination, receiver);
            } catch (Exception failure) {
                lastFailure = failure;
                if (session != null) {
                    try {
                        session.destroySession();
                    } catch (Throwable ignored) {
                    }
                }
                Thread.sleep(1500);
            }
        }
        throw new IllegalStateException("no " + label + " session before deadline", lastFailure);
    }

    private static void runClient(String[] args) throws Exception {
        require(args.length == 5, "client arguments");
        var base = Path.of(args[1]).toAbsolutePath().normalize();
        var root = Path.of(args[2]).toAbsolutePath().normalize();
        int javaPort = Integer.parseInt(args[3]);
        int nativePort = Integer.parseInt(args[4]);
        Files.createDirectories(root);
        System.setProperty("i2p.dir.base", base.toString());
        System.setProperty("i2p.dir.config", root.toString());
        System.setProperty("i2p.dir.router", root.toString());
        System.setProperty("i2p.dir.app", root.toString());
        System.setProperty("i2p.dir.log", root.toString());
        System.setProperty("I2P_DISABLE_OUTPUT_OVERRIDE", "true");
        long overallDeadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(360);
        Connected javaSession = null;
        Connected nativeSession = null;
        try {
            // Java router session destination is reached from the native
            // router; native session destination is reached from Java.
            nativeSession = openSession(nativePort, "native-router", overallDeadline);
            javaSession = openSession(javaPort, "java-router", overallDeadline);
            final Connected javaPeer = javaSession;
            final Connected nativePeer = nativeSession;
            var toNative =
                    "openi2pd-mixed-java-to-native-0123456789".getBytes(StandardCharsets.UTF_8);
            var toJava =
                    "openi2pd-mixed-native-to-java-9876543210".getBytes(StandardCharsets.UTF_8);
            final long exchangeDeadline = overallDeadline;
            final AtomicReference<Throwable> lastSendFailure = new AtomicReference<>();
            var sendThread = new Thread(() -> {
                try {
                    // Separate directions are sent from both ends within one
                    // absolute exchange deadline.
                    while (System.nanoTime() < exchangeDeadline
                            && (nativePeer.receiver.received.getCount() > 0
                                    || javaPeer.receiver.received.getCount() > 0)) {
                        if (javaPeer.receiver.failure.get() != null)
                            throw new IllegalStateException(
                                    "java destination error", javaPeer.receiver.failure.get());
                        if (nativePeer.receiver.failure.get() != null)
                            throw new IllegalStateException(
                                    "native destination error", nativePeer.receiver.failure.get());
                        try {
                            if (!javaPeer.session.sendMessage(nativePeer.destination, toNative,
                                        I2PSession.PROTO_DATAGRAM, 1234, 2345))
                                lastSendFailure.set(
                                        new IOException("Java I2CP send returned false"));
                        } catch (Throwable failure) {
                            lastSendFailure.set(failure);
                        }
                        try {
                            if (!nativePeer.session.sendMessage(javaPeer.destination, toJava,
                                        I2PSession.PROTO_DATAGRAM, 1234, 2345))
                                lastSendFailure.set(
                                        new IOException("native I2CP send returned false"));
                        } catch (Throwable failure) {
                            lastSendFailure.set(failure);
                        }
                        long pause = Math.min(1500L,
                                Math.max(1L,
                                        TimeUnit.NANOSECONDS.toMillis(
                                                remainingNanos(exchangeDeadline))));
                        Thread.sleep(pause);
                    }
                } catch (Throwable failure) {
                    lastSendFailure.set(failure);
                    javaPeer.receiver.failure.compareAndSet(null, failure);
                    javaPeer.receiver.received.countDown();
                    nativePeer.receiver.failure.compareAndSet(null, failure);
                    nativePeer.receiver.received.countDown();
                }
            }, "MixedPayloadSender");
            sendThread.setDaemon(true);
            sendThread.start();
            String timeoutDetail = "";
            var sendFailure = lastSendFailure.get();
            if (sendFailure != null)
                timeoutDetail = " (" + sendFailure.getClass().getSimpleName() + ")";
            long waitMillis = TimeUnit.NANOSECONDS.toMillis(remainingNanos(overallDeadline));
            if (waitMillis <= 0)
                throw new IllegalStateException("exchange deadline exhausted" + timeoutDetail);
            require(javaPeer.receiver.received.await(waitMillis, TimeUnit.MILLISECONDS),
                    "Java-router destination payload timeout" + timeoutDetail);
            waitMillis = TimeUnit.NANOSECONDS.toMillis(remainingNanos(overallDeadline));
            if (waitMillis <= 0)
                throw new IllegalStateException("exchange deadline exhausted" + timeoutDetail);
            require(nativePeer.receiver.received.await(waitMillis, TimeUnit.MILLISECONDS),
                    "native-router destination payload timeout" + timeoutDetail);
            require(javaPeer.receiver.failure.get() == null, "Java-router receive error");
            require(nativePeer.receiver.failure.get() == null, "native-router receive error");
            require(Arrays.equals(nativePeer.receiver.payload.get(), toNative),
                    "Java-to-native application payload mismatch");
            require(Arrays.equals(javaPeer.receiver.payload.get(), toJava),
                    "native-to-Java application payload mismatch");
            System.out.println("MIXED_EXCHANGE_OK native->java->native I2CP payloads verified");
            System.out.flush();
        } finally {
            if (javaSession != null)
                try {
                    javaSession.session.destroySession();
                } catch (Throwable ignored) {
                }
            if (nativeSession != null)
                try {
                    nativeSession.session.destroySession();
                } catch (Throwable ignored) {
                }
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length == 0)
            throw new IllegalArgumentException("missing mode");
        try {
            switch (args[0]) {
            case "server" -> runServer(args);
            case "seed" -> runSeed(args);
            case "client" -> runClient(args);
            default -> throw new IllegalArgumentException("unknown mode");
            }
        } catch (Throwable failure) {
            System.err.println("MixedRouterExchange failed: " + failure.getClass().getName());
            failure.printStackTrace(System.err);
            Runtime.getRuntime().halt(1);
            throw failure;
        }
        if (args[0].equals("client") || args[0].equals("seed"))
            Runtime.getRuntime().halt(0);
    }
}
