/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentMetadataJniTest.
 *
 * Device regressions for the native metadata bridge used by SAF
 * creation. Execution is reserved for manual Android CI.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.*;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;

@RunWith(AndroidJUnit4.class)
public final class TorrentMetadataJniTest {
    @BeforeClass
    public static void claimRouterNativeRole() {
        I2PD_JNI.loadLibraries();
        I2PD_JNI.claimRouterProcessRole();
    }

    private static byte[] utf8(String value) {
        return value.getBytes(StandardCharsets.UTF_8);
    }

    // String's repeat instance method is unavailable on API 29.
    private static String repeat(String value, int count) {
        StringBuilder result = new StringBuilder();
        for (int i = 0; i < count; ++i)
            result.append(value);
        return result.toString();
    }

    private static byte[][] seeds(String... values) {
        byte[][] result = new byte[values.length][];
        for (int i = 0; i < values.length; ++i)
            result[i] = utf8(values[i]);
        return result;
    }

    private static byte[][] distinctSeeds(int count) {
        byte[][] result = new byte[count][];
        for (int i = 0; i < count; ++i)
            result[i] = utf8("http://a.i2p/" + i);
        return result;
    }

    private static byte[][] longDistinctSeeds(int count) {
        String path = repeat("a", 2034);
        byte[][] result = new byte[count][];
        for (int i = 0; i < count; ++i)
            result[i] = utf8("http://a.i2p/" + path + (char) ('a' + i));
        return result;
    }

    @Test
    public void singleFileAndSharedBoundaryMetadata() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("abcdef"));
        byte[] single = I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[0][]);
        assertNotNull(single);
        assertTrue(new String(single, StandardCharsets.ISO_8859_1).contains("6:lengthi6e"));
        byte[] multi =
                I2PD_JNI.buildTorrentMetadata(utf8("folder"), new byte[][] {utf8("a"), utf8("b")},
                        new long[] {2, 4}, 1024 * 1024, digest, new byte[0][], false,
                        new byte[0], new byte[0], new byte[0][]);
        assertNotNull(multi);
        String encoded = new String(multi, StandardCharsets.ISO_8859_1);
        assertTrue(encoded.contains("5:filesl"));
        assertTrue(encoded.contains(new String(digest, StandardCharsets.ISO_8859_1)));
    }

    @Test
    public void rejectTraversalBadHashesAndOversizedLengths() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("a"));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("folder"), new byte[][] {utf8("../outside")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[0][]));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {-1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[0][]));
        // A single piece requires exactly one 20-byte digest.
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false,
                new byte[0], new byte[0], new byte[0][]));
        for (int size : new int[] {19, 21, 40}) {
            assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                    new long[] {1}, 1024 * 1024, java.util.Arrays.copyOf(digest, size),
                    new byte[0][], false, new byte[0], new byte[0], new byte[0][]));
        }
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {Long.MAX_VALUE}, 1024 * 1024, digest, new byte[0][], false,
                new byte[0], new byte[0], new byte[0][]));
        // A zero-length-only source yields no piece digest and fails closed.
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {0}, 1024 * 1024, new byte[0], new byte[0][], false,
                new byte[0], new byte[0], new byte[0][]));
    }

    @Test
    public void aggregatePathBudgetRejectsAmplificationFromManyValidPaths() throws Exception {
        I2PD_JNI.loadLibraries();
        String prefix = repeat(repeat("a", 255) + "/", 31);
        byte[][] paths = new byte[1100][];
        long[] lengths = new long[paths.length];
        java.util.Arrays.fill(lengths, 1);
        for (int i = 0; i < paths.length; ++i)
            paths[i] = utf8(prefix + repeat("b", 250) + i);
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(new byte[paths.length]);
        assertNull(I2PD_JNI.buildTorrentMetadata(
                utf8("folder"), paths, lengths, 1024 * 1024, digest, new byte[0][], false,
                new byte[0], new byte[0], new byte[0][]));
        // The individual paths remain valid below the aggregate cap.
        byte[] smallDigest = MessageDigest.getInstance("SHA-1").digest(new byte[2]);
        assertNotNull(
                I2PD_JNI.buildTorrentMetadata(utf8("folder"), new byte[][] {paths[0], paths[1]},
                        new long[] {1, 1}, 1024 * 1024, smallDigest, new byte[0][], false,
                        new byte[0], new byte[0], new byte[0][]));
    }

    @Test
    public void supplementaryNamesUseStandardUtf8RatherThanModifiedUtf8() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("a"));
        String supplementary = "\uD83D\uDE00";
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8(repeat(supplementary, 63)),
                new byte[][] {utf8("")}, new long[] {1}, 1024 * 1024, digest, new byte[0][],
                false, new byte[0], new byte[0], new byte[0][]));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8(repeat(supplementary, 64)),
                new byte[][] {utf8("")}, new long[] {1}, 1024 * 1024, digest, new byte[0][],
                false, new byte[0], new byte[0], new byte[0][]));
    }

    @Test
    public void safMetadataIsRecordedWithCreationDateAndBounded() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("abcdef"));
        byte[] withMetadata = I2PD_JNI.buildTorrentMetadata(utf8("source"),
                new byte[][] {utf8("")}, new long[] {6}, 1024 * 1024, digest, new byte[0][],
                false, utf8("hello\t\n"), utf8("openi2pd"), new byte[0][]);
        assertNotNull(withMetadata);
        String encoded = new String(withMetadata, StandardCharsets.ISO_8859_1);
        assertTrue(encoded.contains("7:comment7:hello\t\n"));
        assertTrue(encoded.contains("10:created by8:openi2pd"));
        assertTrue(encoded.contains("13:creation datei"));
        byte[] absent = I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[0][]);
        assertNotNull(absent);
        String absentEncoded = new String(absent, StandardCharsets.ISO_8859_1);
        assertFalse(absentEncoded.contains("7:comment"));
        assertFalse(absentEncoded.contains("10:created by"));
        assertFalse(absentEncoded.contains("8:url-list"));
        assertTrue(absentEncoded.contains("13:creation datei"));
        byte[] longestComment = new byte[1024];
        java.util.Arrays.fill(longestComment, (byte) 'a');
        byte[] longestCreated = new byte[255];
        java.util.Arrays.fill(longestCreated, (byte) 'b');
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, longestComment,
                longestCreated, new byte[0][]));
        byte[] tooLongComment = new byte[1025];
        java.util.Arrays.fill(tooLongComment, (byte) 'a');
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, tooLongComment,
                new byte[0], new byte[0][]));
        byte[] tooLongCreated = new byte[256];
        java.util.Arrays.fill(tooLongCreated, (byte) 'b');
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                tooLongCreated, new byte[0][]));
        for (byte[] invalid : new byte[][] {new byte[] {(byte) 0xc3, 0x28}, new byte[] {0x01},
                     new byte[] {0x7f}, new byte[] {(byte) 0xc2, (byte) 0x80},
                     new byte[] {(byte) 0xed, (byte) 0xa0, (byte) 0x80}}) {
            assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                    new long[] {6}, 1024 * 1024, digest, new byte[0][], false, invalid,
                    new byte[0], new byte[0][]));
            assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                    new long[] {6}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                    invalid, new byte[0][]));
        }
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, null, new byte[0],
                new byte[0][]));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {6}, 1024 * 1024, digest, new byte[0][], false, new byte[0], null,
                new byte[0][]));
    }

    @Test
    public void urlListEncodesPublicSeedsAndOmitsWhenAbsent() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("a"));
        byte[] withSeeds = I2PD_JNI.buildTorrentMetadata(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 1024 * 1024, digest, new byte[0][],
                false, new byte[0], new byte[0],
                seeds("http://a.i2p/x", "http://b.i2p/y"));
        assertNotNull(withSeeds);
        String encoded = new String(withSeeds, StandardCharsets.ISO_8859_1);
        assertTrue(encoded.contains(
                "8:url-listl14:http://a.i2p/x14:http://b.i2p/ye"));
        byte[] absent = I2PD_JNI.buildTorrentMetadata(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 1024 * 1024, digest, new byte[0][],
                false, new byte[0], new byte[0], new byte[0][]);
        assertNotNull(absent);
        assertFalse(new String(absent, StandardCharsets.ISO_8859_1).contains("8:url-list"));
    }

    @Test
    public void trackerTiersArePreservedAndLegacyFlatStaysPerTracker() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("a"));
        String a = "http://a.i2p/announce";
        String b = "http://b.i2p/announce";
        String c = "udp://c.i2p:6969/announce";
        byte[][] trackers = seeds(a, b, c);
        byte[] grouped = I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 16 * 1024, digest, trackers, false,
                new byte[0], new byte[0], new byte[0][], new int[] {0, 0, 1});
        assertNotNull(grouped);
        String encoded = new String(grouped, StandardCharsets.ISO_8859_1);
        assertTrue(encoded.contains("13:announce-listll21:" + a + "21:" + b + "el25:" + c
                + "ee"));
        // Legacy wrapper keeps every tracker as its own tier.
        byte[] legacy = I2PD_JNI.buildTorrentMetadata(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 16 * 1024, digest, trackers, false,
                new byte[0], new byte[0], new byte[0][]);
        assertNotNull(legacy);
        String legacyEncoded = new String(legacy, StandardCharsets.ISO_8859_1);
        assertTrue(legacyEncoded.contains("13:announce-listll21:" + a + "el21:" + b + "el25:"
                + c + "ee"));
        // Null tier indexes still mean the legacy one-tracker-per-tier
        // layout; invalid indexes and mismatched lengths fail closed.
        assertNotNull(I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 16 * 1024, digest, seeds(a), false,
                new byte[0], new byte[0], new byte[0][], null));
        for (int[] invalid : new int[][] {{}, {0, 1}, {0, 2}, {1}, {-1}}) {
            assertNull(java.util.Arrays.toString(invalid),
                    I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                            new byte[][] {utf8("")}, new long[] {1}, 16 * 1024, digest,
                            seeds(a), false, new byte[0], new byte[0], new byte[0][], invalid));
        }
        // The native tier index validation accepts max 32 trackers and
        // contiguous tiers only; 16 KiB..64 MiB piece sizes are admitted.
        byte[][] two = seeds(a, b);
        assertNotNull(I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 16 * 1024, digest, two, false,
                new byte[0], new byte[0], new byte[0][], new int[] {0, 0}));
        assertNotNull(I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 64 * 1024 * 1024, digest, two, false,
                new byte[0], new byte[0], new byte[0][], new int[] {0, 1}));
        assertNull(I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 64 * 1024 * 1024 + 1, digest, two,
                false, new byte[0], new byte[0], new byte[0][], new int[] {0, 0}));
        assertNull(I2PD_JNI.buildTorrentMetadataTiered(utf8("source"),
                new byte[][] {utf8("")}, new long[] {1}, 8192, digest, two, false,
                new byte[0], new byte[0], new byte[0][], new int[] {0, 0}));
    }

    @Test
    public void webSeedsRejectPrivateInvalidNullAndOversizedOperands() throws Exception {
        I2PD_JNI.loadLibraries();
        byte[] digest = MessageDigest.getInstance("SHA-1").digest(utf8("a"));
        byte[] seed = utf8("http://a.i2p/x");
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, seeds("http://t.i2p/announce"), true,
                new byte[0], new byte[0], seeds("http://a.i2p/x")));
        for (String invalid : new String[] {"", "https://a.i2p/x", "HTTP://a.i2p/x",
                     "http://a.i2p", "http://a.i2p//x", "http://example.com/x",
                     "http://a..i2p/x", "http://.a.i2p/x", "http://a.i2p./x",
                     "http://u:p@a.i2p/x", "http://a.i2p/x?q", "http://a.i2p/x#f",
                     "http://a.i2p/%zz", "http://a.i2p/%2", "http://a.i2p:0/x",
                     "http://a.i2p:65536/x", "http://a.i2p:/x", "http://a.i2p:8x/x",
                     "http://a.i2p/x\n", " http://a.i2p/x", "http://a.i2p/x|y",
                     "http://a.i2p/\u00e9"}) {
            assertNull(invalid, I2PD_JNI.buildTorrentMetadata(utf8("source"),
                    new byte[][] {utf8("")}, new long[] {1}, 1024 * 1024, digest,
                    new byte[0][], false, new byte[0], new byte[0], seeds(invalid)));
        }
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], null));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[][] {null}));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], seeds("http://a.i2p/x", "http://a.i2p/x")));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[][] {new byte[] {(byte) 0xc3, 0x28}}));
        String longest = "http://a.i2p/" + repeat("a", 2035);
        assertEquals(2048, longest.length());
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], seeds(longest)));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], seeds(longest + "a")));
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], distinctSeeds(32)));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], distinctSeeds(33)));
        // Seven maximum-length seeds fit the raw 16 KiB url-list budget;
        // an eighth exceeds it even though fewer than 32 are present.
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], longDistinctSeeds(7)));
        assertNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], longDistinctSeeds(8)));
        assertNotNull(I2PD_JNI.buildTorrentMetadata(utf8("source"), new byte[][] {utf8("")},
                new long[] {1}, 1024 * 1024, digest, new byte[0][], false, new byte[0],
                new byte[0], new byte[][] {seed}));
    }
}
