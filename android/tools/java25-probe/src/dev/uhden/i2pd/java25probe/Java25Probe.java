/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: Java25Probe.
 *
 * Standalone compile-time probe for the Java 25 language features used
 * by the application: records, sealed interfaces with exhaustive
 * pattern switches, record deconstruction, guarded {@code when} labels,
 * unnamed patterns and flexible constructor bodies with statements
 * before {@code super(...)}. It deliberately avoids preview features
 * and Java 25-only library APIs so the class can also be dexed at the
 * app's minimum API level.
 *
 */

package dev.uhden.i2pd.java25probe;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

public final class Java25Probe {
    sealed interface Event permits Started, Stopped {}

    record Started(String name, long at) implements Event {}

    record Stopped(long at, String reason) implements Event {}

    enum Mode {
        RUNNING,
        STOPPED
    }

    /* Exhaustive pattern switch over a sealed hierarchy. */
    static String describe(Event event) {
        return switch (event) {
            case Started(String name, long at) when at > 0 -> "started " + name;
            // The timestamp is not used here: `_` is an unnamed
            // pattern.
            case Started(var name, _) -> "started " + name;
            case Stopped(long at, String reason) -> "stopped " + reason;
        };
    }

    static String describe(Mode mode) {
        return switch (mode) {
            case RUNNING -> "running";
            case STOPPED -> "stopped";
        };
    }

    static String describeCommand(String command) {
        return switch (command) {
            case null -> "none";
            case "start" -> "start requested";
            case "stop" -> "stop requested";
            default -> "unknown";
        };
    }

    static List<String> describeAll(List<Event> events) {
        List<String> result = new ArrayList<>();
        for (Event event : events) {
            result.add(describe(event));
        }
        return Collections.unmodifiableList(result);
    }

    static class Base {
        final int value;
        Base(int value) {
            this.value = value;
        }
    }

    /* JEP 513: validate before the explicit super(...) invocation. */
    static final class Validated extends Base {
        Validated(int value) {
            if (value < 0) {
                throw new IllegalArgumentException("negative: " + value);
            }
            super(value);
        }
    }

    public static void main(String[] args) {
        List<Event> events = new ArrayList<>();
        events.add(new Started("router", 1L));
        events.add(new Started("router", 0L));
        events.add(new Stopped(2L, "shutdown"));
        System.out.println(describeAll(events));
        System.out.println(describe(Mode.RUNNING));
        System.out.println(describeCommand(null));
        System.out.println("validated=" + new Validated(25).value);
    }
}
