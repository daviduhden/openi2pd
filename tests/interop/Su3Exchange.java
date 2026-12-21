/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only Java SU3 producer and signature oracle.
 */

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermissions;
import java.security.PrivateKey;
import java.security.cert.X509Certificate;
import java.time.Instant;
import java.util.Arrays;
import java.util.Comparator;
import java.util.concurrent.TimeUnit;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import net.i2p.crypto.CertUtil;
import net.i2p.crypto.SU3File;
import net.i2p.crypto.SelfSignedGenerator;
import net.i2p.crypto.SigType;

/** Produce a signed archive with the pinned core's actual SU3 writer. */
public final class Su3Exchange {
    private static final String SIGNER = "fixture.invalid";

    private static void require(boolean valid, String phase) {
        if (!valid) throw new IllegalStateException(phase);
    }

    /** Export only the public certificate. Keys stay in this JVM. */
    private static PrivateKey generate(Path directory, SigType algorithm) throws Exception {
        require(algorithm.isAvailable(), "required curve unavailable");
        var pair = SelfSignedGenerator.generate(SIGNER, null, null, null, null, null, 2, algorithm);
        var cert = (X509Certificate) pair[2];
        cert.checkValidity();
        Files.createDirectories(directory);
        try (var output = Files.newOutputStream(directory.resolve(SIGNER + ".crt"))) {
            CertUtil.exportCert(cert, output);
        }
        return (PrivateKey) pair[1];
    }

    private static void exchange(Path root, String binary, int code) throws Exception {
        // Set the disposable trust root before initializing I2P.
        System.setProperty("i2p.dir.base", root.toString());
        System.setProperty("i2p.dir.config", root.toString());
        SigType[] curves = {SigType.ECDSA_SHA256_P256, SigType.ECDSA_SHA384_P384, SigType.ECDSA_SHA512_P521};
        var algorithm = curves[code - 1];
        int[] widths = {64, 96, 132};
        int width = widths[code - 1];
        require(algorithm.getCode() == code && algorithm.getSigLen() == width, "curve contract");
        var key = generate(root.resolve("certificates/reseed"), algorithm);
        generate(root.resolve("other/reseed"), curves[code % curves.length]);

        // A stored member makes the signed ZIP reproducible at the
        // extraction boundary. Its marker must never enter the netDb.
        var archive = root.resolve("payload.zip");
        byte[] marker = new byte[1024];
        Arrays.fill(marker, (byte) code);
        var crc = new CRC32();
        crc.update(marker);
        var entry = new ZipEntry("routerInfo-" + "a".repeat(44) + ".dat");
        entry.setMethod(ZipEntry.STORED);
        entry.setSize(marker.length);
        entry.setCompressedSize(marker.length);
        entry.setCrc(crc.getValue());
        try (var zip = new ZipOutputStream(Files.newOutputStream(archive))) {
            zip.putNextEntry(entry);
            zip.write(marker);
            zip.closeEntry();
        }

        var signed = root.resolve("signed.su3");
        new SU3File(signed.toFile()).write(archive.toFile(), SU3File.TYPE_ZIP, SU3File.CONTENT_RESEED,
                Long.toString(Instant.now().getEpochSecond()), SIGNER, key, algorithm);
        var extracted = root.resolve("checked.zip");
        require(new SU3File(signed.toFile()).verifyAndMigrate(extracted.toFile()), "Java verification");
        require(Files.mismatch(archive, extracted) == -1, "Java extraction");
        var bytes = Files.readAllBytes(signed);
        int start = bytes.length - width - Math.toIntExact(Files.size(archive));
        require(start == 40 + 16 + SIGNER.length() && bytes[9] == code && (bytes[11] & 255) == width,
                "SU3 framing");
        // Alter a signed ZIP byte and a signature byte independently.
        for (String name : new String[] {"content", "signature"}) {
            byte[] altered = bytes.clone();
            altered[name.equals("content") ? start + 512 : bytes.length - 1] ^= 1;
            var negative = Files.write(root.resolve(name + ".su3"), altered);
            var rejected = root.resolve("rejected.zip");
            require(!new SU3File(negative.toFile()).verifyAndMigrate(rejected.toFile()), "Java " + name);
            require(!Files.exists(rejected), "rejected payload retained");
        }

        var peer = new ProcessBuilder(binary, Integer.toString(code))
                .directory(root.toFile()).inheritIO().start();
        try {
            require(peer.waitFor(30, TimeUnit.SECONDS) && peer.exitValue() == 0, "native SU3 verification");
        } finally {
            if (peer.isAlive()) {
                peer.destroyForcibly();
                require(peer.waitFor(5, TimeUnit.SECONDS), "native teardown");
            }
        }
        System.out.println("Java 2.14.1 SU3 " + algorithm + " accepted original and rejected both mutations");
    }

    /** Keep the profile outside the build and uploaded JUnit files. */
    public static void main(String[] args) throws Exception {
        var mode = PosixFilePermissions.asFileAttribute(PosixFilePermissions.fromString("rwx------"));
        Path root = Files.createTempDirectory("openi2pd-su3-", mode);
        try {
            exchange(root, args[0], Integer.parseInt(args[1]));
        } catch (Exception failure) {
            // Provider exception text is outside the fixture's control.
            // Retain the failing class and code locations only.
            System.err.println("SU3 exchange failed in " + failure.getClass().getName());
            for (var site : failure.getStackTrace()) System.err.println(site);
            throw new IllegalStateException("SU3 exchange failed");
        } finally {
            try (var files = Files.walk(root)) {
                for (Path path : files.sorted(Comparator.reverseOrder()).toList()) Files.delete(path);
            }
        }
    }
}
