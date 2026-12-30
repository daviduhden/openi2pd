/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only isolated Java I2PTunnel and proxy harness.
 *
 * Modes:
 *   prepare <root> <base> <ntcpPort> <udpPort> <i2cpPort>
 *   run <root> <base> <ntcpPort> <udpPort> <i2cpPort>
 *       <httpBackendPort> <tcpBackendPort>
 *       <httpDestPort> <tcpDestPort>
 *       <httpProxyPort> <socksPort> <clientPort>
 *       <httpToken> <tcpToken> <clientSide>
 *   seed <sourceRouterInfo> <targetDataRoot>
 *   verify <javaDataRoot> <nativeDataRoot>
 *   b32 <keyFile>
 *
 * The prepare and run modes start a real Java 2.14.1 router on private
 * netid 42. After the native startup marker, clientSide native
 * starts Java server tunnels. The java selection starts the HTTP
 * proxy, SOCKS proxy and client tunnel instead. Synthetic Java keys for
 * server tunnels, SOCKS and the client tunnel are persistent Ed25519
 * destinations with the Java-required ElGamal key certificate and LeaseSet2
 * encryption explicitly restricted to ECIES X25519; the Java HTTP proxy
 * remains transient because startHttpClient() does not pass a key file. Native
 * keys use the same ElGamal identity field. No public network,
 * outproxy or web console is used.
 */

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.EOFException;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketException;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Properties;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.regex.Pattern;
import net.i2p.client.I2PClient;
import net.i2p.client.I2PClientFactory;
import net.i2p.crypto.EncType;
import net.i2p.crypto.SigType;
import net.i2p.data.DataHelper;
import net.i2p.data.Destination;
import net.i2p.data.router.RouterInfo;
import net.i2p.i2ptunnel.TunnelController;
import net.i2p.router.Router;

public final class I2PTunnelExchange {
    private static final int NETWORK_ID = InteropIsolation.NETWORK_ID;
    private static final Pattern B32_PATTERN = Pattern.compile("[a-z2-7]{51}[aq]\\.b32\\.i2p");
    private static final Pattern NATIVE_TARGETS = Pattern.compile(
            "native\\.http\\.b32=(" + B32_PATTERN.pattern() + ")\n"
            + "native\\.tcp\\.b32=(" + B32_PATTERN.pattern() + ")\n"
            + "native\\.http\\.destinationPort=8080\n"
            + "native\\.tcp\\.destinationPort=9090\n");

    private I2PTunnelExchange() {
    }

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
        props.setProperty("i2p.naming.impl", "net.i2p.client.naming.HostsTxtNamingService");
        InteropIsolation.configureExploratoryPools(props);
        // A private network ID alone does not disable host discovery
        // or time synchronization. Apply this on every router start.
        props.setProperty("time.disabled", "true");
        props.setProperty("i2np.upnp.enable", "false");
        props.setProperty("router.blocklist.enable", "false");
        props.setProperty("router.rejectStartupTime", "0");
        props.setProperty("i2np.udp.status", "ok");
        props.setProperty("router.forceBandwidthClass", "X");
        props.setProperty("i2np.allowLocal", "true");
        props.setProperty("i2np.ntcp.hostname", "127.0.0.1");
        props.setProperty("i2np.udp.host", "127.0.0.1");
        props.setProperty("i2np.ntcp.bindInterface", "127.0.0.1");
        props.setProperty("i2np.udp.bindInterface", "127.0.0.1");
        props.setProperty("i2np.ntcp.ipv6", "disable");
        props.setProperty("i2np.udp.ipv6", "disable");
        props.setProperty("i2cp.hostname", "127.0.0.1");
        props.setProperty("i2cp.tcp.bindAllInterfaces", "false");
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

    private static void setPrivatePermissions(Path path, boolean directory) throws IOException {
        try {
            Files.setPosixFilePermissions(
                    path, PosixFilePermissions.fromString(directory ? "rwx------" : "rw-------"));
        } catch (UnsupportedOperationException ignored) {
        }
    }

    private static void writeTextAtomic(Path target, String text) throws IOException {
        Path parent = target.getParent();
        if (parent != null)
            Files.createDirectories(parent);
        Path temporary = Files.createTempFile(parent, ".openi2pd-marker-", ".tmp");
        try {
            Files.writeString(temporary, text, StandardCharsets.UTF_8,
                    StandardOpenOption.TRUNCATE_EXISTING, StandardOpenOption.WRITE);
            setPrivatePermissions(temporary, false);
            try {
                Files.move(temporary, target, StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException unsupported) {
                Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
            }
        } finally {
            Files.deleteIfExists(temporary);
        }
    }

    private static void writeProperties(Path target, Map<String, String> values)
            throws IOException {
        var text = new StringBuilder();
        for (var entry : values.entrySet()) {
            String key = entry.getKey();
            String value = entry.getValue();
            require(key.matches("[A-Za-z0-9_.-]+"), "marker key");
            require(value.indexOf('\n') < 0 && value.indexOf('\r') < 0, "marker value");
            text.append(key).append('=').append(value).append('\n');
        }
        writeTextAtomic(target, text.toString());
    }

    private static boolean hasPublishedTransport(RouterInfo info, String style, int port) {
        for (var address : info.getAddresses())
            if (style.equals(address.getTransportStyle()) && address.getPort() == port
                    && address.getIP() != null && "127.0.0.1".equals(address.getHost()))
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

    private static int requirePort(String value, String label) {
        require(value.matches("[0-9]{1,5}"), "invalid " + label);
        int port = Integer.parseInt(value);
        require(port >= 1 && port <= 65535, "invalid " + label);
        return port;
    }

    private static String destinationB32(Destination destination) {
        String raw = destination.toBase32();
        require(raw != null, "destination hash");
        raw = raw.trim().toLowerCase(Locale.ROOT);
        if (raw.endsWith(".b32.i2p"))
            raw = raw.substring(0, raw.length() - 8);
        else if (raw.endsWith(".i2p"))
            raw = raw.substring(0, raw.length() - 4);
        String result = raw + ".b32.i2p";
        require(B32_PATTERN.matcher(result).matches(), "destination b32");
        return result;
    }

    private static Destination readKeyDestination(Path path) throws Exception {
        require(Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS), "key file missing");
        try (var input = Files.newInputStream(path, LinkOption.NOFOLLOW_LINKS)) {
            // These fixtures use a 384-byte public prefix and a seven-byte
            // key certificate. Keep all private bytes out of the parser.
            var prefix = new ByteArrayInputStream(input.readNBytes(391));
            Destination destination = Destination.create(prefix);
            require(prefix.read() == -1, "trailing public key data");
            require(destination != null, "key destination");
            require(destination.getSigType() == SigType.EdDSA_SHA512_Ed25519, "key signature type");
            EncType encryptionType = destination.getEncType();
            require(encryptionType == EncType.ELGAMAL_2048, "key encryption type");
            destinationB32(destination);
            return destination;
        }
    }

    private static Destination createSyntheticKeyFile(Path path) throws Exception {
        Files.createDirectories(path.getParent());
        setPrivatePermissions(path.getParent(), true);
        I2PClient client = I2PClientFactory.createClient();
        Destination created;
        try (var output = Files.newOutputStream(path, StandardOpenOption.CREATE_NEW,
                StandardOpenOption.WRITE)) {
            setPrivatePermissions(path, false);
            created = client.createDestination(output, SigType.EdDSA_SHA512_Ed25519);
        }
        Destination parsed = readKeyDestination(path);
        require(destinationB32(created).equals(destinationB32(parsed)), "synthetic key round trip");
        return parsed;
    }

    private static Router startRouter(Path root, Path base, int ntcpPort, int udpPort, int i2cpPort)
            throws Exception {
        require(ntcpPort == 28611 && udpPort == 28612 && i2cpPort == 28655,
                "unexpected Java router listener");
        Files.createDirectories(root);
        Files.createDirectories(root.resolve("state"));
        setPrivatePermissions(root, true);
        setPrivatePermissions(root.resolve("state"), true);
        InteropIsolation.prepareClientFiles(root);
        Files.deleteIfExists(root.resolve("ready"));
        Files.deleteIfExists(root.resolve("router.ping"));
        var config = root.resolve("router.config");
        var props = loadRouterProperties(root, base, ntcpPort, udpPort, i2cpPort);
        DataHelper.storeProps(props, config.toFile());
        setPrivatePermissions(config, false);
        installSystemProperties(props);
        var router = new Router(config.toString(), props);
        router.setKillVMOnEnd(false);
        router.runRouter();
        var infoPath = root.resolve("router.info");
        var keysPath = root.resolve("router.keys.dat");
        var ready = root.resolve("ready");
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(120);
        RouterInfo readyInfo = null;
        while (deadline - System.nanoTime() > 0) {
            RouterInfo parsed = null;
            try {
                if (Files.isRegularFile(infoPath) && Files.size(infoPath) > 0) {
                    RouterInfo memory = router.getRouterInfo();
                    parsed = memory != null ? memory : InteropIsolation.readRouterInfo(infoPath);
                }
            } catch (Exception malformed) {
                // RouterInfo is rebuilt during startup; retry until the deadline.
            }
            boolean servicesStarted = router.getContext().commSystem().isRunning()
                    && router.getContext().clientManager().isAlive();
            if (servicesStarted && parsed != null && Files.isRegularFile(keysPath)
                    && Files.size(keysPath) > 0 && parsed.getNetworkId() == NETWORK_ID
                    && parsed.getAddresses() != null
                    && hasPublishedTransport(parsed, "NTCP2", ntcpPort)
                    && hasPublishedTransport(parsed, "SSU2", udpPort)) {
                readyInfo = parsed;
                break;
            }
            Thread.sleep(500);
        }
        require(readyInfo != null, "Java router did not become ready");
        String hash = readyInfo.getIdentity().calculateHash().toBase64();
        writeTextAtomic(ready, hash + "\n");
        var marker = new LinkedHashMap<String, String>();
        marker.put("state", "ready");
        marker.put("router.hash", hash);
        writeProperties(root.resolve("state/router.properties"), marker);
        System.out.println("JAVA_ROUTER_READY " + describeTransports(readyInfo)
                + " caps=" + readyInfo.getCapabilities());
        System.out.flush();
        return router;
    }

    private static void runPrepare(String[] args) throws Exception {
        require(args.length == 6, "prepare arguments");
        var root = Path.of(args[1]).toAbsolutePath().normalize();
        var base = Path.of(args[2]).toAbsolutePath().normalize();
        int ntcpPort = requirePort(args[3], "ntcp port");
        int udpPort = requirePort(args[4], "udp port");
        int i2cpPort = requirePort(args[5], "i2cp port");
        startRouter(root, base, ntcpPort, udpPort, i2cpPort);
        while (true)
            Thread.sleep(1000);
    }

    private static void runB32(String[] args) throws Exception {
        require(args.length == 2, "b32 arguments");
        var source = Path.of(args[1]).toAbsolutePath().normalize();
        Path parent = source.getParent();
        InteropIsolation.setStandaloneDirectories(parent != null ? parent : source);
        System.out.println(destinationB32(readKeyDestination(source)));
        System.out.flush();
    }

    private static Properties tunnelProperties(
            String type, String name, int i2cpPort, Path keyFile) {
        var props = new Properties();
        props.setProperty("type", type);
        props.setProperty("name", name);
        props.setProperty("i2cpHost", "127.0.0.1");
        props.setProperty("i2cpPort", Integer.toString(i2cpPort));
        props.setProperty("startOnLoad", "true");
        props.setProperty("privKeyFile", keyFile.toAbsolutePath().normalize().toString());
        props.setProperty("option.persistentClientKey", "true");
        props.setProperty("option.i2cp.destination.sigType", "EdDSA_SHA512_Ed25519");
        props.setProperty("option.i2cp.leaseSetType", "3");
        props.setProperty("option.i2cp.leaseSetEncType", "4");
        props.setProperty("option.inbound.length", "1");
        props.setProperty("option.outbound.length", "1");
        props.setProperty("option.inbound.lengthVariance", "0");
        props.setProperty("option.outbound.lengthVariance", "0");
        props.setProperty("option.inbound.quantity", "1");
        props.setProperty("option.outbound.quantity", "1");
        props.setProperty("option.i2p.streaming.profile", "2");
        props.setProperty("option.i2ptunnel.gzip", "false");
        props.setProperty("option.i2cp.gzip", "false");
        // HTTP and SOCKS otherwise consult a local outproxy plugin by default.
        props.setProperty("option.i2ptunnel.useLocalOutproxy", "false");
        // Unpublished clients must provide a return route with the SYN.
        props.setProperty("option.shouldBundleReplyInfo", "true");
        return props;
    }

    private static TunnelController startTunnel(
            List<TunnelController> controllers, Properties props, String phase) {
        var controller = new TunnelController(props, "");
        controllers.add(controller);
        System.out.println("TUNNEL_START " + phase);
        controller.startTunnel();
        require(controller.getIsRunning(), phase);
        System.out.println("TUNNEL_RUNNING " + phase);
        return controller;
    }

    private static void routeServicePort(Properties props, int destinationPort, int backendPort) {
        // I2PTunnelServer.getSocket() uses targetPort for every unmapped
        // incoming port, including zero. No fixture listens on TCP port 1.
        // Only a stream carrying the expected port may reach the backend.
        props.setProperty("targetHost", "127.0.0.1");
        props.setProperty("targetPort", "1");
        props.setProperty("option.targetForPort." + destinationPort, "127.0.0.1:" + backendPort);
    }

    private static final class LocalBackend implements AutoCloseable {
        private final ServerSocket server;
        private final Thread thread;
        private final boolean http;
        private final String token;
        private final AtomicBoolean closed = new AtomicBoolean();

        LocalBackend(int port, boolean http, String token) throws IOException {
            this.http = http;
            this.token = token;
            this.server = new ServerSocket();
            server.setReuseAddress(true);
            server.bind(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), port));
            this.thread = new Thread(this::acceptLoop, "I2PTunnelExchangeBackend");
            thread.setDaemon(true);
            thread.start();
        }

        private void acceptLoop() {
            while (!closed.get()) {
                try (Socket socket = server.accept()) {
                    if (http)
                        handleHttp(socket);
                    else
                        handleTcp(socket);
                } catch (SocketException error) {
                    if (closed.get())
                        break;
                } catch (Exception error) {
                    if (closed.get())
                        break;
                }
            }
        }

        private void handleHttp(Socket socket) throws IOException {
            String header = readHeader(socket, 8192);
            int lineEnd = header.indexOf("\r\n");
            String requestLine = lineEnd >= 0 ? header.substring(0, lineEnd) : "";
            byte[] body = (token + "\n").getBytes(StandardCharsets.US_ASCII);
            String response;
            if (requestLine.equals("GET /" + token + " HTTP/1.1")
                    || requestLine.equals("GET /" + token + " HTTP/1.0")) {
                response = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                        + "Content-Length: " + body.length + "\r\nCache-Control: no-store\r\n"
                        + "Connection: close\r\n\r\n";
            } else {
                body = new byte[0];
                response = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
                        + "Connection: close\r\n\r\n";
            }
            OutputStream out = socket.getOutputStream();
            out.write(response.getBytes(StandardCharsets.ISO_8859_1));
            out.write(body);
            out.flush();
        }

        private void handleTcp(Socket socket) throws IOException {
            String line = readLine(socket, 256);
            if (line.equals("PING " + token + "\n")) {
                OutputStream out = socket.getOutputStream();
                out.write(("PONG " + token + "\n").getBytes(StandardCharsets.US_ASCII));
                out.flush();
            }
        }

        // A per-read timeout alone can be extended by sending one byte
        // at a time. Use the same deadline for the complete request.
        private static int readByte(Socket socket, InputStream input, long deadline) throws IOException {
            long remaining = deadline - System.nanoTime();
            if (remaining <= 0)
                throw new IOException("backend request timeout");
            socket.setSoTimeout((int) Math.max(1, TimeUnit.NANOSECONDS.toMillis(remaining)));
            int value = input.read();
            if (deadline - System.nanoTime() <= 0)
                throw new IOException("backend request timeout");
            if (value < 0)
                throw new EOFException();
            return value;
        }

        private static String readHeader(Socket socket, int maximum) throws IOException {
            InputStream input = socket.getInputStream();
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(15);
            var bytes = new ByteArrayOutputStream();
            byte[] tail = new byte[4];
            int tailLength = 0;
            while (bytes.size() < maximum) {
                int value = readByte(socket, input, deadline);
                bytes.write(value);
                tail[0] = tail[1];
                tail[1] = tail[2];
                tail[2] = tail[3];
                tail[3] = (byte) value;
                if (tailLength < 4)
                    tailLength++;
                if (tailLength == 4 && tail[0] == '\r' && tail[1] == '\n' && tail[2] == '\r'
                        && tail[3] == '\n')
                    return new String(bytes.toByteArray(), StandardCharsets.ISO_8859_1);
            }
            throw new IOException("header too large");
        }

        private static String readLine(Socket socket, int maximum) throws IOException {
            InputStream input = socket.getInputStream();
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(15);
            var bytes = new ByteArrayOutputStream();
            while (bytes.size() < maximum) {
                int value = readByte(socket, input, deadline);
                bytes.write(value);
                if (value == '\n')
                    return new String(bytes.toByteArray(), StandardCharsets.ISO_8859_1);
            }
            throw new IOException("line too large");
        }

        @Override
        public void close() {
            if (!closed.compareAndSet(false, true))
                return;
            try {
                server.close();
            } catch (IOException ignored) {
            }
        }
    }

    private static final class NativeTargets {
        final String httpB32;
        final String tcpB32;
        final int httpPort;
        final int tcpPort;

        NativeTargets(String httpB32, String tcpB32, int httpPort, int tcpPort) {
            this.httpB32 = httpB32;
            this.tcpB32 = tcpB32;
            this.httpPort = httpPort;
            this.tcpPort = tcpPort;
        }
    }

    private static NativeTargets waitForNativeTargets(Path controlFile, long deadline)
            throws Exception {
        while (deadline - System.nanoTime() > 0) {
            if (Files.exists(controlFile, LinkOption.NOFOLLOW_LINKS)) {
                // The supervisor publishes a complete file by rename.
                // Reject duplicate fields, aliases, escapes and extra data.
                var bytes = InteropIsolation.readFixtureFile(controlFile, 512);
                var targets = NATIVE_TARGETS.matcher(new String(bytes, StandardCharsets.US_ASCII));
                require(targets.matches(), "invalid native targets");
                require(deadline - System.nanoTime() > 0, "native targets control file timeout");
                return new NativeTargets(targets.group(1), targets.group(2), 8080, 9090);
            }
            Thread.sleep(500);
        }
        throw new IllegalStateException("native targets control file timeout");
    }

    private static void runTunnels(String[] args) throws Exception {
        require(args.length == 16, "run arguments");
        var root = Path.of(args[1]).toAbsolutePath().normalize();
        var base = Path.of(args[2]).toAbsolutePath().normalize();
        int ntcpPort = requirePort(args[3], "ntcp port");
        int udpPort = requirePort(args[4], "udp port");
        int i2cpPort = requirePort(args[5], "i2cp port");
        int httpBackendPort = requirePort(args[6], "http backend port");
        int tcpBackendPort = requirePort(args[7], "tcp backend port");
        int httpDestPort = requirePort(args[8], "http destination port");
        int tcpDestPort = requirePort(args[9], "tcp destination port");
        int httpProxyPort = requirePort(args[10], "http proxy port");
        int socksPort = requirePort(args[11], "socks port");
        int clientPort = requirePort(args[12], "client port");
        String httpToken = args[13];
        String tcpToken = args[14];
        boolean serve = "native".equals(args[15]);
        require(serve || "java".equals(args[15]), "client side");
        require(httpBackendPort == 28701 && tcpBackendPort == 28702
                        && httpDestPort == 8080 && tcpDestPort == 9090
                        && httpProxyPort == 28711 && socksPort == 28712 && clientPort == 28713,
                "unexpected tunnel listener roles");
        require("openi2pd-java-http-ok".equals(httpToken)
                        && "openi2pd-java-tcp-ok".equals(tcpToken),
                "unexpected backend token");

        startRouter(root, base, ntcpPort, udpPort, i2cpPort);
        var keys = root.resolve("keys");
        Files.createDirectories(keys);
        setPrivatePermissions(keys, true);
        Destination javaHttpDestination = createSyntheticKeyFile(keys.resolve("java-http.dat"));
        Destination javaTcpDestination = createSyntheticKeyFile(keys.resolve("java-tcp.dat"));
        createSyntheticKeyFile(keys.resolve("java-socks.dat"));
        createSyntheticKeyFile(keys.resolve("java-client.dat"));

        List<TunnelController> controllers = new ArrayList<>();
        List<LocalBackend> backends = new ArrayList<>();
        var cleaned = new AtomicBoolean();
        Runnable cleanup = () -> {
            if (!cleaned.compareAndSet(false, true))
                return;
            for (int index = controllers.size() - 1; index >= 0; index--) {
                try {
                    controllers.get(index).stopTunnel();
                } catch (Throwable ignored) {
                }
            }
            for (LocalBackend backend : backends) {
                try {
                    backend.close();
                } catch (Throwable ignored) {
                }
            }
        };
        Runtime.getRuntime().addShutdownHook(new Thread(cleanup, "I2PTunnelExchangeCleanup"));
        try {
            if (serve) {
                backends.add(new LocalBackend(httpBackendPort, true, httpToken));
                backends.add(new LocalBackend(tcpBackendPort, false, tcpToken));
            }

            var httpServerProps = tunnelProperties(
                    "httpserver", "openi2pd-java-http", i2cpPort, keys.resolve("java-http.dat"));
            routeServicePort(httpServerProps, httpDestPort, httpBackendPort);
            httpServerProps.setProperty("spoofedHost", "openi2pd-java-http.i2p");

            var tcpServerProps = tunnelProperties(
                    "server", "openi2pd-java-tcp", i2cpPort, keys.resolve("java-tcp.dat"));
            routeServicePort(tcpServerProps, tcpDestPort, tcpBackendPort);

            // The peer needs both addresses before it can join and
            // participate in building the first one-hop tunnels.
            String javaHttpB32 = destinationB32(javaHttpDestination);
            String javaTcpB32 = destinationB32(javaTcpDestination);
            var serviceMarker = new LinkedHashMap<String, String>();
            serviceMarker.put("state", "destinations-ready");
            serviceMarker.put("java.http.b32", javaHttpB32);
            serviceMarker.put("java.tcp.b32", javaTcpB32);
            serviceMarker.put("java.http.destinationPort", Integer.toString(httpDestPort));
            serviceMarker.put("java.tcp.destinationPort", Integer.toString(tcpDestPort));
            serviceMarker.put("java.http.backendPort", Integer.toString(httpBackendPort));
            serviceMarker.put("java.tcp.backendPort", Integer.toString(tcpBackendPort));
            writeProperties(root.resolve("state/java-services.properties"), serviceMarker);
            System.out.println("JAVA_DESTINATIONS_READY");
            System.out.flush();
            // Synchronous startup needs the sole transit peer online.
            var controlFile = root.resolve("control/native-targets.properties");
            NativeTargets targets = waitForNativeTargets(
                    controlFile, System.nanoTime() + TimeUnit.SECONDS.toNanos(600));
            require(Set.copyOf(List.of(javaHttpB32, javaTcpB32, targets.httpB32, targets.tcpB32))
                    .size() == 4, "repeated service destination");
            if (serve) {
                startTunnel(controllers, httpServerProps, "java httpserver start");
                startTunnel(controllers, tcpServerProps, "java tcp server start");
            } else {
                var httpProxyProps = tunnelProperties("httpclient", "openi2pd-java-http-proxy",
                        i2cpPort, keys.resolve("unused-http-proxy.dat"));
                // TunnelController only persists a client key when requested;
                // startHttpClient() itself always creates a transient session.
                httpProxyProps.remove("privKeyFile");
                httpProxyProps.remove("option.persistentClientKey");
                httpProxyProps.setProperty("interface", "127.0.0.1");
                httpProxyProps.setProperty("listenPort", Integer.toString(httpProxyPort));
                httpProxyProps.setProperty("sharedClient", "false");
                startTunnel(controllers, httpProxyProps, "java HTTP proxy start");

                var socksProps = tunnelProperties("sockstunnel", "openi2pd-java-socks", i2cpPort,
                        keys.resolve("java-socks.dat"));
                socksProps.setProperty("interface", "127.0.0.1");
                socksProps.setProperty("listenPort", Integer.toString(socksPort));
                socksProps.setProperty("sharedClient", "false");
                startTunnel(controllers, socksProps, "java SOCKS proxy start");

                var clientProps = tunnelProperties("client", "openi2pd-java-client", i2cpPort,
                        keys.resolve("java-client.dat"));
                clientProps.setProperty("interface", "127.0.0.1");
                clientProps.setProperty("listenPort", Integer.toString(clientPort));
                clientProps.setProperty("sharedClient", "false");
                clientProps.setProperty("targetDestination",
                        targets.tcpB32 + ":" + Integer.toString(targets.tcpPort));
                // Keep the last pair beyond the first transit window.
                TimeUnit.SECONDS.sleep(111);
                startTunnel(controllers, clientProps, "java client tunnel start");
            }

            var finalMarker = new LinkedHashMap<String, String>();
            finalMarker.put("state", "ready");
            finalMarker.put("clientSide", args[15]);
            finalMarker.put("java.http.b32", javaHttpB32);
            finalMarker.put("java.tcp.b32", javaTcpB32);
            finalMarker.put("java.http.destinationPort", Integer.toString(httpDestPort));
            finalMarker.put("java.tcp.destinationPort", Integer.toString(tcpDestPort));
            finalMarker.put("java.http.backendPort", Integer.toString(httpBackendPort));
            finalMarker.put("java.tcp.backendPort", Integer.toString(tcpBackendPort));
            finalMarker.put("java.httpProxy.port", Integer.toString(httpProxyPort));
            finalMarker.put("java.socks.port", Integer.toString(socksPort));
            finalMarker.put("java.client.port", Integer.toString(clientPort));
            finalMarker.put("native.http.b32", targets.httpB32);
            finalMarker.put("native.tcp.b32", targets.tcpB32);
            finalMarker.put("native.http.destinationPort", Integer.toString(targets.httpPort));
            finalMarker.put("native.tcp.destinationPort", Integer.toString(targets.tcpPort));
            writeProperties(root.resolve("state/java-tunnels.properties"), finalMarker);
            System.out.println("JAVA_TUNNELS_READY");
            System.out.flush();
            while (true)
                Thread.sleep(1000);
        } finally {
            cleanup.run();
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length == 0)
            throw new IllegalArgumentException("missing mode");
        try {
            InteropIsolation.requirePrivateNetwork();
            switch (args[0]) {
            case "prepare" -> runPrepare(args);
            case "run" -> runTunnels(args);
            case "seed", "verify" -> InteropIsolation.runPeerInfo(args);
            case "b32" -> runB32(args);
            default -> throw new IllegalArgumentException("unknown mode");
            }
        } catch (Throwable failure) {
            System.err.println("I2PTunnelExchange failed: " + failure.getClass().getName());
            Runtime.getRuntime().halt(1);
            return;
        }
        if (args[0].equals("seed") || args[0].equals("verify") || args[0].equals("b32"))
            Runtime.getRuntime().halt(0);
    }
}
