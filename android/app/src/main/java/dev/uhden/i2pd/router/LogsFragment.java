/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: LogsFragment.
 *
 * Log screen with debounced local search, severity chips and a capped
 * visible list so a noisy daemon cannot exhaust the heap. Filtering,
 * empty-state and summary updates run on the main thread from LiveData,
 * and clearing retained logs requires a bound service.
 *
 */

package dev.uhden.i2pd.router;

import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModel;
import androidx.lifecycle.ViewModelProvider;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.chip.Chip;
import com.google.android.material.chip.ChipGroup;
import com.google.android.material.progressindicator.LinearProgressIndicator;
import com.google.android.material.textfield.TextInputEditText;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Recycler-backed log screen with local search and severity filters.
 * The list is capped so a noisy native log stream cannot exhaust heap.
 *
 * <p>Filtering and search are presentation only: they select from the
 * retained entries the view model publishes and never change the native
 * log ring or its level. Search input is debounced on the main looper
 * so a keystroke does not re-diff the list, and the pending debounce is
 * cancelled in {@code onDestroyView} so a retained {@link Handler}
 * cannot touch a released adapter.</p>
 *
 * <p>Bounds: at most {@value #MAX_VISIBLE_LOGS} entries are retained
 * from a published batch and the same cap is applied again after
 * filtering, so both the model list and the adapter input stay bounded
 * no matter how large the published batch was. Clearing retained
 * logs and changing timed diagnostics require a bound service.</p>
 *
 * <p>View updates and callbacks run on the main thread; only the
 * adapter's own diff is computed off it. Only the filter ID is saved.
 * The bounded query stays in memory across configuration changes.</p>
 */
public class LogsFragment extends Fragment {
    private static final String STATE_FILTER = "log_filter";
    private static final int MAX_VISIBLE_LOGS = 1000;
    private static final long SEARCH_DEBOUNCE_MS = 250L;

    private RouterViewModel viewModel;
    private UiTransientDialogs dialogs;
    private LogAdapter adapter;
    private RecyclerView logsList;
    private TextInputEditText search;
    private ChipGroup filterGroup;
    private TextView emptyText;
    private TextView summary;
    private LinearProgressIndicator progress;
    private MaterialButton clearLogs;
    private Handler searchHandler;

    private final List<LogEntry> allLogs = new ArrayList<>();
    private final List<LogEntry> events = new ArrayList<>();
    private long eventFloor;
    private long eventLost;
    private String eventData = "";
    private String eventGeneration = "";

    private List<LogEntry> selectedRows() {
        return filterId == R.id.filter_events ? events : allLogs;
    }
    private final Runnable applySearchFilter = () -> applyFilters(false);
    /** A search may contain private log data. Never copy it to a Bundle. */
    public static final class Search extends ViewModel {
        private String query = "";
    }

    private Search filter;
    private int filterId = R.id.filter_all;
    private LogLevel levelFilter = LogLevel.ALL;
    private boolean serviceConnected;

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        UiAppearance.acquirePrivate(requireActivity(), this);
        return inflater.inflate(R.layout.fragment_logs, container, false);
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        viewModel = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        filter = new ViewModelProvider(this).get(Search.class);
        dialogs = new UiTransientDialogs(this, viewModel);

        logsList = view.findViewById(R.id.logs_list);
        search = view.findViewById(R.id.logs_search);
        filterGroup = view.findViewById(R.id.logs_filter_group);
        emptyText = view.findViewById(R.id.logs_empty_text);
        summary = view.findViewById(R.id.logs_summary);
        progress = view.findViewById(R.id.logs_progress);
        clearLogs = view.findViewById(R.id.button_clear_logs);
        if (android.os.Build.VERSION.SDK_INT >= 30)
            view.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
        dialogs.bind(view.findViewById(R.id.timed_logs));
        view.findViewById(R.id.timed_logs).setOnClickListener(button -> {
            if (getView() == view && button.isEnabled())
                showWindows(button, dialogs.token());
        });
        searchHandler = new Handler(Looper.getMainLooper());

        if (savedInstanceState != null) {
            filterId = savedInstanceState.getInt(STATE_FILTER, R.id.filter_all);
        }

        adapter = new LogAdapter(requireContext());
        LinearLayoutManager layoutManager = new LinearLayoutManager(requireContext());
        layoutManager.setStackFromEnd(false);
        logsList.setLayoutManager(layoutManager);
        logsList.setItemAnimator(null);
        logsList.setAdapter(adapter);

        search.setText(filter.query);
        search.setSelection(search.length());
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {
                // Not needed.
            }

            @Override
            public void onTextChanged(CharSequence text, int start, int before, int count) {
                // Not needed.
            }

            @Override
            public void afterTextChanged(Editable editable) {
                if (getView() != view)
                    return;
                filter.query = editable == null ? "" : editable.toString();
                if (searchHandler != null) {
                    searchHandler.removeCallbacks(applySearchFilter);
                    searchHandler.postDelayed(applySearchFilter, SEARCH_DEBOUNCE_MS);
                }
            }
        });

        if (!(filterGroup.findViewById(filterId) instanceof Chip))
            filterId = R.id.filter_all;
        filterGroup.check(filterId);
        levelFilter = levelForFilter(filterId);
        filterGroup.setOnCheckedStateChangeListener((group, checkedIds) -> {
            if (getView() != view)
                return;
            if (checkedIds.isEmpty()) {
                filterId = R.id.filter_all;
            } else {
                filterId = checkedIds.get(0);
            }
            levelFilter = levelForFilter(filterId);
            if (searchHandler != null) {
                searchHandler.removeCallbacks(applySearchFilter);
            }
            applyFilters(false);
        });

        clearLogs.setOnClickListener(ignored -> {
            if (getView() != view || !isResumed() || isStateSaved() || !clearLogs.isEnabled())
                return;
            if (filterId == R.id.filter_events) {
                if (!events.isEmpty())
                    eventFloor = events.get(events.size() - 1).sequence();
                eventLost = 0;
                events.clear();
                applyFilters(false);
                return;
            }
            if (getActivity() instanceof MainActivity main)
                main.confirm(R.string.confirm_clear_logs_title, R.string.confirm_clear_logs_message,
                        R.string.action_clear_logs, () -> getView() == view && isResumed()
                                && serviceConnected && filterId != R.id.filter_events
                                && !allLogs.isEmpty(),
                        () -> {
                            viewModel.clearLogs();
                            Toast.makeText(main, R.string.logs_cleared, Toast.LENGTH_SHORT).show();
                        });
        });

        viewModel.getSnapshot().observe(getViewLifecycleOwner(), snapshot -> {
            eventData = snapshot == null ? "" : snapshot.events();
            List<LogEntry> rows = RouterStatusParser.parseEvents(eventData);
            eventLost = 0;
            if (!rows.isEmpty()) {
                String generation =
                        eventData.substring(eventData.lastIndexOf(',') + 1).split("/", 3)[1];
                if (!generation.equals(eventGeneration)
                        || rows.get(rows.size() - 1).sequence() < eventFloor) {
                    eventFloor = 0;
                    eventGeneration = generation;
                }
                eventLost = Math.max(0L, rows.get(0).sequence() - 1 - eventFloor);
            }
            events.clear();
            for (LogEntry row : rows) {
                if (row.sequence() > eventFloor)
                    events.add(row);
            }
            if (filterId == R.id.filter_events)
                applyFilters(true);
        });

        progress.setContentDescription(getString(R.string.logs_loading));

        viewModel.getLogs().observe(getViewLifecycleOwner(), entries -> {
            allLogs.clear();
            if (entries != null) {
                int start = Math.max(0, entries.size() - MAX_VISIBLE_LOGS);
                for (int i = start; i < entries.size(); i++) {
                    LogEntry entry = entries.get(i);
                    if (entry != null) {
                        allLogs.add(entry);
                    }
                }
            }
            applyFilters(true);
        });

        viewModel.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            serviceConnected = Boolean.TRUE.equals(connected);
            updateEmptyState();
            updateClearButton();
        });

        applyFilters(false);
    }

    /*
     * Recompute the visible list from the retained entries and submit
     * it.
     *
     * <p>Main thread. Applies the severity filter and the query, keeps
     * the newest {@value #MAX_VISIBLE_LOGS} matches and posts the
     * empty-state, summary and clear-button updates from the diff
     * completion callback, so the summary always describes the list the
     * adapter actually holds. That callback re-checks {@code isAdded()}
     * and the view because a diff can complete after the view was
     * destroyed.</p>
     *
     * @param scrollToNewest follow the tail when the user was already
     *                       at the bottom; a scrolled-up reader is
     *                       never yanked away
     */
    private void applyFilters(boolean scrollToNewest) {
        if (!isAdded() || adapter == null) {
            return;
        }
        boolean wasAtBottom = isAtBottom();
        List<LogEntry> filtered = new ArrayList<>();
        String normalizedQuery = filter.query.trim().toLowerCase(Locale.ROOT);
        if (filterId == R.id.filter_events && normalizedQuery.contains("@")) {
            filtered.addAll(RouterStatusParser.parseEvents(eventData, eventFloor, normalizedQuery));
        } else
            for (LogEntry entry : selectedRows()) {
                if ((filterId == R.id.filter_events || matchesLevel(entry))
                        && matchesQuery(entry, normalizedQuery)) {
                    filtered.add(entry);
                }
            }

        int start = Math.max(0, filtered.size() - MAX_VISIBLE_LOGS);
        List<LogEntry> visible =
                start == 0 ? filtered : new ArrayList<>(filtered.subList(start, filtered.size()));

        var target = adapter;
        target.submitList(visible, () -> {
            if (!isAdded() || getView() == null || adapter != target) {
                return;
            }
            if (scrollToNewest && wasAtBottom && !visible.isEmpty()) {
                logsList.scrollToPosition(visible.size() - 1);
            }
            updateEmptyState();
            updateSummary();
            updateClearButton();
        });
    }

    private static LogLevel levelForFilter(int id) {
        if (id == R.id.filter_error)
            return LogLevel.ERROR;
        if (id == R.id.filter_warn)
            return LogLevel.WARN;
        if (id == R.id.filter_info)
            return LogLevel.INFO;
        if (id == R.id.filter_debug)
            return LogLevel.DEBUG;
        return LogLevel.ALL;
    }

    private boolean matchesLevel(@NonNull LogEntry entry) {
        return LogFilter.passes(levelFilter, entry.level());
    }

    private boolean matchesQuery(@NonNull LogEntry entry, @NonNull String normalizedQuery) {
        return LogFilter.matchesQuery(entry, normalizedQuery);
    }

    private boolean isAtBottom() {
        if (logsList == null || adapter == null || adapter.getItemCount() == 0) {
            return true;
        }
        RecyclerView.LayoutManager manager = logsList.getLayoutManager();
        if (!(manager instanceof LinearLayoutManager linearManager)) {
            return true;
        }
        return linearManager.findLastVisibleItemPosition() >= adapter.getItemCount() - 2;
    }

    private void updateEmptyState() {
        if (!isAdded() || emptyText == null) {
            return;
        }
        boolean empty = adapter == null || adapter.getItemCount() == 0;
        emptyText.setVisibility(empty ? View.VISIBLE : View.GONE);
        if (empty && emptyText != null) {
            if (selectedRows().isEmpty() && !serviceConnected) {
                emptyText.setText(R.string.logs_loading);
            } else if (selectedRows().isEmpty()) {
                emptyText.setText(R.string.logs_empty);
            } else {
                emptyText.setText(R.string.logs_empty_filtered);
            }
        }
        if (logsList != null) {
            logsList.setVisibility(empty ? View.GONE : View.VISIBLE);
            logsList.setImportantForAccessibility(empty
                            ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                            : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);
        }
        if (progress != null) {
            boolean animate =
                    empty && !serviceConnected && UiAppearance.motionEnabled(requireContext());
            progress.setVisibility(animate ? View.VISIBLE : View.GONE);
        }
    }

    private void updateSummary() {
        if (!isAdded() || summary == null) {
            return;
        }
        int shown = adapter == null ? 0 : adapter.getItemCount();
        int retained = selectedRows().size();
        if (retained == 0) {
            summary.setVisibility(View.GONE);
            return;
        }
        summary.setVisibility(View.VISIBLE);
        UiFormat.setTextIfChanged(summary,
                getResources().getQuantityString(R.plurals.logs_summary, shown, shown, retained)
                        + (filterId == R.id.filter_events && eventLost > 0
                                        ? " · " + getString(R.string.event_loss, eventLost)
                                        : ""));
    }

    private void updateClearButton() {
        if (clearLogs != null) {
            // Without a bound service there is no retained list to
            // clear.
            clearLogs.setText(filterId == R.id.filter_events ? R.string.event_clear
                                                             : R.string.action_clear_logs);
            clearLogs.setEnabled(serviceConnected && !selectedRows().isEmpty());
        }
    }

    private void showWindows(View button, UiDialogEpoch.Token token) {
        if (!dialogs.begin(token, button))
            return;
        viewModel.addressReview("LOG-WINDOWS", reply -> {
            if (!dialogs.finish(token, button))
                return;
            int[] nameIds = {R.string.network_ntcp2, R.string.network_ssu2,
                    R.string.log_window_netdb, R.string.log_window_tunnel,
                    R.string.log_window_i2psnark, R.string.services_sam, R.string.services_i2cp,
                    R.string.log_window_streaming};
            String[] names = new String[nameIds.length];
            for (int i = 0; i < nameIds.length; ++i)
                names[i] = getString(nameIds[i]);
            String[] lines = reply == null ? new String[0] : reply.split("\n");
            if (lines.length != names.length)
                return;
            for (int i = 0; i < names.length; ++i) {
                if (!lines[i].matches("window[.]" + i + "=[0-5]/[0-9]{1,3}"))
                    return;
                names[i] += "   " + lines[i].substring(9);
            }
            var chooser = UiFactory.dialog(requireContext())
                                  .setTitle(R.string.log_window_detail)
                                  .setItems(names, (source, which) -> {
                                      if (dialogs.owns(token, source))
                                          chooseLevel(button, token, names[which], which);
                                  })
                                  .setNegativeButton(R.string.action_cancel, null)
                                  .create();
            dialogs.show(token, chooser);
        });
    }

    private void chooseLevel(View button, UiDialogEpoch.Token token, String title, int index) {
        String[] levels = {
                getString(R.string.log_window_level, 3, getString(R.string.pref_loglevel_warn), 300),
                getString(R.string.log_window_level, 4, getString(R.string.pref_loglevel_info), 300),
                getString(R.string.log_window_level, 5, getString(R.string.pref_loglevel_debug), 300),
                getString(R.string.log_window_reset)};
        var chooser = UiFactory.dialog(requireContext())
                              .setTitle(title)
                              .setNegativeButton(R.string.action_cancel, null)
                              .setItems(levels, (source, choice) -> {
                                  if (!dialogs.owns(token, source) || !dialogs.begin(token, button))
                                      return;
                                  source.dismiss();
                                  String suffix = choice == 3 ? "3 0" : (choice + 3) + " 300";
                                  String command = "ADMIN LOG-WINDOW " + index + " " + suffix;
                                  viewModel.addressReview(command, result -> {
                                      if (!dialogs.finish(token, button))
                                          return;
                                      var reply = AdminReply.read(command, result);
                                      if (reply != AdminReply.OK)
                                          android.widget.Toast.makeText(requireContext(),
                                                  UiText.adminNotice(reply, R.string.state_unknown,
                                                          R.string.operation_failed),
                                                  android.widget.Toast.LENGTH_LONG).show();
                                      showWindows(button, token);
                                  });
                              })
                              .create();
        dialogs.show(token, chooser);
    }

    @Override
    public void onDestroyView() {
        if (searchHandler != null) {
            searchHandler.removeCallbacksAndMessages(null);
            searchHandler = null;
        }
        logsList.setAdapter(null);
        adapter = null;
        logsList = null;
        search = null;
        filterGroup = null;
        emptyText = summary = null;
        progress = null;
        clearLogs = null;
        allLogs.clear();
        events.clear();
        eventData = "";
        serviceConnected = false;
        viewModel = null;
        UiAppearance.releasePrivate(requireActivity(), this);
        super.onDestroyView();
    }

    @Override
    public void onSaveInstanceState(@NonNull Bundle outState) {
        outState.putInt(STATE_FILTER, filterId);
        super.onSaveInstanceState(outState);
    }
}
