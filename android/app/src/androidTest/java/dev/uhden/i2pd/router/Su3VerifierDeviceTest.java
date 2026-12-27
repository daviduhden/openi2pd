/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyPairGenerator;
import java.security.MessageDigest;
import java.security.Signature;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import org.junit.Test;
import org.junit.runner.RunWith;

/** Isolated native extraction only. Test records never enter netDb. */
@RunWith(AndroidJUnit4.class)
public final class Su3VerifierDeviceTest {
    @Test
    public void isolatedSignedArchiveIsExtractedButNeverPublished() throws Exception {
        Su3Bridge.configure(ApplicationProvider.getApplicationContext());
        var buffer = new ByteArrayOutputStream();
        try (var zip = new ZipOutputStream(buffer)) {
            for (int i = 0; i < 3; i++) {
                byte[] candidate = new byte[3072];
                candidate[0] = (byte) i;
                var entry = new ZipEntry("fixture" + i);
                var crc = new CRC32();
                crc.update(candidate);
                entry.setMethod(ZipEntry.STORED);
                entry.setSize(candidate.length);
                entry.setCompressedSize(candidate.length);
                entry.setCrc(crc.getValue());
                zip.putNextEntry(entry);
                zip.write(candidate);
                zip.closeEntry();
            }
        }
        byte[] name = "fixture".getBytes(StandardCharsets.US_ASCII);
        var signed = ByteBuffer.allocate(40 + 16 + name.length + buffer.size());
        signed.put("I2Psu3".getBytes(StandardCharsets.US_ASCII));
        signed.putShort(8, (short) 4).putShort(10, (short) 256);
        signed.put(13, (byte) 16).put(15, (byte) name.length);
        signed.putLong(16, buffer.size()).put(27, (byte) 3);
        signed.position(56);
        signed.put(name).put(buffer.toByteArray());
        var generator = KeyPairGenerator.getInstance("RSA");
        generator.initialize(2048);
        var pair = generator.generateKeyPair();
        var signature = Signature.getInstance("NONEwithRSA");
        signature.initSign(pair.getPrivate());
        signature.update(MessageDigest.getInstance("SHA-256").digest(signed.array()));
        byte[] archive = ByteBuffer.allocate(signed.capacity() + 256)
                                 .put(signed.array())
                                 .put(signature.sign())
                                 .array();
        byte[] key = pair.getPublic().getEncoded();
        byte[][] records = Su3Bridge.extract(name, key, archive, false);
        assertNotNull(records);
        assertEquals(3, records.length);
        for (int i = 0; i < records.length; i++) {
            byte[] expected = new byte[3072];
            expected[0] = (byte) i;
            assertArrayEquals(expected, records[i]);
        }
        archive[archive.length - 1] ^= 1;
        assertNull(Su3Bridge.extract(name, key, archive, false));
    }

    @Test
    public void bindRefuseAndRebind() {
        Su3Bridge.configure(ApplicationProvider.getApplicationContext());
        assertTrue(Su3Bridge.ready());
        assertNull(Su3Bridge.extract(new byte[] {1}, new byte[] {2}, new byte[8193], true));
        assertTrue(Su3Bridge.ready());
    }
}
