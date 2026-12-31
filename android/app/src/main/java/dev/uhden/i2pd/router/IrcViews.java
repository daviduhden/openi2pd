/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.content.Context;
import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.IdRes;
import androidx.annotation.NonNull;
import androidx.annotation.StringRes;
import androidx.core.widget.NestedScrollView;
import androidx.recyclerview.widget.DiffUtil;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.color.MaterialColors;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Main-thread views for a single client. The activity already excludes
 * any hinge and navigation rail. Reflow these panes inside the remaining
 * width without replacing the editor, transcript or selection.
 */
final class IrcViews {
    interface Actions {
        boolean ready();
        boolean submit(IrcClient.Snapshot view, String line);
        void disconnect();
        void backToChat(boolean enabled);
    }

    final LinearLayout root;
    private final Actions actions;
    private final Context context;
    private final String host;
    private final NestedScrollView directory, conversation;
    private final TextView phase, identity, policy, directoryNotice, chatNotice, topic, target,
            chatPolicy, features, membersHeading;
    private final MaterialButton leave, open, send, run, search;
    private final LinearLayout targets;
    private final RecyclerView history, members;
    private final Events events = new Events();
    private final People people = new People();
    private final IrcForm.Field name, command, message, filter;
    private IrcClient.Snapshot current;
    private boolean wide, browsing = true, returning;

    IrcViews(ViewGroup parent, String host, String nick, boolean plain, Actions actions) {
        context = parent.getContext();
        this.host = host;
        this.actions = actions;
        root = (LinearLayout) LayoutInflater.from(context)
                .inflate(R.layout.irc_workspace, parent, false);
        directory = root.findViewById(R.id.irc_directory);
        conversation = root.findViewById(R.id.irc_conversation);
        directory.setSmoothScrollingEnabled(UiAppearance.motionEnabled(context));
        conversation.setSmoothScrollingEnabled(UiAppearance.motionEnabled(context));
        phase = root.findViewById(R.id.irc_phase);
        identity = root.findViewById(R.id.irc_identity);
        policy = root.findViewById(R.id.irc_policy);
        directoryNotice = root.findViewById(R.id.irc_directory_notice);
        chatNotice = root.findViewById(R.id.irc_chat_notice);
        topic = root.findViewById(R.id.irc_topic);
        target = root.findViewById(R.id.irc_target);
        chatPolicy = root.findViewById(R.id.irc_chat_policy);
        features = root.findViewById(R.id.irc_features);
        membersHeading = root.findViewById(R.id.irc_members_heading);
        leave = root.findViewById(R.id.irc_leave);
        open = root.findViewById(R.id.irc_open);
        send = root.findViewById(R.id.irc_send);
        run = root.findViewById(R.id.irc_run);
        search = root.findViewById(R.id.irc_search);
        targets = root.findViewById(R.id.irc_targets);
        history = list(R.id.irc_history, events);
        members = list(R.id.irc_members, people);
        name = new IrcForm.Field(root, R.id.irc_open_name, IrcPresentation.CHANNEL, false);
        command = new IrcForm.Field(root, R.id.irc_command, IrcPresentation.LINE, false);
        filter = new IrcForm.Field(root, R.id.irc_filter, IrcPresentation.LINE, false);
        filter.input.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence text, int start, int before, int count) {}

            @Override
            public void afterTextChanged(Editable text) {
                if (current != null && filter.box.getVisibility() == View.VISIBLE)
                    history(true);
            }
        });
        message = new IrcForm.Field(root, R.id.irc_message, IrcPresentation.LINE, false);
        message.input.setSingleLine(false);
        message.input.setMaxLines(5);
        message.input.setHorizontallyScrolling(false);
        message.input.setImeOptions(EditorInfo.IME_ACTION_SEND
                | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        message.input.setOnEditorActionListener((field, action, event) -> {
            if (action != EditorInfo.IME_ACTION_SEND || event != null)
                return false;
            if (field.hasFocus() && active(send))
                send();
            return true;
        });
        bind(R.id.irc_disconnect, actions::disconnect);
        bind(R.id.irc_browse, () -> {
            returning = true;
            browsing = true;
            panes();
        });
        bind(R.id.irc_show_chat, this::showChat);
        bind(R.id.irc_open, this::open);
        bind(R.id.irc_leave, () -> submit("/close"));
        bind(R.id.irc_refresh, () -> submit("/names"));
        bind(R.id.irc_send, this::send);
        bind(R.id.irc_run, this::execute);
        bind(R.id.irc_search, () -> {
            if (filter.box.getVisibility() == View.VISIBLE) {
                closeSearch();
                history(true);
            } else {
                search.setText(R.string.irc_end_search);
                filter.box.setVisibility(View.VISIBLE);
                filter.input.requestFocus();
            }
        });
        bind(R.id.irc_help, () -> {
            View help = root.findViewById(R.id.irc_examples);
            boolean show = help.getVisibility() != View.VISIBLE;
            help.setVisibility(show ? View.VISIBLE : View.GONE);
            TextView button = root.findViewById(R.id.irc_help);
            button.setText(show ? R.string.irc_hide_help : R.string.irc_help);
        });
        bind(R.id.irc_latest, this::latest);
        root.addOnLayoutChangeListener((view, left, top, right, bottom, l, t, r, b) ->
        {
            if (resize(right - left) && view.isAttachedToWindow())
                view.post(view::requestLayout);
        });
        IrcForm.protect(root);
        presentIdentity(nick, plain);
        editing(false, false);
        panes();
    }

    private RecyclerView list(@IdRes int id, Rows<?> rows) {
        RecyclerView list = root.findViewById(id);
        list.setLayoutManager(new LinearLayoutManager(context));
        list.setItemAnimator(null);
        list.setAdapter(rows);
        return list;
    }

    private boolean active(View view) {
        return actions.ready() && view.isAttachedToWindow() && view.isEnabled() && view.isShown();
    }

    private void bind(@IdRes int id, Runnable action) {
        root.findViewById(id).setOnClickListener(v -> {
            if (active(v))
                action.run();
        });
    }

    private boolean resize(int width) {
        var resources = context.getResources();
        float em = TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_SP, 16, resources.getDisplayMetrics());
        int side = Math.max(resources.getDimensionPixelSize(R.dimen.navigation_list_width),
                Math.round(14 * em));
        int detail = Math.max(resources.getDimensionPixelSize(R.dimen.navigation_folded_detail_width),
                Math.round(18 * em));
        boolean split = width >= side + detail;
        var params = directory.getLayoutParams();
        int next = split ? side : ViewGroup.LayoutParams.MATCH_PARENT;
        boolean changed = false;
        if (params.width != next) {
            params.width = next;
            directory.setLayoutParams(params);
            changed = true;
        }
        if (wide != split) {
            wide = split;
            panes();
            changed = true;
        }
        return changed;
    }

    private void panes() {
        directory.setVisibility(wide || browsing ? View.VISIBLE : View.GONE);
        conversation.setVisibility(wide || !browsing ? View.VISIBLE : View.GONE);
        root.findViewById(R.id.irc_show_chat).setVisibility(wide ? View.GONE : View.VISIBLE);
        root.findViewById(R.id.irc_browse).setVisibility(wide ? View.GONE : View.VISIBLE);
        actions.backToChat(!wide && browsing && returning);
    }

    void showChat() {
        returning = false;
        browsing = false;
        panes();
    }

    private void presentIdentity(String nick, boolean plain) {
        identity.setText(context.getString(R.string.irc_identity,
                DisplayText.sanitize(nick, IrcPresentation.NICK), host));
        policy.setText(plain ? R.string.irc_plain : R.string.irc_blocked);
        name.box.setHint(plain ? R.string.irc_name : R.string.irc_channel);
        open.setText(plain ? R.string.irc_open : R.string.irc_join);
    }

    private void editing(boolean online, boolean registering) {
        search.setEnabled(current != null);
        name.box.setEnabled(online);
        open.setEnabled(online);
        command.box.setEnabled(online || registering);
        run.setEnabled(online || registering);
        boolean chat = IrcPresentation.canChat(current);
        message.box.setEnabled(chat);
        send.setEnabled(chat);
        leave.setVisibility(chat ? View.VISIBLE : View.GONE);
    }

    private void notice(@StringRes int label) {
        for (var text : new TextView[] {directoryNotice, chatNotice}) {
            text.setVisibility(label == 0 ? View.GONE : View.VISIBLE);
            if (label == 0)
                text.setText(null);
            else
                text.setText(label);
        }
    }

    private boolean submit(String line) {
        if (!actions.ready() || current == null)
            return false;
        boolean accepted = actions.submit(current, line);
        notice(accepted ? R.string.irc_queued : R.string.irc_busy);
        return accepted;
    }

    private void open() {
        String selection = name.value();
        if (IrcPresentation.channel(selection)) {
            if (submit("/join " + selection))
                name.clear();
        } else if (current != null && current.allowPlain() && IrcPresentation.peer(selection)) {
            if (submit("/query " + selection))
                name.clear();
        } else {
            name.error(current != null && current.allowPlain()
                    ? R.string.irc_bad_name : R.string.irc_bad_channel);
        }
    }

    private void send() {
        String text = message.value();
        if (!IrcPresentation.message(current, text)) {
            if (IrcPresentation.discardAfterRefusal(text))
                message.clear();
            message.error(R.string.irc_bad_message);
            return;
        }
        if (submit(text))
            message.clear();
    }

    private void execute() {
        String line = command.value();
        if (!IrcPresentation.command(current, line)) {
            command.clear();
            command.error(R.string.irc_bad_command);
            return;
        }
        if (submit(line)) {
            command.clear();
            showChat();
        }
    }

    private void latest() {
        if (events.getItemCount() > 0)
            history.scrollToPosition(events.getItemCount() - 1);
        root.findViewById(R.id.irc_latest).setVisibility(View.GONE);
    }

    private void clearEditors() {
        root.cancelPendingInputEvents();
        root.clearFocus();
        closeSearch();
        name.clear();
        command.clear();
        message.clear();
    }

    private void closeSearch() {
        search.setText(R.string.irc_search);
        filter.box.setVisibility(View.GONE);
        filter.box.setHelperText(null);
        filter.clear();
    }

    private void history(boolean reset) {
        if (current == null)
            return;
        boolean follow = reset || !history.canScrollVertically(1);
        String query = filter.value();
        var matches = IrcPresentation.matching(current.events(), query);
        filter.box.setHelperText(!query.isEmpty() && matches.isEmpty()
                ? context.getText(R.string.irc_no_results) : null);
        if (events.replace(matches) || reset) {
            if (follow)
                latest();
            else
                root.findViewById(R.id.irc_latest).setVisibility(View.VISIBLE);
        }
    }

    // Adopt a new immutable snapshot on main. A change of selection
    // invalidates any editor, even if the visible target stayed the same.
    void changed(IrcClient.Snapshot view) {
        var previous = current;
        boolean changed = !IrcPresentation.sameSelection(previous, view);
        current = view;
        if (changed) {
            boolean discarded = message.input.length() != 0 || command.input.length() != 0;
            clearEditors();
            notice(discarded ? R.string.irc_discarded : 0);
            phase.setText(phase(view.phase()));
            presentIdentity(view.nick(), view.allowPlain());
            editing(view.phase() == IrcClient.Phase.ONLINE,
                    view.phase() == IrcClient.Phase.REGISTERING);
            presentTarget(view);
        }
        if (view.refused())
            notice(R.string.irc_refused);
        if (changed || !previous.channels().equals(view.channels())
                || !previous.queries().equals(view.queries()))
            conversations(view);
        if (changed || !previous.capabilities().equals(view.capabilities())) {
            features.setVisibility(view.capabilities().isEmpty() ? View.GONE : View.VISIBLE);
            features.setText(context.getString(R.string.irc_features, DisplayText.sanitize(
                    TextUtils.join(" · ", view.capabilities()), IrcPresentation.LINE)));
        }
        if (changed || previous.complete() != view.complete() || !previous.topic().equals(view.topic())) {
            String subject = IrcPresentation.visible(view.topic());
            if (subject.isEmpty())
                topic.setText(view.topic().isEmpty() ? R.string.irc_no_topic : R.string.irc_hidden);
            else
                topic.setText(subject);
            membersHeading.setText(view.complete() ? R.string.irc_members : R.string.irc_partial);
        }
        people.replace(view.members());
        if (changed)
            events.replace(Collections.emptyList());
        if (changed || !previous.events().equals(view.events()))
            history(changed);
    }

    private void presentTarget(IrcClient.Snapshot view) {
        boolean room = IrcPresentation.channel(view.target());
        root.findViewById(R.id.irc_room).setVisibility(room ? View.VISIBLE : View.GONE);
        if (IrcPresentation.canChat(view)) {
            String to = view.target();
            target.setText(to);
            chatPolicy.setText(room ? R.string.irc_public : R.string.irc_plain);
            leave.setText(context.getString(room ? R.string.irc_leave : R.string.irc_close, to));
            send.setText(context.getString(R.string.irc_send_to, to));
            showChat();
        } else {
            target.setText(R.string.irc_server);
            chatPolicy.setText(R.string.irc_choose);
            send.setText(R.string.irc_send);
            browsing = true;
            returning = false;
            panes();
        }
    }

    private void conversations(IrcClient.Snapshot view) {
        targets.removeAllViews();
        for (String channel : view.channels())
            if (IrcPresentation.channel(channel))
                addTarget(channel, "/switch ");
        if (view.allowPlain())
            for (String peer : view.queries())
                if (IrcPresentation.peer(peer))
                    addTarget(peer, "/query ");
    }

    private void addTarget(String value, String verb) {
        var row = UiFactory.button(context);
        IrcForm.protect(row);
        row.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        boolean selected = value.equals(current.target());
        row.setSelected(selected);
        row.setText(selected ? context.getString(R.string.irc_selected, value) : value);
        row.setEnabled(current.phase() == IrcClient.Phase.ONLINE);
        row.setOnClickListener(v -> {
            if (!active(v) || v.getParent() != targets)
                return;
            if (selected)
                showChat();
            else
                submit(verb + value);
        });
        targets.addView(row, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }

    private static int phase(IrcClient.Phase phase) {
        return switch (phase) {
            case OFFLINE -> R.string.status_offline;
            case CONNECTING -> R.string.irc_connecting;
            case REGISTERING -> R.string.irc_registering;
            case ONLINE -> R.string.state_connected;
            case WAITING -> R.string.irc_waiting;
            case CLOSING -> R.string.irc_closing;
            case CLOSED -> R.string.irc_closed;
        };
    }

    void clear() {
        current = null;
        clearEditors();
        actions.backToChat(false);
        history.setAdapter(null);
        members.setAdapter(null);
        events.replace(Collections.emptyList());
        people.replace(Collections.emptyList());
        targets.removeAllViews();
        for (TextView label : new TextView[] {identity, topic, target, leave, send, features})
            label.setText(null);
        root.removeAllViews();
    }

    // Both lists are bounded by the snapshot reader. A synchronous
    // difference keeps old private rows out of background task queues.
    private abstract static class Rows<T> extends RecyclerView.Adapter<Row> {
        List<T> rows = Collections.emptyList();

        final boolean replace(List<T> next) {
            List<T> old = rows;
            if (old.equals(next))
                return false;
            var diff = DiffUtil.calculateDiff(new DiffUtil.Callback() {
                @Override
                public int getOldListSize() {
                    return old.size();
                }

                @Override
                public int getNewListSize() {
                    return next.size();
                }

                @Override
                public boolean areItemsTheSame(int before, int after) {
                    return old.get(before).equals(next.get(after));
                }

                @Override
                public boolean areContentsTheSame(int before, int after) {
                    return true;
                }
            }, false);
            rows = next;
            diff.dispatchUpdatesTo(this);
            return true;
        }

        @Override
        public int getItemCount() {
            return rows.size();
        }
    }

    private static final class Row extends RecyclerView.ViewHolder {
        Row(View item) {
            super(item);
            IrcForm.protect(item);
        }
    }

    private final class People extends Rows<IrcClient.Member> {
        @NonNull
        @Override
        public Row onCreateViewHolder(@NonNull ViewGroup parent, int type) {
            var button = UiFactory.textButton(context);
            button.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
            button.setLayoutParams(new RecyclerView.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            return new Row(button);
        }

        @Override
        public void onBindViewHolder(@NonNull Row row, int position) {
            var person = rows.get(position);
            MaterialButton button = (MaterialButton) row.itemView;
            String label = DisplayText.sanitize(person.prefixes() + person.nick(), 64);
            button.setText(label);
            button.setContentDescription(context.getString(R.string.irc_mention, label));
            button.setOnClickListener(v -> {
                int index = row.getBindingAdapterPosition();
                if (!active(v) || index == RecyclerView.NO_POSITION
                        || !person.equals(rows.get(index)) || !IrcPresentation.canChat(current)
                        || !IrcPresentation.channel(current.target()))
                    return;
                String addition = message.input.length() == 0
                        ? person.nick() + ", " : " " + person.nick() + " ";
                showChat();
                if (message.input.length() + addition.length() > IrcPresentation.LINE) {
                    message.error(R.string.irc_bad_message);
                    return;
                }
                message.input.append(addition);
                message.input.requestFocus();
            });
        }

        @Override
        public void onViewRecycled(@NonNull Row holder) {
            holder.itemView.setOnClickListener(null);
            holder.itemView.setContentDescription(null);
            ((MaterialButton) holder.itemView).setText(null);
        }
    }

    private final class Events extends Rows<IrcClient.Event> {
        @NonNull
        @Override
        public Row onCreateViewHolder(@NonNull ViewGroup parent, int type) {
            return new Row(LayoutInflater.from(parent.getContext())
                    .inflate(R.layout.irc_event, parent, false));
        }

        @Override
        public void onBindViewHolder(@NonNull Row row, int position) {
            renderEvent((MaterialCardView) row.itemView, rows.get(position), current.nick());
        }

        @Override
        public void onViewRecycled(@NonNull Row holder) {
            holder.itemView.setContentDescription(null);
            for (int id : new int[] {R.id.irc_event_label, R.id.irc_event_body, R.id.irc_event_tags})
                holder.itemView.<TextView>findViewById(id).setText(null);
        }
    }

    static void renderEvent(MaterialCardView card, IrcClient.Event event, String nick) {
        Context context = card.getContext();
        TextView heading = card.findViewById(R.id.irc_event_label);
        TextView body = card.findViewById(R.id.irc_event_body);
        TextView tags = card.findViewById(R.id.irc_event_tags);
        String text = IrcPresentation.eventBody(event);
        boolean mention = (event.kind() == IrcClient.Kind.MESSAGE
                || event.kind() == IrcClient.Kind.ACTION || event.kind() == IrcClient.Kind.NOTICE)
                && !event.sender().equalsIgnoreCase(nick) && IrcPresentation.mentions(text, nick);
        var label = new ArrayList<String>();
        if (mention)
            label.add(context.getString(R.string.irc_mentioned));
        label.add(context.getString(kind(event.kind())));
        if (!event.sender().isEmpty())
            label.add(DisplayText.sanitize(event.sender(), IrcPresentation.NICK));
        if (!event.target().isEmpty())
            label.add(DisplayText.sanitize(event.target(), IrcPresentation.CHANNEL));
        heading.setText(TextUtils.join(" · ", label));
        if (text.isEmpty() && !event.text().isEmpty())
            text = context.getString(R.string.irc_hidden);
        body.setText(text);
        body.setVisibility(text.isEmpty() ? View.GONE : View.VISIBLE);
        var metadata = new ArrayList<String>();
        if (!event.time().isEmpty())
            metadata.add(context.getString(R.string.irc_time, DisplayText.sanitize(event.time(), 24)));
        if (!event.account().isEmpty())
            metadata.add(context.getString(R.string.irc_account,
                    DisplayText.sanitize(event.account(), IrcPresentation.NICK)));
        tags.setText(TextUtils.join(" · ", metadata));
        tags.setVisibility(metadata.isEmpty() ? View.GONE : View.VISIBLE);
        card.setCardBackgroundColor(MaterialColors.getColor(card, mention
                ? com.google.android.material.R.attr.colorSecondaryContainer
                : com.google.android.material.R.attr.colorSurfaceContainerLow));
        int foreground = MaterialColors.getColor(card, mention
                ? com.google.android.material.R.attr.colorOnSecondaryContainer
                : com.google.android.material.R.attr.colorOnSurface);
        heading.setTextColor(foreground);
        body.setTextColor(foreground);
        tags.setTextColor(foreground);
        UiFactory.applyRowSemantics(card, TextUtils.join("\n",
                new CharSequence[] {heading.getText(), body.getText(), tags.getText()}));
    }

    private static int kind(IrcClient.Kind kind) {
        return switch (kind) {
            case MESSAGE -> R.string.irc_message;
            case ACTION -> R.string.irc_action;
            case NOTICE -> R.string.irc_notice;
            case JOIN -> R.string.irc_joined;
            case PART -> R.string.irc_parted;
            case QUIT -> R.string.irc_exited;
            case NICK -> R.string.irc_renamed;
            case KICK -> R.string.irc_kicked;
            case TOPIC -> R.string.irc_topic;
            case NAMES -> R.string.irc_members;
            case MODE -> R.string.irc_mode;
            case REPLY -> R.string.irc_reply;
            case ERROR -> R.string.irc_error;
            case STATUS -> R.string.irc_status;
            case OTR -> R.string.irc_no_otr;
            case INVITE -> R.string.irc_invited;
        };
    }
}
