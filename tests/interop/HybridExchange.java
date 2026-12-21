/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only Java endpoint for the hybrid Noise matrix.
 */

import com.southernstorm.noise.protocol.HandshakeState;
import com.southernstorm.noise.protocol.NoiseInit.PatternID;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import net.i2p.crypto.EncType;
import net.i2p.crypto.KeyFactory;
import net.i2p.crypto.KeyGenerator;
import net.i2p.router.crypto.pqc.MLKEM;

/** Use the pinned router's state machine, independently of native lengths. */
public final class HybridExchange {
    private static final PatternID[][] PATTERNS = {
        {PatternID.XKHFS_512, PatternID.XKHFS_768, PatternID.XKHFS_1024},
        {PatternID.XKHFS_512_SSU2, PatternID.XKHFS_768_SSU2},
        {PatternID.IKHFS_512, PatternID.IKHFS_768, PatternID.IKHFS_1024}
    };
    private static final KeyFactory[] FACTORIES = {
        MLKEM.MLKEM512KeyFactory, MLKEM.MLKEM768KeyFactory, MLKEM.MLKEM1024KeyFactory
    };
    private static final int[] REQUEST = {880, 1264, 1648};
    private static final int[] RESPONSE = {848, 1168, 1648};

    private static void require(boolean valid) {
        if (!valid) throw new IllegalStateException("Hybrid transcript mismatch");
    }

    private static void exchange(String binary, int family, int rank, boolean alice, int padded)
            throws Exception {
        var pattern = PATTERNS[family][rank];
        System.out.printf("Java 2.14.1 %s Java initiator=%b max padding=%d%n", pattern, alice, padded);
        var state = new HandshakeState(pattern,
                alice ? HandshakeState.INITIATOR : HandshakeState.RESPONDER,
                () -> KeyGenerator.getInstance().generatePKIKeys(EncType.ECIES_X25519), FACTORIES[rank]);
        var peer = new ProcessBuilder(binary).redirectError(ProcessBuilder.Redirect.INHERIT).start();
        try (var input = new DataInputStream(peer.getInputStream());
             var output = new DataOutputStream(peer.getOutputStream())) {
            output.writeByte(family);
            output.writeByte(rank);
            output.writeByte(alice ? 0 : 1);
            output.writeByte(padded);
            output.flush();
            state.getLocalKeyPair().generateKeyPair();
            var bob = new byte[32];
            if (alice) {
                input.readFully(bob);
                state.getRemotePublicKey().setPublicKey(bob, 0);
            } else {
                state.getLocalKeyPair().getPublicKey(bob, 0);
                output.write(bob);
                output.flush();
            }
            state.start();
            boolean ik = family == 2;
            for (int step = 1; step <= (ik ? 2 : 3); ++step) {
                int length = switch (step) {
                    case 1 -> REQUEST[rank] + (ik ? 48 : 0);
                    case 2 -> RESPONSE[rank];
                    default -> 80;
                };
                var payload = new byte[16];
                boolean send = (step != 2) == alice;
                if (send) {
                    Arrays.fill(payload, (byte) step);
                    var wire = new byte[4096];
                    require(state.writeMessage(wire, 0, payload, 0, payload.length) == length);
                    output.write(wire, 0, length);
                    output.flush();
                } else {
                    var wire = new byte[length];
                    input.readFully(wire);
                    require(state.readMessage(wire, 0, length, payload, 0) == payload.length);
                    for (byte value : payload) require(value == step);
                }
                if (padded != 0 && step <= 2) {
                    var padding = new byte[length];
                    if (send) {
                        output.write(padding);
                        output.flush();
                    } else {
                        input.readFully(padding);
                    }
                    state.mixHash(padding, 0, length);
                }
            }
            var pair = state.split();
            try {
                for (int direction = 0; direction < 2; ++direction) {
                    int[] sizes = family == 1 ? new int[] {1, 1408, 1440, 1} : new int[] {1, 16, 1024, 1};
                    for (int sequence = 0; sequence < sizes.length; ++sequence) {
                        var plain = new byte[sizes[sequence]];
                        var wire = new byte[plain.length + 16];
                        byte marker = (byte) (42 + direction * sizes.length + sequence);
                        if (alice == (direction == 0)) {
                            Arrays.fill(plain, marker);
                            require(pair.getSender().encryptWithAd(null, 0, 0, plain, 0, wire, 0,
                                    plain.length) == wire.length);
                            output.write(wire);
                            output.flush();
                        } else {
                            input.readFully(wire);
                            // The pinned receiver advances only on success.
                            var damaged = wire.clone();
                            damaged[damaged.length - 1] ^= 1;
                            try {
                                pair.getReceiver().decryptWithAd(null, 0, 0,
                                        damaged, 0, plain, 0, damaged.length);
                                throw new AssertionError("Accepted modified record");
                            } catch (javax.crypto.BadPaddingException expected) {
                                // Authenticate the original at the same nonce.
                            }
                            require(pair.getReceiver().decryptWithAd(null, 0, 0, wire, 0, plain, 0,
                                    wire.length) == plain.length);
                            for (byte value : plain) require(value == marker);
                        }
                    }
                }
            } finally {
                pair.destroy();
            }
            require(peer.waitFor(5, TimeUnit.SECONDS) && peer.exitValue() == 0 && input.read() == -1);
            System.out.println("Both split directions authenticated");
        } finally {
            peer.destroyForcibly();
            state.destroy();
        }
    }

    /** Run every supported Java pattern with either side initiating. */
    public static void main(String[] args) throws Exception {
        for (int family = 0; family < PATTERNS.length; ++family)
            for (int rank = 0; rank < PATTERNS[family].length; ++rank)
                for (int padded = 0; padded <= (family == 0 ? 1 : 0); ++padded)
                    for (boolean alice : new boolean[] {true, false})
                        exchange(args[0], family, rank, alice, padded);
    }
}
