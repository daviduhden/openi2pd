/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

/**
 * One optional loopback listener. Only a fresh draft or a byte-for-byte
 * match to the original recipe can be offered for saving or retirement.
 * The native profile store performs the final revision and owner checks.
 */
record ApplicationProfile(ApplicationRoute route) {
    ApplicationProfile {
        if (!canManage(route))
            throw new IllegalArgumentException();
    }

    // A configured IRC tunnel can target I2P port zero, but the
    // managed TCP profile format requires a nonzero port.
    static boolean canManage(ApplicationRoute route) {
        return route != null && route.remote() != 0 && (route.kind().equals("irc")
                || route.equals(MailClient.Service.READ.route)
                || route.equals(MailClient.Service.SEND.route));
    }

    String name() {
        if (route.kind().equals("irc"))
            return "ADIrc" + route.local();
        return route.equals(MailClient.Service.READ.route) ? "ADMailRead" : "ADMailSend";
    }

    private RuntimeAdminPolicy.Managed recipe(String id, int revision) {
        return new RuntimeAdminPolicy.Managed(id, revision, name(),
                route.kind().equals("irc") ? "ircclient" : "client",
                Integer.toString(route.local()), Integer.toString(route.remote()),
                route.destination(), false, true, "");
    }

    /** An existing matching listener can belong to a different configuration. */
    RuntimeAdminPolicy.Managed offer(String saved, boolean listening) {
        if ("new".equals(saved))
            return listening ? null : recipe("new", 0);
        var item = RuntimeAdminPolicy.managed(saved, false);
        return item != null && item.equals(recipe(item.id(), item.revision())) ? item : null;
    }
}
