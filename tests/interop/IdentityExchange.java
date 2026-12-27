/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: compare public destination encodings against Java.
 */

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermissions;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.Comparator;
import java.util.concurrent.TimeUnit;
import net.i2p.crypto.DSAEngine;
import net.i2p.crypto.KeyGenerator;
import net.i2p.crypto.SigType;
import net.i2p.data.Destination;
import net.i2p.data.KeyCertificate;
import net.i2p.data.PublicKey;
import net.i2p.data.Signature;
import net.i2p.data.SigningPrivateKey;
import net.i2p.data.SigningPublicKey;

/** Exercise the stream and array APIs independently on signed native bytes. */
public final class IdentityExchange {
    private static void require(boolean valid, String phase) {
        if (!valid)
            throw new IllegalStateException(phase);
    }

    private static void compare(ByteArrayInputStream input, SigType type, int size)
            throws Exception {
        byte[] wire = input.readNBytes(size);
        var signature = new Signature(type, input.readNBytes(type.getSigLen()));
        byte[] framed = Arrays.copyOf(wire, size + 1);
        framed[size] = 42;
        var stream = new ByteArrayInputStream(framed);
        var destination = new Destination();
        destination.readBytes(stream);
        require(stream.read() == 42 && stream.available() == 0, "input extent");
        var key = destination.getSigningPublicKey();
        require(destination.size() == size && key.getType() == type, "declared extent");
        var output = new ByteArrayOutputStream();
        destination.writeBytes(output);
        require(Arrays.equals(wire, output.toByteArray()), "stream serialization");
        var engine = DSAEngine.getInstance();
        require(engine.verifySignature(signature, wire, key), "signature");
        require(!engine.verifySignature(signature, framed, key), "trailing field");
        wire[32] ^= 1;
        require(!engine.verifySignature(signature, wire, key), "signed padding");
        wire[32] ^= 1;

        // Java 2.14.1 copies 256 bytes from a typed 32-byte key
        // in this separate overload. Record that specific divergence.
        byte[] array = new byte[size + 2];
        try {
            int length = destination.writeBytes(array, 1);
            require(length == size && array[0] == 0 && array[size + 1] == 0
                            && Arrays.equals(wire, Arrays.copyOfRange(array, 1, size + 1)),
                    "array serialization");
            System.out.println(type + " array matched");
        } catch (ArrayIndexOutOfBoundsException error) {
            var site = error.getStackTrace();
            int i = site.length > 0 && site[0].getClassName().equals("java.lang.System")
                            && site[0].getMethodName().equals("arraycopy")
                    ? 1
                    : 0;
            require(destination.getPublicKey().length() == 32 && site.length > i
                            && site[i].getClassName().equals(Destination.class.getName())
                            && site[i].getMethodName().equals("writeBytes")
                            && site[i].getLineNumber() == 123,
                    "unexpected array exception");
            System.out.println(type + " Java array divergence at Destination.java:123");
        }
        System.out.println(type + " stream and signature matched " + size + " bytes");
    }

    private record SignedDestination(Destination destination, SigningPrivateKey privateKey) {}

    private static SignedDestination createSignedDestination(SigType type) throws Exception {
        var signingKeys = KeyGenerator.getInstance().generateSigningKeys(type);
        var signingPublicKey = (SigningPublicKey) signingKeys[0];
        var signingPrivateKey = (SigningPrivateKey) signingKeys[1];
        var destination = new Destination();
        var random = new SecureRandom();
        byte[] seed = new byte[32];
        random.nextBytes(seed);
        byte[] publicKeyBytes = new byte[PublicKey.KEYSIZE_BYTES];
        for (int i = 0; i < publicKeyBytes.length; i += seed.length) {
            System.arraycopy(
                    seed, 0, publicKeyBytes, i, Math.min(seed.length, publicKeyBytes.length - i));
        }
        destination.setPublicKey(new PublicKey(publicKeyBytes));
        destination.setSigningPublicKey(signingPublicKey);
        var certificate = new KeyCertificate(type);
        int publicKeyLen = type.getPubkeyLen();
        if (publicKeyLen < 128) {
            byte[] padding = new byte[128 - publicKeyLen];
            for (int i = 0; i < padding.length; i += seed.length) {
                System.arraycopy(seed, 0, padding, i, Math.min(seed.length, padding.length - i));
            }
            destination.setPadding(padding);
        } else if (publicKeyLen > 128) {
            System.arraycopy(signingPublicKey.getData(), 128, certificate.getPayload(),
                    KeyCertificate.HEADER_LENGTH, publicKeyLen - 128);
        }
        destination.setCertificate(certificate);
        return new SignedDestination(destination, signingPrivateKey);
    }

    private static void verifyJavaToNative(String binary, Path root) throws Exception {
        SigType[] types = {SigType.EdDSA_SHA512_Ed25519, SigType.ECDSA_SHA512_P521,
                SigType.ECDSA_SHA256_P256, SigType.ECDSA_SHA384_P384, SigType.RSA_SHA256_2048};
        var process = new ProcessBuilder(binary, "--verify")
                              .directory(root.toFile())
                              .redirectError(ProcessBuilder.Redirect.INHERIT)
                              .start();
        try (var output = new DataOutputStream(process.getOutputStream())) {
            for (var type : types) {
                var generated = createSignedDestination(type);
                var wireStream = new ByteArrayOutputStream();
                generated.destination().writeBytes(wireStream);
                byte[] wire = wireStream.toByteArray();
                var signature = DSAEngine.getInstance().sign(wire, generated.privateKey());
                require(signature != null && signature.length() == type.getSigLen()
                                && generated.destination().size() == wire.length,
                        "Java sign " + type);
                output.writeInt(wire.length + signature.length());
                output.write(wire);
                output.write(signature.getData());
            }
        }
        try {
            require(process.waitFor(30, TimeUnit.SECONDS) && process.exitValue() == 0,
                    "native verifier for Java destinations");
        } finally {
            if (process.isAlive())
                process.destroyForcibly().waitFor(5, TimeUnit.SECONDS);
        }
        System.out.println(
                "Native router verified " + types.length + " Java-signed destination types");
    }

    public static void main(String[] args) throws Exception {
        var permissions =
                PosixFilePermissions.asFileAttribute(PosixFilePermissions.fromString("rwx------"));
        Path root = Files.createTempDirectory("identity-", permissions);
        try {
            System.setProperty("i2p.dir.base", root.toString());
            System.setProperty("i2p.dir.config", root.toString());
            verifyJavaToNative(args[0], root);
            var process = new ProcessBuilder(args[0])
                                  .directory(root.toFile())
                                  .redirectError(ProcessBuilder.Redirect.INHERIT)
                                  .start();
            try (var frames = process.getInputStream()) {
                require(process.waitFor(30, TimeUnit.SECONDS) && process.exitValue() == 0,
                        "native producer");
                int expected = (391 + 64) + (395 + 132);
                var input = new ByteArrayInputStream(frames.readNBytes(expected + 1));
                require(input.available() == expected, "public frame lengths");
                compare(input, SigType.EdDSA_SHA512_Ed25519, 391);
                compare(input, SigType.ECDSA_SHA512_P521, 395);
                require(input.available() == 0, "unconsumed data");
            } finally {
                if (process.isAlive())
                    process.destroyForcibly().waitFor(5, TimeUnit.SECONDS);
            }
        } finally {
            try (var files = Files.walk(root)) {
                for (Path path : files.sorted(Comparator.reverseOrder()).toList())
                    Files.delete(path);
            }
        }
    }
}
