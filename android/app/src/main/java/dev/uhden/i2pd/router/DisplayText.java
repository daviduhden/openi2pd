/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */

package dev.uhden.i2pd.router;

/* Presentation bounds shared by snapshots, logs and accessibility. */
final class DisplayText {
    private DisplayText() {
    }

    /*
     * Cap UTF-16 units without splitting a valid surrogate pair.
     *
     * <p>Null becomes empty. A zero limit is valid; negative limits are
     * programming errors. This does not validate existing malformed
     * input or preserve grapheme clusters. Protocol operand validation
     * must retain its own byte limits and rejection policy.</p>
     */
    static String bound(String value, int maximum) {
        if (maximum < 0)
            throw new IllegalArgumentException("Negative text limit");
        if (value == null)
            return "";
        if (value.length() <= maximum)
            return value;
        int end = maximum;
        if (end > 0 && Character.isHighSurrogate(value.charAt(end - 1))
                && Character.isLowSurrogate(value.charAt(end)))
            --end;
        return value.substring(0, end);
    }

    /*
     * Sanitize untrusted presentation text without changing the stored or
     * command source. C0/C1 controls and line/paragraph separators become
     * spaces; bidi embedding/override/isolate and format controls are
     * removed; malformed surrogate code units become U+FFFD. The result is
     * capped in UTF-16 units without splitting a valid supplementary pair.
     */
    static String sanitize(String value, int maximum) {
        if (maximum < 0)
            throw new IllegalArgumentException("Negative text limit");
        if (value == null || maximum == 0)
            return "";
        StringBuilder out = new StringBuilder(Math.min(value.length(), maximum));
        for (int i = 0; i < value.length() && out.length() < maximum;) {
            char first = value.charAt(i);
            int codePoint;
            int width;
            if (Character.isHighSurrogate(first)) {
                if (i + 1 < value.length()
                        && Character.isLowSurrogate(value.charAt(i + 1))) {
                    codePoint = Character.toCodePoint(first, value.charAt(i + 1));
                    width = 2;
                } else {
                    codePoint = 0xfffd;
                    width = 1;
                }
            } else if (Character.isLowSurrogate(first)) {
                codePoint = 0xfffd;
                width = 1;
            } else {
                codePoint = first;
                width = 1;
            }
            i += width;
            if (Character.isISOControl(codePoint) || codePoint == 0x2028
                    || codePoint == 0x2029) {
                if (out.length() < maximum)
                    out.append(' ');
                continue;
            }
            if (codePoint >= 0x202a && codePoint <= 0x202e)
                continue;
            if (codePoint >= 0x2066 && codePoint <= 0x2069)
                continue;
            if (Character.getType(codePoint) == Character.FORMAT)
                continue;
            if (out.length() + Character.charCount(codePoint) > maximum)
                break;
            out.appendCodePoint(codePoint);
        }
        return out.toString();
    }
}
