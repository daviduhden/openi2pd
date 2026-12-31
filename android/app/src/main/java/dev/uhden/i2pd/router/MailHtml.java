/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded plain-text projection for untrusted HTML mail.
 */

package dev.uhden.i2pd.router;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Locale;

/**
 * Extract readable text from an HTML part without fetching resources,
 * executing scripts or exposing markup. The caller sanitizes controls
 * after entity replacement. Safe HTTP(S) and mailto anchor targets are
 * retained as visible bracketed text and are never opened.
 */
final class MailHtml {
    private MailHtml() {}

    private static boolean space(int c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
    }

    private static int entity(String token) {
        return switch (token) {
            case "amp" -> '&';
            case "lt" -> '<';
            case "gt" -> '>';
            case "quot" -> '"';
            case "apos" -> '\'';
            case "nbsp" -> ' ';
            default -> numericEntity(token);
        };
    }

    private static int numericEntity(String token) {
        if (!token.startsWith("#"))
            return -1;
        String digits = token.substring(1);
        int radix = 10;
        if (digits.startsWith("x") || digits.startsWith("X")) {
            radix = 16;
            digits = digits.substring(1);
        }
        if (digits.isEmpty())
            return -1;
        long value = 0;
        for (int i = 0; i < digits.length(); ++i) {
            int digit = Character.digit(digits.charAt(i), radix);
            if (digit < 0)
                return -1;
            value = value * radix + digit;
            if (value > 0x10ffff)
                return -1;
        }
        if (value >= 0xd800 && value <= 0xdfff)
            return -1;
        return (int) value;
    }

    private static boolean printable(String value) {
        if (value.isEmpty() || value.length() > 512)
            return false;
        for (int i = 0; i < value.length(); ++i)
            if (value.charAt(i) < 0x21 || value.charAt(i) > 0x7e)
                return false;
        return true;
    }

    private static String href(String tag) {
        if (tag.isEmpty() || Character.toLowerCase(tag.charAt(0)) != 'a')
            return "";
        int pos = 1;
        if (pos < tag.length() && !space(tag.charAt(pos)) && tag.charAt(pos) != '/'
                && tag.charAt(pos) != '>')
            return "";
        while (pos < tag.length()) {
            while (pos < tag.length() && space(tag.charAt(pos)))
                ++pos;
            if (pos >= tag.length() || tag.charAt(pos) == '/' || tag.charAt(pos) == '>')
                break;
            int start = pos;
            while (pos < tag.length() && tag.charAt(pos) != '=' && !space(tag.charAt(pos))
                    && tag.charAt(pos) != '/' && tag.charAt(pos) != '>')
                ++pos;
            String name = tag.substring(start, pos).toLowerCase(Locale.ROOT);
            while (pos < tag.length() && space(tag.charAt(pos)))
                ++pos;
            String value = "";
            if (pos < tag.length() && tag.charAt(pos) == '=') {
                ++pos;
                while (pos < tag.length() && space(tag.charAt(pos)))
                    ++pos;
                if (pos < tag.length() && (tag.charAt(pos) == '"' || tag.charAt(pos) == '\'')) {
                    char quote = tag.charAt(pos++);
                    int begin = pos;
                    while (pos < tag.length() && tag.charAt(pos) != quote)
                        ++pos;
                    if (pos == tag.length())
                        return "";
                    value = tag.substring(begin, pos++);
                } else {
                    int begin = pos;
                    while (pos < tag.length() && !space(tag.charAt(pos)) && tag.charAt(pos) != '>')
                        ++pos;
                    value = tag.substring(begin, pos);
                }
            }
            if (!name.equals("href"))
                continue;
            if (!printable(value))
                return "";
            String lower = value.toLowerCase(Locale.ROOT);
            if (!lower.startsWith("http://") && !lower.startsWith("https://")
                    && !lower.startsWith("mailto:"))
                return "";
            return value;
        }
        return "";
    }

    private static void appendLink(StringBuilder result, String link) {
        if (link.isEmpty())
            return;
        if (result.length() != 0) {
            char last = result.charAt(result.length() - 1);
            if (last != ' ' && last != '\n')
                result.append(' ');
        }
        result.append('[').append(link).append(']');
    }

    static String text(String input) throws IOException {
        if (input == null || input.length() > MailMessage.LIMIT)
            throw new IOException();
        StringBuilder result = new StringBuilder(input.length());
        ArrayList<String> suppressed = new ArrayList<>();
        ArrayList<String> links = new ArrayList<>();
        char separator = 0;
        int pos = 0;
        while (pos < input.length()) {
            if (!suppressed.isEmpty()) {
                int opening = input.indexOf('<', pos);
                if (opening < 0)
                    throw new IOException();
                pos = opening;
                String top = suppressed.get(suppressed.size() - 1);
                if ((top.equals("script") || top.equals("style"))
                        && !input.startsWith("</", pos)) {
                    ++pos;
                    continue;
                }
            }
            if (input.startsWith("<!--", pos)) {
                int end = input.indexOf("-->", pos + 4);
                if (end < 0)
                    throw new IOException();
                pos = end + 3;
                continue;
            }
            if (input.charAt(pos) == '<') {
                int end = pos + 1;
                char quote = 0;
                for (; end < input.length() && end - pos <= 4096; ++end) {
                    char c = input.charAt(end);
                    if (quote != 0) {
                        if (c == quote)
                            quote = 0;
                    } else if (c == '\'' || c == '"') {
                        quote = c;
                    } else if (c == '>') {
                        break;
                    } else if (c == '<') {
                        throw new IOException();
                    }
                }
                if (end >= input.length() || end - pos > 4096)
                    throw new IOException();
                String tag = input.substring(pos + 1, end);
                pos = end + 1;
                if (tag.startsWith("!") || tag.startsWith("?"))
                    continue;
                boolean closing = tag.startsWith("/");
                if (closing)
                    tag = tag.substring(1);
                int nameEnd = 0;
                while (nameEnd < tag.length() && !space(tag.charAt(nameEnd))
                        && tag.charAt(nameEnd) != '/')
                    ++nameEnd;
                String name = tag.substring(0, nameEnd).toLowerCase(Locale.ROOT);
                if (name.isEmpty() || name.length() > 64)
                    throw new IOException();
                if (closing && !suppressed.isEmpty()
                        && name.equals(suppressed.get(suppressed.size() - 1))) {
                    suppressed.remove(suppressed.size() - 1);
                } else if (!closing && (name.equals("head") || name.equals("style")
                        || name.equals("script") || name.equals("template")
                        || name.equals("object") || name.equals("iframe") || name.equals("svg")
                        || name.equals("math") || name.equals("title") || name.equals("noscript")
                        || name.equals("textarea"))) {
                    if (suppressed.size() >= 32)
                        throw new IOException();
                    suppressed.add(name);
                } else if (!closing && suppressed.isEmpty() && name.equals("a") && !tag.isEmpty()) {
                    if (links.size() >= 32)
                        throw new IOException();
                    links.add(href(tag));
                } else if (closing && suppressed.isEmpty() && name.equals("a") && !links.isEmpty()) {
                    appendLink(result, links.remove(links.size() - 1));
                }
                if (suppressed.isEmpty() && (name.equals("p") || name.equals("div")
                        || name.equals("br") || name.equals("li") || name.equals("blockquote")
                        || name.equals("tr") || name.equals("hr") || name.equals("pre")
                        || name.length() == 2 && name.charAt(0) == 'h' && name.charAt(1) >= '1'
                                && name.charAt(1) <= '6')) {
                    separator = '\n';
                }
                continue;
            }
            char c = input.charAt(pos++);
            if (space(c)) {
                if (separator == 0)
                    separator = ' ';
                continue;
            }
            if (separator != 0 && result.length() != 0)
                result.append(separator);
            separator = 0;
            if (c == '&') {
                int end = input.indexOf(';', pos);
                if (end >= 0 && end - pos <= 11) {
                    int scalar = entity(input.substring(pos, end));
                    if (scalar >= 0) {
                        result.appendCodePoint(scalar);
                        pos = end + 1;
                        continue;
                    }
                }
            }
            result.append(c);
        }
        if (!suppressed.isEmpty())
            throw new IOException();
        return result.toString();
    }
}
