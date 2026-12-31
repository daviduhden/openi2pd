/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only Java SU3 producer and signature oracle.
 */

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermissions;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.PrivateKey;
import java.security.spec.ECGenParameterSpec;
import java.time.Instant;
import java.util.Arrays;
import java.util.Comparator;
import java.util.concurrent.TimeUnit;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import javax.security.auth.x500.X500Principal;
import net.i2p.crypto.CertUtil;
import net.i2p.crypto.CryptoConstants;
import net.i2p.crypto.SU3File;
import net.i2p.crypto.SigType;

/** Produce a signed archive with the pinned core's actual SU3 writer. */
public final class Su3Exchange {
    private static final String SIGNER = "fixture.invalid";

    private static void require(boolean valid, String phase) {
        if (!valid)
            throw new IllegalStateException(phase);
    }

    private static KeyPair generateEc(String curve) throws Exception {
        var generator = KeyPairGenerator.getInstance("EC");
        generator.initialize(new ECGenParameterSpec(curve));
        return generator.generateKeyPair();
    }

    private static KeyPair generateDsa() throws Exception {
        var generator = KeyPairGenerator.getInstance("DSA");
        generator.initialize(CryptoConstants.DSA_SHA1_SPEC);
        return generator.generateKeyPair();
    }

    /** Keep PKCS#8 in memory and the anonymous input pipe only. */
    private static PrivateKey generate(Path directory, SigType algorithm, String binary)
            throws Exception {
        require(algorithm.isAvailable(), "required signature type unavailable");
        KeyPair pair = switch (algorithm) {
            case ECDSA_SHA256_P256 -> generateEc("secp256r1");
            case ECDSA_SHA384_P384 -> generateEc("secp384r1");
            case ECDSA_SHA512_P521 -> generateEc("secp521r1");
            case DSA_SHA1 -> generateDsa();
            default -> throw new IllegalArgumentException("unsupported signature type");
        };
        Files.createDirectories(directory);
        var file = directory.resolve(SIGNER + ".crt").toFile();
        issue(directory, binary, file.toPath(), pair.getPrivate().getEncoded(), true);
        var cert = CertUtil.loadCert(file);
        cert.checkValidity();
        var subject = new X500Principal("CN=" + SIGNER);
        require(subject.equals(cert.getSubjectX500Principal())
                        && subject.equals(cert.getIssuerX500Principal())
                        && pair.getPublic().equals(cert.getPublicKey()),
                "test certificate binding");
        // CertUtil.loadCert can log and continue on a bad self-signature.
        cert.verify(pair.getPublic());
        return pair.getPrivate();
    }

    /** Consume and clear the caller's DER buffer even on launch failure. */
    private static void issue(Path directory, String binary, Path output, byte[] encoded,
            boolean valid) throws Exception {
        require(encoded != null, "unavailable test key");
        Process issuer = null;
        try {
            require(encoded.length > 0 && encoded.length < 1024, "test key size");
            issuer = new ProcessBuilder(binary, "--certificate")
                             .directory(directory.toFile())
                             .redirectOutput(output.toFile())
                             .redirectError(ProcessBuilder.Redirect.DISCARD)
                             .start();
            // One bounded write fits in a fresh Linux pipe even if
            // the issuer fails to start reading. Close to signal EOF.
            try (var input = issuer.getOutputStream()) {
                input.write(encoded);
            }
            require(issuer.waitFor(10, TimeUnit.SECONDS) && issuer.exitValue() == (valid ? 0 : 1),
                    "test certificate");
            if (!valid)
                require(Files.size(output) == 0, "unexpected certificate");
        } finally {
            Arrays.fill(encoded, (byte) 0);
            if (issuer != null && issuer.isAlive()) {
                issuer.destroyForcibly();
                require(issuer.waitFor(5, TimeUnit.SECONDS), "issuer teardown");
            }
        }
    }

    private static void exchange(Path root, String binary, int code) throws Exception {
        // Set the disposable trust root before initializing I2P.
        System.setProperty("i2p.dir.base", root.toString());
        System.setProperty("i2p.dir.config", root.toString());
        SigType[] curves = {
                SigType.ECDSA_SHA256_P256, SigType.ECDSA_SHA384_P384, SigType.ECDSA_SHA512_P521};
        require(code >= 0 && code <= curves.length, "case range");
        var algorithm = code == 0 ? SigType.DSA_SHA1 : curves[code - 1];
        int width = algorithm.getSigLen();
        require(algorithm.getCode() == code && algorithm.getSigLen() == width, "signature contract");
        for (String leaf : new String[] {
                "payload.zip", "signed.su3", "checked.zip", "rejected.zip", "content.su3", "signature.su3"})
            Files.deleteIfExists(root.resolve(leaf));
        issue(root, binary, root.resolve("invalid.out"), new byte[] {0x30, 0x01}, false);
        var key = generate(root.resolve("certificates/reseed"), algorithm, binary);
        var otherAlgorithm = algorithm == SigType.DSA_SHA1 ? SigType.DSA_SHA1 : curves[code % curves.length];
        generate(root.resolve("other/reseed"), otherAlgorithm, binary);

        // A stored member makes the signed ZIP reproducible at the
        // extraction boundary. Its marker must never enter the netDb.
        var archive = root.resolve("payload.zip");
        byte[] marker = new byte[1024];
        Arrays.fill(marker, (byte) code);
        var crc = new CRC32();
        crc.update(marker);
        var entry = new ZipEntry("routerInfo-"
                + "a".repeat(44) + ".dat");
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
        new SU3File(signed.toFile())
                .write(archive.toFile(), SU3File.TYPE_ZIP, SU3File.CONTENT_RESEED,
                        Long.toString(Instant.now().getEpochSecond()), SIGNER, key, algorithm);
        var extracted = root.resolve("checked.zip");
        require(new SU3File(signed.toFile()).verifyAndMigrate(extracted.toFile()),
                "Java verification");
        require(Files.mismatch(archive, extracted) == -1, "Java extraction");
        var bytes = Files.readAllBytes(signed);
        int start = bytes.length - width - Math.toIntExact(Files.size(archive));
        require(start == 40 + 16 + SIGNER.length() && bytes[9] == code
                        && (bytes[11] & 255) == width,
                "SU3 framing");
        // Alter a signed ZIP byte and a signature byte independently.
        for (String name : new String[] {"content", "signature"}) {
            byte[] altered = bytes.clone();
            altered[name.equals("content") ? start + 512 : bytes.length - 1] ^= 1;
            var negative = Files.write(root.resolve(name + ".su3"), altered);
            var rejected = root.resolve("rejected.zip");
            require(!new SU3File(negative.toFile()).verifyAndMigrate(rejected.toFile()),
                    "Java " + name);
            require(!Files.exists(rejected), "rejected payload retained");
        }

        var peer = new ProcessBuilder(binary, Integer.toString(code))
                           .directory(root.toFile())
                           .inheritIO()
                           .start();
        try {
            require(peer.waitFor(30, TimeUnit.SECONDS) && peer.exitValue() == 0,
                    "native SU3 verification");
        } finally {
            if (peer.isAlive()) {
                peer.destroyForcibly();
                require(peer.waitFor(5, TimeUnit.SECONDS), "native teardown");
            }
        }
        System.out.println(
                "Java 2.14.1 SU3 " + algorithm + " accepted original and rejected both mutations");
    }

    /** Keep the profile outside the build and uploaded JUnit files. */
    public static void main(String[] args) throws Exception {
        var mode =
                PosixFilePermissions.asFileAttribute(PosixFilePermissions.fromString("rwx------"));
        Path root = Files.createTempDirectory("openi2pd-su3-", mode);
        try {
            int code = Integer.parseInt(args[1]);
            exchange(root, args[0], code);
            // Cover DSA-SHA1 alongside every existing ECDSA invocation so the
            // selected CI matrix exercises both paths without a separate case.
            if (code != 0) exchange(root, args[0], 0);
        } catch (Exception failure) {
            // Provider exception text is outside the fixture's control.
            // Retain the failing class and code locations only.
            System.err.println("SU3 exchange failed in " + failure.getClass().getName());
            for (var site : failure.getStackTrace())
                System.err.println(site);
            throw new IllegalStateException("SU3 exchange failed");
        } finally {
            try (var files = Files.walk(root)) {
                for (Path path : files.sorted(Comparator.reverseOrder()).toList())
                    Files.delete(path);
            }
        }
    }
}
