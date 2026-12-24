/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: AndroidAbiPolicyTest.
 *
 * Source contract for the supported Android ABI allowlist.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.Test;

public final class AndroidAbiPolicyTest {
    @Test
    public void gradleAdmitsOnlyTheTwoSupportedSixtyFourBitAbis() throws Exception {
        String text = Files.readString(buildGradle());
        // The native graph and vcpkg prefixes exist only for arm64 and
        // x86_64; reject 32-bit selections fail closed in Gradle.
        assertFalse(text.contains("armeabi-v7a"));
        assertFalse(text.contains("'x86'"));
        assertTrue(text.contains(
                "def i2pdAbiCodes = ['arm64-v8a': 3, 'x86_64': 4]"));
        String selector =
                "['arm64-v8a', 'x86_64'].intersect(i2pdAbis)";
        assertTrue(text.contains("abiFilters(*" + selector + ")"));
        assertTrue(text.contains("include(*" + selector + ")"));
        // Split offsets stay 3/4 and universal stays max + 1 (5).
        assertTrue(text.contains(
                "output.versionCode.set(i2pdBaseVersionCode + i2pdAbiCodes.values().max() + 1)"));
    }

    private static Path buildGradle() {
        Path direct = Path.of("build.gradle");
        if (Files.exists(direct))
            return direct;
        Path nested = Path.of("android/app/build.gradle");
        if (Files.exists(nested))
            return nested;
        throw new AssertionError("Missing Android app build.gradle");
    }
}
