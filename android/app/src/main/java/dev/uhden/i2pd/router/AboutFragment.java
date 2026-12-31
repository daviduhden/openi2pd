/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: AboutFragment.
 *
 * Renders application identity: version name and code, device ABI list,
 * build type, the app-specific daemon data directory and a license
 * summary, plus buttons that open the repository and license pages.
 * Failed package lookups or browser launches degrade to placeholders
 * and a toast instead of crashing.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.core.content.pm.PackageInfoCompat;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import com.google.android.material.textfield.TextInputLayout;

/*
 * Application identity and license information. No secrets, keys or
 * native pointers are displayed. The ABI shown is the device ABI; the
 * daemon data directory comes from the shared internal-first policy or
 * the service snapshot on a worker thread, never from a duplicated
 * external-storage path.
 */
public class AboutFragment extends Fragment {
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    private ExecutorService dataDirExecutor;
    private volatile boolean serviceDataDirSeen;

    @Override
    public void onResume() {
        super.onResume();
        refreshSecurity(requireView());
        refreshTrust(new ViewModelProvider(requireActivity()).get(RouterViewModel.class),
                requireView());
    }

    @Override
    public void onStop() {
        dialogs.retireView();
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        dialogs.retireView();
        if (dataDirExecutor != null) {
            dataDirExecutor.shutdownNow();
            dataDirExecutor = null;
        }
        super.onDestroyView();
    }

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        return inflater.inflate(R.layout.fragment_about, container, false);
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        Context context = requireContext();

        TextView version = view.findViewById(R.id.text_app_version);
        TextView abi = view.findViewById(R.id.text_native_abi);
        TextView buildType = view.findViewById(R.id.text_build_type);
        TextView dataDirectory = view.findViewById(R.id.text_data_directory);
        TextView security = view.findViewById(R.id.text_security_status);
        TextView license = view.findViewById(R.id.text_license);

        version.setText(versionText(context));
        abi.setText(abiText());
        buildType.setText(
                isDebuggable(context) ? R.string.about_build_debug : R.string.about_build_release);
        dataDirectory.setText(R.string.about_data_unavailable);
        security.setText(AndroidSecurityStatus.render(context));
        license.setText(R.string.about_license_summary);
        var model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        Runnable refresh = () -> {
            if (isResumed())
                refreshTrust(model, view);
            else
                dialogs.retireView();
        };
        model.getServiceConnected().observe(getViewLifecycleOwner(), ignored -> refresh.run());
        serviceDataDirSeen = false;
        model.getSnapshot().observe(getViewLifecycleOwner(), snapshot -> {
            if (snapshot == null)
                return;
            DaemonWrapper.DataDirStatus status = snapshot.dataDirStatus();
            if (status == null)
                status = DaemonWrapper.DataDirStatus.pending;
            String path = snapshot.dataDirPath();
            if (path == null)
                path = "";
            if (status == DaemonWrapper.DataDirStatus.pending && path.isEmpty())
                return;
            serviceDataDirSeen = true;
            dataDirectory.setText(formatDataDir(
                    context, path, status.getStatusStringResourceId()));
        });
        UiTransientDialogs.watchRouter(this, model, refresh);
        dataDirExecutor = Executors.newSingleThreadExecutor();
        Context appContext = context.getApplicationContext();
        if (appContext == null)
            appContext = context;
        final Context resolverContext = appContext;
        try {
            dataDirExecutor.execute(() -> {
                String path = "";
                int status = R.string.data_dir_status_unsafe;
                try {
                    DaemonWrapper.DataDirPolicy.Selection selection =
                            DaemonWrapper.withDataDirLock(resolverContext,
                                    () -> DaemonWrapper.resolveDataDirSelection(resolverContext));
                    path = selection.dataDir().getAbsolutePath();
                    status = selection.status().getStatusStringResourceId();
                } catch (IOException | RuntimeException failure) {
                    path = "";
                    status = R.string.data_dir_status_unsafe;
                }
                final String resolvedPath = path;
                final int resolvedStatus = status;
                view.post(() -> {
                    if (!isAdded() || getView() != view || serviceDataDirSeen)
                        return;
                    if (dataDirectory != null)
                        dataDirectory.setText(formatDataDir(
                                context, resolvedPath, resolvedStatus));
                });
            });
        } catch (RuntimeException ignored) {
            dataDirectory.setText(R.string.about_data_unavailable);
        }
        view.findViewById(R.id.button_open_repository).setOnClickListener(ignored -> {
            if (getView() == view && isResumed())
                openUrl(getString(R.string.repository_url));
        });
        view.findViewById(R.id.button_open_license).setOnClickListener(ignored -> {
            if (getView() == view && isResumed())
                openUrl(getString(R.string.license_url));
        });
    }

    private void refreshSecurity(View view) {
        TextView security = view.findViewById(R.id.text_security_status);
        if (security != null)
            security.setText(AndroidSecurityStatus.render(requireContext()));
    }

    private void refreshTrust(RouterViewModel model, View view) {
        dialogs.retireView();
        TextView trust = view.findViewById(R.id.text_trust);
        TextView family = view.findViewById(R.id.button_family);
        family.setVisibility(View.GONE);
        family.setOnClickListener(null);
        trust.setText(R.string.value_unknown);
        if (!Boolean.TRUE.equals(model.getServiceConnected().getValue()))
            return;
        dialogs.openView();
        var token = dialogs.token();
        model.addressReview("TRUST", raw -> {
            if (!dialogs.isCurrent(token) || !isAdded() || getView() != view)
                return;
            bindFamily(model, family, token, TrustSummary.savedMembership(raw));
            String member = TrustSummary.membership(raw);
            String label = member == null ? getString(R.string.value_unknown)
                    : member.equals("-")
                    ? getString(R.string.about_membership_none)
                    : getString(R.string.about_membership_verified, member);
            trust.setText(getString(R.string.about_trust_summary, label,
                    trustLine(R.string.about_family, raw, "family"),
                    trustLine(R.string.about_reseed, raw, "reseed")));
            int regions = TrustSummary.regionCount(raw);
            if (regions > 0)
                trust.append("\n" + getString(R.string.about_regions) + " " + regions);
        });
    }

    private boolean maySubmit(UiDialogEpoch.Token token, TextView button) {
        return dialogs.maySubmit(token, isResumed() && !isStateSaved(), !button.isEnabled());
    }

    private void bindFamily(
            RouterViewModel model, TextView button, UiDialogEpoch.Token token, String before) {
        if (before == null) {
            button.setVisibility(View.GONE);
            return;
        }
        button.setVisibility(View.VISIBLE);
        button.setEnabled(true);
        button.setText(getString(R.string.about_family_next, before));
        button.setOnClickListener(v -> {
            if (!maySubmit(token, button))
                return;
            var column = UiFactory.scrollingColumn(requireContext());
            var box = new TextInputLayout(requireContext());
            box.setHint(getString(R.string.about_family_name));
            var field = UiFactory.technicalField(box, 32, false);
            box.addView(field);
            column.content().addView(box);
            var prompt = UiFactory.dialog(requireContext())
                                 .setTitle(getString(R.string.about_family_next, before))
                                 .setView(column.scroll())
                                 .setNegativeButton(R.string.action_cancel, null)
                                 .setPositiveButton(R.string.plan_review,
                                         (source, which) -> {
                                             if (!maySubmit(token, button)
                                                     || !(source instanceof android.app.Dialog d)
                                                     || !d.isShowing())
                                                 return;
                                             var after = String.valueOf(field.getText());
                                             if (!TrustSummary.validLabel(after)
                                                     || after.equals(before)) {
                                                 Toast.makeText(requireContext(),
                                                              R.string.about_family_invalid,
                                                              Toast.LENGTH_LONG)
                                                         .show();
                                                 return;
                                             }
                                             confirmFamily(model, button, token, before, after);
                                         })
                                 .create();
            var registration = dialogs.replace(token, prompt::dismiss);
            if (registration == null)
                return;
            prompt.setOnDismissListener(ignored -> dialogs.dismissed(registration));
            prompt.show();
        });
    }

    private void confirmFamily(RouterViewModel model, TextView button, UiDialogEpoch.Token token,
            String before, String after) {
        var confirm =
                UiFactory.dialog(requireContext())
                        .setTitle(R.string.plan_review)
                        .setMessage(getString(R.string.about_family_confirm, before, after))
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.plan_save,
                                (source, which) -> {
                                    if (!maySubmit(token, button)
                                            || !(source instanceof android.app.Dialog d)
                                            || !d.isShowing())
                                        return;
                                    button.setEnabled(false);
                                    String command = "ADMIN FAMILY-SAVE " + before + " " + after;
                                    model.addressReview(command, result -> {
                                                if (!dialogs.isCurrent(token) || !isAdded())
                                                    return;
                                                model.addressReview("TRUST", raw -> {
                                                    if (!dialogs.isCurrent(token) || !isAdded())
                                                        return;
                                                    String saved =
                                                            TrustSummary.savedMembership(raw);
                                                    bindFamily(model, button, token, saved);
                                                    int savedStatus = after.equals(saved)
                                                            ? R.string.plan_saved
                                                            : R.string.admin_unknown;
                                                    int notice = UiText.adminNotice(
                                                            AdminReply.read(command, result),
                                                            savedStatus, R.string.plan_fail);
                                                    Toast.makeText(requireContext(), notice,
                                                                 Toast.LENGTH_LONG).show();
                                                });
                                            });
                                })
                        .create();
        var registration = dialogs.replace(token, confirm::dismiss);
        if (registration == null)
            return;
        confirm.setOnDismissListener(ignored -> dialogs.dismissed(registration));
        confirm.show();
    }

    @NonNull
    private String trustLine(int purpose, String raw, String prefix) {
        var summary = TrustSummary.parse(raw, prefix);
        String status = summary == null ? getString(R.string.value_unknown)
                : !summary.attempted()
                ? getString(R.string.about_trust_unloaded)
                : getString(R.string.about_trust_counts, summary.loaded(), summary.rejected(),
                          summary.revoked(), summary.warnings())
                        + (summary.complete() ? "" : " " + getString(R.string.about_trust_failed));
        return getString(purpose) + " · " + status;
    }

    @NonNull
    private String versionText(@NonNull Context context) {
        try {
            PackageInfo info =
                    context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            String name = TextUtils.isEmpty(info.versionName)
                    ? context.getString(R.string.value_unknown)
                    : info.versionName;
            return context.getString(R.string.about_version_format, name,
                    PackageInfoCompat.getLongVersionCode(info));
        } catch (PackageManager.NameNotFoundException | RuntimeException exception) {
            return context.getString(R.string.value_unknown);
        }
    }

    @NonNull
    private String abiText() {
        String[] abis = Build.SUPPORTED_ABIS;
        if (abis == null || abis.length == 0) {
            return getString(R.string.value_unknown);
        }
        return TextUtils.join(", ", abis);
    }

    private static boolean isDebuggable(@NonNull Context context) {
        ApplicationInfo info = context.getApplicationInfo();
        return info != null && (info.flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
    }

    @NonNull
    private static String formatDataDir(
            @NonNull Context context, @NonNull String path, int statusResourceId) {
        String status = context.getString(statusResourceId);
        if (path.isEmpty()) {
            return context.getString(R.string.about_data_unavailable) + "\n" + status;
        }
        return path + "\n" + status;
    }

    private void openUrl(@NonNull String url) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        try {
            startActivity(intent);
        } catch (RuntimeException exception) {
            Toast.makeText(requireContext(), R.string.no_browser_available, Toast.LENGTH_SHORT)
                    .show();
        }
    }
}
