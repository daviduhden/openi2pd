/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlOp.
 */

package org.openi2pd.router;

/** Versioned command grammar shared by both Binder endpoints. */
enum RouterControlOp {
    WATCH(1, 0), UNWATCH(2, 0), REFRESH(3, 0), CLEAR_LOGS(4, 0),
    LEASE_IMPORT(7, 1), LEASE_ACCESS(8, 1), LOCAL_RESEED(9, 1),
    RESEED_EXPORT(39, 2),
    RESEED(10, 0), TRANSIT(11, 0, 1), BANDWIDTH(12, 1), SHARE(13, 0),
    RESEED_STATUS(14, 0), SERVICES(15, 0), TUNNEL(16, 1, 1),
    BAN(17, 1, 1), LOG_LEVEL(18, 1), TUNNEL_ADMIN(19, 2),
    BOOK(20, 0), REVIEW(21, 1), BLOCKED(22, 0), BLOCK(23, 1),
    UNBLOCK(24, 1), REMOVE(25, 1), ADD(26, 2, 1), SUBSCRIPTIONS(27, 0),
    SUBSCRIBE(28, 1, 1), TORRENT(30, 1), CREATE(31, 1, 3),
    CANCEL_CREATE(32, 0), EXPORT(33, 2), IMPORT(34, 1), TREE(35, 3),
    DETACH(36, 2), STORAGE(37, 2), INBOX(38, 2);

    static final int VERSION = 1;
    static final int SNAPSHOT = 1, LOGS = 2, TEXT = 3, FAILURE = 4;
    static final int PAGE = 16 * 1024;
    static final int MAX_BYTES = 1024 * 1024;
    static final int MAX_PENDING = 16;
    static final String STOPPED = "I2PDTUI/1 ERR 6 14\nrouter stopped";
    final int code;
    private final int count;
    private final int mask;

    RouterControlOp(int code, int count) {
        this(code, count, 0);
    }

    RouterControlOp(int code, int count, int mask) {
        this.code = code;
        this.count = count;
        this.mask = mask;
    }

    static RouterControlOp decode(int code, int number, int flags, String[] args) {
        for (RouterControlOp op : values()) {
            if (op.code != code) continue;
            if (args == null || (flags & ~op.mask) != 0
                    || (op == CREATE ? args.length < 1 || args.length > 33 : args.length != op.count)
                    || (op != CREATE && op != IMPORT && op != INBOX && op != SHARE && op != TUNNEL_ADMIN && number != 0))
                return null;
            int remaining = 30 * 1024;
            for (String arg : args) {
                if (arg == null || arg.length() > 8192 || arg.indexOf('\0') >= 0
                        || (remaining -= arg.length()) < 0)
                    return null;
            }
            if (op == INBOX && (number < 0 || !args[0].matches("[0-9a-f]{32}")
                    || !(args[1].equals("close") || args[1].matches("[0-7]")
                            || args[1].matches("content://[^\\p{Cc}\\p{Cf} ]+")))) return null;
            if (op == RESEED_EXPORT && (!args[0].matches("content://[^\\p{Cc}\\p{Cf} ]+")
                    || !args[1].equals("ACK-CACHE-DISCLOSURE"))) return null;
            if (op == LEASE_IMPORT && (!args[0].startsWith("content://")
                    || args[0].length() <= 10 || args[0].matches("(?s).*[\\p{Cc}\\p{Cf}].*")))
                return null;
            if (op == LEASE_ACCESS && !args[0].matches("list|[0-9a-f]{32}")) return null;
            if (op == REVIEW && !review(args[0])) return null;
            if (op == TUNNEL_ADMIN) {
                boolean valid = switch (args[0]) {
                    case "batch" -> number == 0 && RuntimeAdminPolicy.validBatch(args[1]);
                    case "router-types" -> number == 0 && RuntimeAdminPolicy.validRouterQuery(args[1]);
                    case "reseed-job" -> number == 0 && args[1].equals("0");
                    case "reseed-cancel" -> number == 0 && args[1].matches("(read-)?[0-9a-f]{32}");
                    case "pools" -> number == 0 && args[1].matches("[0-9]{1,5}")
                            && Integer.parseInt(args[1]) <= 65535;
                    case "pool-preview" -> number == 0 && RuntimeAdminPolicy.validPoolEdit(args[1]);
                    case "pool-apply" -> number == 0 && args[1].matches("[a-f0-9]{32}");
                    case "list" -> number == 0 && args[1].matches("[0-9]{1,5}")
                            && Integer.parseInt(args[1]) <= 65535;
                    case "http-agent" -> number == 0
                            && args[1].matches("main|[0-9a-f]{32}(:(i2p|exit):(anonymous|browser|omit))?");
                    case "http-gzip" -> number == 0 && args[1].matches("main|((on|off):)?[0-9a-f]{32}");
                    case "start", "stop", "certificate", "tls-preview", "tls-apply" ->
                            number == 0 && args[1].matches("[a-f0-9]{32}");
                    case "profile" -> number == 0 && args[1].matches("[A-Za-z0-9_-]{1,64}");
                    case "save", "retire" -> number == 0
                            && RuntimeAdminPolicy.managed(args[1], args[0].equals("save")) != null;
                    case "preview", "sam-reload", "block-reload", "http-reload" -> number == 0 && args[1].equals("0");
                    case "apply" -> number > 0 && args[1].equals("0");
                    case "report" -> number > 0 && args[1].matches("[0-9]{1,4}")
                            && Integer.parseInt(args[1]) <= 2048;
                    default -> false;
                };
                if (!valid) return null;
            }
            return op;
        }
        return null;
    }

    /** Mirror only the UI vocabulary. JNI validates field semantics. */
    private static boolean review(String line) {
        return line.length() <= 1024 && switch (line) {
            case "NETDB-COUNTS", "ADDRESS-PENDING", "ADMIN PEERTEST 4", "ADMIN PEERTEST 6",
                    "NETWORK-POLICY", "TRUST", "LOG-WINDOWS" -> true;
            default -> line.matches("ADMIN NETWORK-POLICY [0-9]{1,20}(/[0-9]{1,20}){7}")
                    || line.matches("NETDB-BAN-STATUS [A-Za-z0-9+~/-]{43}=?")
                    || line.matches("HOSTS-EXPORT [afu] (all|primary) ([A-Za-z0-9._-]{1,255}|[*])")
                    || line.matches("(HOSTS-CANCEL|ADMIN HOSTS-APPLY) [0-9a-f]{32}")
                    || line.matches("(HOSTS-IMPORT|HOSTS-SAVE [0-9a-f]{32} [1-9][0-9]{0,6}) content://[^\\p{Cc}\\p{Cf} ]+")
                    || TrustSummary.saveCommand(line)
                    || line.matches("ADMIN LOG-WINDOW [0-7] [3-5] (0|300)")
                    || line.matches("ADDRESS-FIND [afup] ([A-Za-z0-9_.-]{1,255}|[*]) [0-9]{1,20} ([A-Za-z0-9_.-]{1,255}|[*])")
                    || line.matches("ADMIN PRIVATE-BIND [1-9][0-9]{0,19} (strict|shadow) [A-Za-z0-9_.-]{1,67} [A-Za-z0-9~=-]{516,616}")
                    || line.matches("ADMIN PRIVATE-REMOVE [1-9][0-9]{0,19} (strict|shadow) [A-Za-z0-9_.-]{1,67}")
                    || line.matches("ADMIN ADDRESS-CAS [1-9][0-9]{0,19} [A-Za-z0-9_.-]{1,67} [A-Za-z0-9~=\\-]{516,616}")
                    || line.matches("ADDRESS-CHOICES [A-Za-z0-9_.-]{1,255}")
                    || line.matches("ADDRESS-ALIASES [afu] [a-z2-7]{51}[aq] (0 [*]|[1-9][0-9]{0,19} [A-Za-z0-9_.-]{1,255})")
                    || line.matches("ADDRESS-NOTE [A-Za-z0-9_.-]{1,255} [a-z2-7]{51}[aq]")
                    || line.matches("ADMIN ADDRESS-NOTE [1-9][0-9]{0,19} [A-Za-z0-9_.-]{1,255}"
                            + " [a-z2-7]{51}[aq] ([*]|(?:[0-9a-f]{2}){1,255})")
                    || line.matches("ADMIN ADDRESS-(APPROVE|REJECT) [0-9a-f]{32}")
                    || line.matches("ADMIN ADDRESS-(SELECT|DROP) [A-Za-z0-9_.-]{1,255}"
                            + " [a-z2-7]{52} [a-z2-7]{52}");
        };
    }

    long deadlineMillis() {
        return switch (this) {
            case CREATE -> 31 * 60_000L;
            case IMPORT, EXPORT, TREE, DETACH, STORAGE, INBOX, RESEED_EXPORT -> 120_000L;
            default -> 30_000L;
        };
    }
}
