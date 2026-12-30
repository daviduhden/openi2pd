/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;

import org.junit.Test;

public class AdminReplyTest {
    private static final String REQUEST = "ADMIN PEERTEST 4";
    private static final String OK = "admin=peertest\nresult=ok\ncode=ok\nvalue=0\n";

    @Test
    public void onlyOneMatchingOutcomeCanConfirmAWrite() {
        assertEquals(AdminReply.OK, AdminReply.read(REQUEST, OK));
        assertEquals(AdminReply.ACCEPTED, AdminReply.read("ADMIN ADDRESS-CAS 1 name label",
                                              "result=accepted\ncode=accepted\nadmin=address-replace\n"));
        assertEquals(AdminReply.REJECTED, AdminReply.read("ADMIN PRIVATE-REMOVE name label",
                                              "admin=private-binding\ncode=invalid\nresult=error\n"));
        assertEquals(AdminReply.REJECTED, AdminReply.read("ADMIN ADDRESS-CAS 1 name label",
                "admin=address-replace\ncode=failed\nresult=error\noutcome=exists\n"));
        assertEquals(AdminReply.REJECTED, AdminReply.read(REQUEST, "result=error\n"));
        assertEquals(AdminReply.OK, AdminReply.read("ADMIN FAMILY-SAVE - family",
                                        "admin=family-save\nresult=ok\ncode=ok\nmessage=x\\ny\n"));
        for (String invalid : new String[] {null, "", "result=ok\n", OK + "admin=peertest\n",
                     OK + "result=error\n", OK + "code=accepted\n", OK + "missing\n",
                     OK + "tunnel=0\n", OK + "outcome=disabled\n", OK + "outcome=other\n",
                     OK + "outcome=started\n", OK + "command.unknown=1\n",
                     OK + "message=command outcome unknown\n", OK + "page.stale=1\n",
                     OK + "batch.failed=2\n",
                     "admin=peertest\nresult=error\ncode=failed\noutcome=exists\n",
                     "admin=peertest\nresult=error\ncode=failed\noutcome=started\n",
                     "admin=peertest\nresult=accepted\ncode=accepted\noutcome=started\n",
                     OK.replace("peertest", "network-policy"), OK.replace("code=ok", "code=failed"),
                     OK.replace("result=ok", "message=result=ok"), OK.replace("value", "value\0"),
                     OK.replace("result=ok", "not.result=ok"), OK + "x=".repeat(4200) + "\n",
                     OK.substring(0, OK.length() - 1)})
            assertEquals(AdminReply.UNKNOWN, AdminReply.read(REQUEST, invalid));
        assertEquals(AdminReply.UNKNOWN, AdminReply.read("LOG-WINDOWS", OK));
        assertEquals(AdminReply.UNKNOWN, AdminReply.read("ADMIN UNRECOGNIZED 1", OK));
    }

    @Test
    public void subscriptionTimeoutDoesNotProveRejection() {
        assertEquals(AdminReply.OK, AdminReply.subscription("ok"));
        assertEquals(AdminReply.ACCEPTED, AdminReply.subscription("accepted"));
        assertEquals(AdminReply.REJECTED, AdminReply.subscription("busy"));
        assertEquals(AdminReply.REJECTED, AdminReply.subscription("invalid"));
        for (String token : new String[] {null, "", "ok\n", "unavailable", "failed", "started"})
            assertEquals(AdminReply.UNKNOWN, AdminReply.subscription(token));
    }
}
