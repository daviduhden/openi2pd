/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: a draft owned by the current mail view.
 */
package dev.uhden.i2pd.router;

import java.io.IOException;

/**
 * Drafts move between the editor and an account's in-memory list.
 * The owner wipes the attachment on discard. A review borrows this
 * value and freezes the exact envelope and wire bytes before login.
 */
record MailDraft(String user, String to, String cc, String bcc, String title, String body,
        byte[] file) {
    static final int CAPACITY = 8;

    boolean empty() {
        return to.isEmpty() && cc.isEmpty() && bcc.isEmpty() && title.isEmpty() && body.isEmpty()
                && file == null;
    }

    boolean fits() {
        return to.length() <= MailMessage.ADDRESS_LIMIT && cc.length() <= MailMessage.ADDRESS_LIMIT
                && bcc.length() <= MailMessage.ADDRESS_LIMIT && MailMessage.fits(title, body);
    }

    MailMessage.Submission prepare() throws IOException {
        return MailMessage.prepare(user, to, cc, bcc, title, body, file);
    }

    // Reply and forward quote only displayed text. A received file
    // or blind recipient is never copied into an outgoing draft.
    static MailDraft quote(String user, MailMessage message, boolean reply) throws IOException {
        String title = (reply ? "Re: " : "Fwd: ") + message.subject;
        MailMessage.require(message.body.length() <= MailMessage.BODY_LIMIT);
        String body = message.body.isEmpty() ? "" : "\n\n> " + message.body.replace("\n", "\n> ");
        var draft = new MailDraft(user, reply ? message.replyAccount : "", "", "", title, body, null);
        MailMessage.require(draft.fits());
        return draft;
    }

    static MailDraft quoteAll(String user, MailMessage message) throws IOException {
        String copies = MailMessage.replyAllCopies(message, user);
        String title = "Re: " + message.subject;
        MailMessage.require(message.body.length() <= MailMessage.BODY_LIMIT);
        String body = message.body.isEmpty() ? "" : "\n\n> " + message.body.replace("\n", "\n> ");
        var draft = new MailDraft(user, message.replyAccount, copies, "", title, body, null);
        MailMessage.require(draft.fits());
        return draft;
    }

    @Override
    public String toString() {
        return "MailDraft";
    }
}
