/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: compare public destination encodings against Java.
 */

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import net.i2p.crypto.DSAEngine;
import net.i2p.crypto.SigType;
import net.i2p.data.Destination;
import net.i2p.data.Signature;

/** Exercise the stream and array APIs independently on signed native bytes. */
public final class IdentityExchange {
    private static void require(boolean valid, String phase) {
        if (!valid) throw new IllegalStateException(phase);
    }

    private static void compare(ByteArrayInputStream input, SigType type, int size) throws Exception {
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
                    && Arrays.equals(wire, Arrays.copyOfRange(array, 1, size + 1)), "array serialization");
            System.out.println(type + " array matched");
        } catch (ArrayIndexOutOfBoundsException error) {
            var site = error.getStackTrace();
            int i = site.length > 0 && site[0].getClassName().equals("java.lang.System")
                    && site[0].getMethodName().equals("arraycopy") ? 1 : 0;
            require(destination.getPublicKey().length() == 32 && site.length > i
                    && site[i].getClassName().equals(Destination.class.getName())
                    && site[i].getMethodName().equals("writeBytes") && site[i].getLineNumber() == 123,
                    "unexpected array exception");
            System.out.println(type + " Java array divergence at Destination.java:123");
        }
        System.out.println(type + " stream and signature matched " + size + " bytes");
    }

    public static void main(String[] args) throws Exception {
        var root = Files.createTempDirectory("identity-");
        System.setProperty("i2p.dir.base", root.toString());
        System.setProperty("i2p.dir.config", root.toString());
        var process = new ProcessBuilder(args[0]).directory(root.toFile())
                .redirectError(ProcessBuilder.Redirect.INHERIT).start();
        try (var frames = process.getInputStream()) {
            require(process.waitFor(30, TimeUnit.SECONDS) && process.exitValue() == 0, "native producer");
            var input = new ByteArrayInputStream(frames.readNBytes(983));
            require(input.available() == 982, "public frame lengths");
            compare(input, SigType.EdDSA_SHA512_Ed25519, 391);
            compare(input, SigType.ECDSA_SHA512_P521, 395);
            require(input.available() == 0, "unconsumed data");
        } finally {
            if (process.isAlive()) process.destroyForcibly().waitFor(5, TimeUnit.SECONDS);
        }
    }
}
