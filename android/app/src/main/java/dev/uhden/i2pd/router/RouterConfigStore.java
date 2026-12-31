/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterConfigStore.
 *
 * Singleton accessor for the app-private {@code i2pd.conf} with
 * size-bounded reads and atomic write + fsync + rename updates. The
 * editor is line based so comments and unknown options survive, and
 * keys or values that name secrets or could inject a section or option
 * are rejected.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.security.SecureRandom;
import java.util.Locale;
import java.util.Objects;

/*
 * Central safe access to the daemon's {@code i2pd.conf}.
 *
 * <p>The selected router data directory follows the shared
 * internal-first storage policy: fresh installs use app-internal
 * storage, while a validated legacy external installation remains
 * selected until the daemon migrates it atomically. Reads are size
 * bounded and writes are atomic (write + fsync + rename). The editor is
 * line based so comments and unknown options are preserved; it never
 * serialises the whole INI through a object model that could drop
 * keys.</p>
 *
 * <p>Keys and values are validated to prevent section/option injection.
 * Keys that name key material, passwords or other secrets are refused
 * outright. This editor owns the UI configuration file. The router
 * service reads the atomically replaced file in its own process.</p>
 */
public final class RouterConfigStore {
    private static final String TAG = "RouterConfigStore";
    private static final String CONFIG_FILE_NAME = "i2pd.conf";
    private static final String TEMP_SUFFIX = ".tmp-";
    private static final long MAX_CONFIG_BYTES = 1024L * 1024L;
    private static final int MAX_KEY_LENGTH = 128;
    private static final int MAX_VALUE_LENGTH = 512;
    private static final SecureRandom RANDOM = new SecureRandom();

    private static volatile RouterConfigStore instance;

    /* How a changed option becomes active in the running router. */
    public enum ApplyMode {
        /* Takes effect without restarting the router. */
        HOT,
        /* The router must be restarted. */
        RESTART,
        /* Re-read tunnels.d / tunnels.conf without a full restart. */
        RELOAD_TUNNELS
    }

    private final Context appContext;
    private volatile DaemonWrapper.DataDirStatus dataDirStatus =
            DaemonWrapper.DataDirStatus.pending;

    private RouterConfigStore(Context context) {
        Context app = context.getApplicationContext();
        this.appContext = app == null ? context : app;
    }

    /*
     * Process-wide store for the daemon's {@code i2pd.conf}, created
     * once under the class lock and bound to the application context.
     *
     * <p>Every read and write acquires the cross-process router data
     * lock and opens the selected file with no-follow checks, so call
     * them from a worker. The settings screen keeps all access on one
     * background executor and only touches views back on the main
     * thread.</p>
     */
    public static RouterConfigStore get(Context context) {
        Objects.requireNonNull(context, "context");
        RouterConfigStore local = instance;
        if (local == null) {
            synchronized (RouterConfigStore.class) {
                local = instance;
                if (local == null) {
                    local = new RouterConfigStore(context);
                    instance = local;
                }
            }
        }
        return local;
    }

    /* Read a string option, or {@code def} when absent/invalid. */
    public synchronized String getString(String key, String def) {
        if (!isSafeKey(key) || isSecretKey(key)) {
            return def;
        }
        final String canonical = canonicalKey(key);
        try {
            return DaemonWrapper.withDataDirLock(appContext, () -> {
                File configFile = resolveConfigFileLocked();
                String text = readConfigText(configFile);
                String value = findLastValue(text, canonical);
                return value == null ? def : value;
            });
        } catch (IOException | RuntimeException failure) {
            markUnsafe();
            return def;
        }
    }

    /* Read a boolean option, or {@code def} when absent/invalid. */
    public synchronized boolean getBoolean(String key, boolean def) {
        return parseBoolean(getString(key, null), def);
    }

    /*
     * Normalize the Settings listening-port display value to the numeric
     * value the native Config parser expects. The daemon parses
     * {@code port} as uint16_t where 0 selects automatic port selection;
     * symbolic {@code auto} must never be written to i2pd.conf.
     */
    public static String normalizeRouterPortForStorage(String value) {
        if (value == null) {
            return "";
        }
        String trimmed = value.trim();
        if ("auto".equalsIgnoreCase(trimmed)) {
            return "0";
        }
        if (isValidPort(trimmed)) {
            return Integer.toString(Integer.parseInt(significantPortDigits(trimmed)));
        }
        return trimmed;
    }

    /** Validate a numeric uint16_t port after stripping leading zeros. */
    public static boolean isValidPort(String value) {
        if (value == null || value.isEmpty() || !allDigits(value)) {
            return false;
        }
        String significant = significantPortDigits(value);
        if (significant.length() > 5) {
            return false;
        }
        int port = Integer.parseInt(significant);
        return port >= 0 && port <= 65535;
    }

    private static String significantPortDigits(String digits) {
        int first = 0;
        while (first < digits.length() - 1 && digits.charAt(first) == '0') {
            first++;
        }
        return digits.substring(first);
    }

    /*
     * Convert a stored native port value back to the Settings display
     * value. A stored 0 is automatic port selection; legacy symbolic
     * values remain displayable and normalize to 0 on the next save.
     */
    public static String displayRouterPort(String stored) {
        if (stored == null) {
            return "auto";
        }
        String trimmed = stored.trim();
        if (trimmed.isEmpty() || "auto".equalsIgnoreCase(trimmed)) {
            return "auto";
        }
        String normalized = normalizeRouterPortForStorage(trimmed);
        if ("0".equals(normalized)) {
            return "auto";
        }
        return isValidPort(trimmed) ? normalized : trimmed;
    }

    private static boolean allDigits(String value) {
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            if (c < '0' || c > '9') {
                return false;
            }
        }
        return true;
    }

    /*
     * Parse the INI boolean spellings accepted by i2pd. Kept static and
     * Android-free so the settings loader can parse values off the main
     * thread and so the rule is covered by a pure-JVM test.
     */
    public static boolean parseBoolean(String value, boolean def) {
        if (value == null) {
            return def;
        }
        return switch (value.trim().toLowerCase(Locale.ROOT)) {
            case "1", "true", "yes", "on" -> true;
            case "0", "false", "no", "off" -> false;
            default -> def;
        };
    }

    /*
     * Validate and write one option. Existing comments, sections and
     * unknown keys are preserved. Returns {@code false} for unsafe
     * input, oversized files or I/O failure.
     */
    public synchronized boolean setOption(String key, String value) {
        if (!isSafeKey(key) || !isSafeValue(value) || isSecretKey(key)) {
            return false;
        }
        final String canonical = canonicalKey(key);
        if ("port".equals(canonical)) {
            value = normalizeRouterPortForStorage(value);
        }
        final String storedValue = value;
        try {
            return DaemonWrapper.withDataDirLock(appContext, () -> {
                File configFile = resolveConfigFileLocked();
                String text = readConfigText(configFile);
                if (text.isEmpty()
                        && !Files.isRegularFile(
                                configFile.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                    // First edit before the service copied the bundled
                    // assets. Seed from the asset so the write does not
                    // hide the entire default configuration.
                    String seed = readBundledConfig();
                    if (seed != null) {
                        text = seed;
                    }
                }
                String updated = updateOption(text, canonical, storedValue);
                if (updated == null) {
                    return false;
                }
                byte[] bytes = updated.getBytes(StandardCharsets.UTF_8);
                if (bytes.length > MAX_CONFIG_BYTES) {
                    Log.e(TAG, "refusing to write oversized configuration");
                    return false;
                }
                writeAtomically(configFile, bytes);
                return true;
            });
        } catch (IOException | RuntimeException failure) {
            markUnsafe();
            return false;
        }
    }

    /** Current selected router data-directory status for diagnostics. */
    public DaemonWrapper.DataDirStatus getDataDirStatus() {
        return dataDirStatus;
    }

    /** Localized resource for the selected data-directory status. */
    public int getDataDirStatusResourceId() {
        return dataDirStatus.getStatusStringResourceId();
    }

    /**
     * How a changed option becomes visible to the running router.
     *
     * <p>The log level is hot: {@link SettingsFragment} writes the
     * exact same closed value to the file and also hands it to the
     * running logger through {@link RouterService}'s typed worker
     * action, so no restart is needed. Every other option is
     * conservatively {@link ApplyMode#RESTART} except tunnel
     * configuration files.</p>
     */
    public ApplyMode applyModeFor(String key) {
        if (key == null || key.isEmpty()) {
            return ApplyMode.RESTART;
        }
        String lower = canonicalKey(key.toLowerCase(Locale.ROOT));
        if ("loglevel".equals(lower)) {
            return ApplyMode.HOT;
        }
        if (lower.startsWith("tunnels.") || "tunnelsdir".equals(lower) || "tunnels".equals(lower)) {
            return ApplyMode.RELOAD_TUNNELS;
        }
        return ApplyMode.RESTART;
    }

    /*
     * Value validation shared by settings and direct callers.
     *
     * <p>Rejects empty values, control characters and the INI injection
     * characters {@code = # ;}. Whitespace at either end is rejected so
     * a value cannot accidentally become a different option. Brackets
     * remain legal inside a value so IPv6 literals can be written.</p>
     */
    public static boolean isSafeValue(String value) {
        if (value == null || value.isEmpty() || value.length() > MAX_VALUE_LENGTH) {
            return false;
        }
        char first = value.charAt(0);
        char last = value.charAt(value.length() - 1);
        if (Character.isWhitespace(first) || Character.isWhitespace(last)) {
            return false;
        }
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            // '[' and ']' are allowed inside a value (IPv6 literals); a
            // section header would have to start the line, which the
            // writer never produces for a value.
            if (c == '\r' || c == '\n' || c == '=' || c == '#' || c == ';'
                    || Character.isISOControl(c)) {
                return false;
            }
        }
        return true;
    }

    /*
     * Legacy settings used {@code log} for the router's {@code
     * loglevel} option. Keep that alias so an existing
     * PreferenceFragment key continues to edit the real INI key instead
     * of adding an ignored {@code log} line.
     */
    private static String canonicalKey(String key) {
        return "log".equals(key) ? "loglevel" : key;
    }

    private static boolean isSafeKey(String key) {
        if (key == null || key.isEmpty() || key.length() > MAX_KEY_LENGTH) {
            return false;
        }
        if (key.charAt(0) == '.' || key.charAt(key.length() - 1) == '.') {
            return false;
        }
        if (key.contains("..")) {
            return false;
        }
        for (int i = 0; i < key.length(); i++) {
            char c = key.charAt(i);
            boolean allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                    || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
            if (!allowed) {
                return false;
            }
        }
        return true;
    }

    /*
     * Refuse to read or write key material/passwords through this
     * store.
     */
    private static boolean isSecretKey(String key) {
        if (key == null) {
            return true;
        }
        String lower = key.toLowerCase(Locale.ROOT);
        return lower.contains("secret") || lower.contains("password")
                || lower.contains("passphrase") || lower.contains("privatekey")
                || lower.contains("private_key") || lower.contains("keystore")
                || lower.endsWith(".keys") || "keys".equals(lower) || lower.contains("auth");
    }

    private String readConfigText(File file) throws IOException {
        byte[] bytes = readRegularOrNull(file, MAX_CONFIG_BYTES);
        return bytes == null ? "" : new String(bytes, StandardCharsets.UTF_8);
    }

    private String readBundledConfig() {
        try (InputStream in = appContext.getAssets().open(CONFIG_FILE_NAME)) {
            return readBounded(in);
        } catch (IOException e) {
            Log.w(TAG, "bundled configuration unavailable", e);
            return null;
        }
    }

    private static String readBounded(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream(4096);
        byte[] buffer = new byte[4096];
        int read;
        long total = 0L;
        while ((read = in.read(buffer)) != -1) {
            if (read <= 0 || read > buffer.length)
                throw new IOException("Invalid configuration read count");
            total += read;
            if (total > MAX_CONFIG_BYTES) {
                throw new IOException("configuration file is too large");
            }
            out.write(buffer, 0, read);
        }
        return out.toString(StandardCharsets.UTF_8.name());
    }

    /*
     * Return the last assignment for {@code flatKey}, matching both
     * {@code key = value} at top level and {@code [section] key =
     * value}. Boost.Program_options uses the last duplicate, so the
     * same rule is used here.
     */
    private static String findLastValue(String text, String flatKey) {
        String[] lines = text.split("\n", -1);
        String section = "";
        String value = null;
        for (String line : lines) {
            String trimmed = line.trim();
            if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) {
                continue;
            }
            if (isSectionHeader(trimmed)) {
                section = sectionName(trimmed);
                continue;
            }
            int equals = line.indexOf('=');
            if (equals <= 0) {
                continue;
            }
            String key = line.substring(0, equals).trim();
            String flat = section.isEmpty() ? key : section + "." + key;
            if (flat.equals(flatKey)) {
                value = line.substring(equals + 1).trim();
            }
        }
        return value;
    }

    private static String updateOption(String text, String flatKey, String value) {
        String[] lines = text.split("\n", -1);
        String section = "";
        int match = -1;
        String matchKey = null;
        String matchIndent = "";

        for (int i = 0; i < lines.length; i++) {
            String line = lines[i];
            String trimmed = line.trim();
            if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) {
                continue;
            }
            if (isSectionHeader(trimmed)) {
                section = sectionName(trimmed);
                continue;
            }
            int equals = line.indexOf('=');
            if (equals <= 0) {
                continue;
            }
            String key = line.substring(0, equals).trim();
            String flat = section.isEmpty() ? key : section + "." + key;
            if (flat.equals(flatKey)) {
                match = i;
                matchKey = key;
                matchIndent = leadingWhitespace(line);
            }
        }

        StringBuilder result =
                new StringBuilder(text.length() + flatKey.length() + value.length() + 8);
        if (match >= 0) {
            for (int i = 0; i < lines.length; i++) {
                if (i > 0) {
                    result.append('\n');
                }
                if (i == match) {
                    result.append(matchIndent).append(matchKey).append(" = ").append(value);
                } else {
                    result.append(lines[i]);
                }
            }
            return result.toString();
        }

        // New options must not be appended blindly at EOF: if the file
        // ends inside [section], the line would silently become
        // section.key. Insert before the first section (dotted keys are
        // valid at top level), or at EOF only when the file has no
        // section.
        int insertAt = lines.length;
        for (int i = 0; i < lines.length; i++) {
            if (isSectionHeader(lines[i].trim())) {
                insertAt = i;
                break;
            }
        }
        boolean first = true;
        for (int i = 0; i <= lines.length; i++) {
            if (i == insertAt) {
                if (!first) {
                    result.append('\n');
                }
                result.append(flatKey).append(" = ").append(value);
                first = false;
            }
            if (i < lines.length) {
                if (!(i == lines.length - 1 && lines[i].isEmpty())) {
                    if (!first) {
                        result.append('\n');
                    }
                    result.append(lines[i]);
                    first = false;
                }
            }
        }
        if (result.length() > 0) {
            result.append('\n');
        }
        return result.toString();
    }

    private File resolveConfigFileLocked() throws IOException {
        DaemonWrapper.DataDirPolicy.Selection selection =
                DaemonWrapper.resolveDataDirSelection(appContext);
        dataDirStatus = selection.status();
        if (!DaemonWrapper.isInsideAppStorage(appContext, selection.dataDir())) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "configuration directory escaped app storage");
        }
        return DaemonWrapper.resolveDataFileInDirectory(
                selection.dataDir(), CONFIG_FILE_NAME, DaemonWrapper.appOwnerCheck());
    }

    private void markUnsafe() {
        dataDirStatus = DaemonWrapper.DataDirStatus.unsafe;
        Log.w(TAG, "router configuration storage rejected");
    }

    private static byte[] readRegularOrNull(File file, long maxBytes) throws IOException {
        final int readFlags = android.system.OsConstants.O_RDONLY
                | android.system.OsConstants.O_NOFOLLOW
                | android.system.OsConstants.O_CLOEXEC;
        FileDescriptor descriptor = null;
        try {
            try {
                descriptor = android.system.Os.open(file.getAbsolutePath(), readFlags, 0);
            } catch (android.system.ErrnoException error) {
                if (error.errno == android.system.OsConstants.ENOENT) {
                    return null;
                }
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "unable to open configuration", error);
            }
            android.system.StructStat stat = android.system.Os.fstat(descriptor);
            if (!android.system.OsConstants.S_ISREG(stat.st_mode)) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration is not a regular file");
            }
            if (stat.st_uid != android.os.Process.myUid()) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration owner mismatch");
            }
            if (stat.st_size < 0L || stat.st_size > maxBytes) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration exceeds size limit");
            }
            ByteArrayOutputStream output = new ByteArrayOutputStream(
                    (int) Math.min(stat.st_size, 8192L));
            byte[] buffer = new byte[8192];
            long total = 0L;
            FileInputStream input = new FileInputStream(descriptor);
            descriptor = null;
            try (input) {
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (count <= 0 || count > buffer.length) {
                        throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                                "invalid configuration read count");
                    }
                    total += count;
                    if (total > maxBytes) {
                        throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                                "configuration exceeds size limit");
                    }
                    output.write(buffer, 0, count);
                }
            }
            if (total != stat.st_size) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration changed during read");
            }
            return output.toByteArray();
        } catch (android.system.ErrnoException error) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to inspect configuration", error);
        } catch (DaemonWrapper.DataDirPolicy.UnsafeDataException unsafe) {
            throw unsafe;
        } catch (IOException | RuntimeException failure) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to read configuration", failure);
        } finally {
            if (descriptor != null) {
                closeDescriptorQuietly(descriptor);
            }
        }
    }

    private static void writeAtomically(File file, byte[] bytes) throws IOException {
        File directory = file.getParentFile();
        if (directory == null) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "configuration directory is unavailable");
        }
        boolean createdDirectory = false;
        try {
            createdDirectory = !directory.isDirectory();
            if (createdDirectory && !directory.mkdirs()) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration directory is unavailable");
            }
            BasicFileAttributes dirAttrs = Files.readAttributes(
                    directory.toPath(), BasicFileAttributes.class,
                    LinkOption.NOFOLLOW_LINKS);
            if (dirAttrs.isSymbolicLink() || !dirAttrs.isDirectory()) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration directory is not a regular directory");
            }
            if (!DaemonWrapper.appOwnerCheck().isOwnedByApp(directory.toPath())) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "configuration directory owner mismatch");
            }
        } catch (DaemonWrapper.DataDirPolicy.UnsafeDataException unsafe) {
            throw unsafe;
        } catch (IOException | RuntimeException failure) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to validate configuration directory", failure);
        }

        /*
         * File contents are fsynced before the atomic rename. Once the
         * rename succeeds the write is committed and cannot be rolled
         * back; directory/parent fsync failures are logged warnings, not
         * save failures. If a directory fsync fails, the replaced file is
         * visible immediately but its rename metadata may not survive a
         * power loss.
         */
        File temporary = null;
        FileDescriptor descriptor = null;
        boolean committed = false;
        try {
            String token = Long.toHexString(RANDOM.nextLong())
                    + Long.toHexString(RANDOM.nextLong());
            temporary = new File(directory, file.getName() + TEMP_SUFFIX + token);
            final int flags = android.system.OsConstants.O_WRONLY
                    | android.system.OsConstants.O_CREAT
                    | android.system.OsConstants.O_EXCL
                    | android.system.OsConstants.O_NOFOLLOW
                    | android.system.OsConstants.O_CLOEXEC;
            descriptor = android.system.Os.open(
                    temporary.getAbsolutePath(), flags, 0600);
            android.system.StructStat stat = android.system.Os.fstat(descriptor);
            if (!android.system.OsConstants.S_ISREG(stat.st_mode)
                    || stat.st_uid != android.os.Process.myUid()
                    || (stat.st_mode & 0777) != 0600) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "unsafe configuration temporary file");
            }
            FileOutputStream output = new FileOutputStream(descriptor);
            descriptor = null;
            try (output) {
                output.write(bytes);
                output.flush();
                output.getFD().sync();
            }
            android.system.Os.rename(
                    temporary.getAbsolutePath(), file.getAbsolutePath());
            committed = true;
            temporary = null;
            try {
                fsyncDirectory(directory);
            } catch (IOException | RuntimeException failure) {
                Log.w(TAG, "configuration directory sync was not confirmed after replace");
            }
            if (createdDirectory && directory.getParentFile() != null) {
                try {
                    fsyncDirectory(directory.getParentFile());
                } catch (IOException | RuntimeException failure) {
                    Log.w(TAG, "configuration parent directory sync was not confirmed");
                }
            }
        } catch (android.system.ErrnoException error) {
            if (committed) {
                Log.w(TAG, "post-rename configuration handling failed");
                return;
            }
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to write configuration", error);
        } catch (DaemonWrapper.DataDirPolicy.UnsafeDataException unsafe) {
            if (committed) {
                Log.w(TAG, "post-rename configuration handling failed");
                return;
            }
            throw unsafe;
        } catch (IOException | RuntimeException failure) {
            if (committed) {
                Log.w(TAG, "post-rename configuration handling failed");
                return;
            }
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to write configuration", failure);
        } finally {
            if (descriptor != null) {
                closeDescriptorQuietly(descriptor);
            }
            if (temporary != null) {
                try {
                    android.system.Os.remove(temporary.getAbsolutePath());
                } catch (android.system.ErrnoException ignored) {
                    // Best effort cleanup of the temporary file.
                }
            }
        }
    }

    private static void fsyncDirectory(File directory) throws IOException {
        final int flags = android.system.OsConstants.O_RDONLY
                | android.system.OsConstants.O_NOFOLLOW
                | android.system.OsConstants.O_CLOEXEC;
        FileDescriptor descriptor = null;
        try {
            descriptor = android.system.Os.open(directory.getAbsolutePath(), flags, 0);
            android.system.StructStat stat = android.system.Os.fstat(descriptor);
            if (!android.system.OsConstants.S_ISDIR(stat.st_mode)
                    || stat.st_uid != android.os.Process.myUid()) {
                throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                        "unsafe configuration directory");
            }
            android.system.Os.fsync(descriptor);
        } catch (android.system.ErrnoException error) {
            throw new DaemonWrapper.DataDirPolicy.UnsafeDataException(
                    "unable to sync configuration directory", error);
        } finally {
            if (descriptor != null) {
                closeDescriptorQuietly(descriptor);
            }
        }
    }

    private static void closeDescriptorQuietly(FileDescriptor descriptor) {
        try {
            android.system.Os.close(descriptor);
        } catch (android.system.ErrnoException ignored) {
            // Best effort after the non-owning stream wrapper is closed.
        }
    }

    private static boolean isSectionHeader(String trimmed) {
        return trimmed.length() > 2 && trimmed.charAt(0) == '[' && trimmed.indexOf(']') > 1;
    }

    private static String sectionName(String trimmed) {
        int close = trimmed.indexOf(']');
        return close > 1 ? trimmed.substring(1, close).trim() : "";
    }

    private static String leadingWhitespace(String line) {
        int end = 0;
        while (end < line.length() && Character.isWhitespace(line.charAt(end))) {
            end++;
        }
        return line.substring(0, end);
    }
}
