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

import java.io.File;

import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

/*
 * Application identity and license information. No secrets, keys or
 * native pointers are displayed. The ABI shown is the device ABI; the
 * daemon data directory follows the application-specific storage
 * layout.
 */
public class AboutFragment extends Fragment {
    private static final String DATA_DIRECTORY_NAME = "open-i2pd";
    private final UiDialogEpoch dialogs = new UiDialogEpoch();

    @Override
    public void onDestroyView() {
        dialogs.retireView();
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
        TextView license = view.findViewById(R.id.text_license);

        version.setText(versionText(context));
        abi.setText(abiText());
        buildType.setText(
                isDebuggable(context) ? R.string.about_build_debug : R.string.about_build_release);
        dataDirectory.setText(dataDirectory(context));
        license.setText(R.string.about_license_summary);
        var model = new androidx.lifecycle.ViewModelProvider(requireActivity())
                            .get(RouterViewModel.class);
        TextView trust = view.findViewById(R.id.text_trust);
        TextView family = view.findViewById(R.id.button_family);
        model.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            dialogs.retireView();
            family.setVisibility(View.GONE);
            trust.setText(R.string.value_unknown);
            if (!Boolean.TRUE.equals(connected))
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
        });

        view.findViewById(R.id.button_open_repository)
                .setOnClickListener(ignored -> openUrl(getString(R.string.repository_url)));
        view.findViewById(R.id.button_open_license)
                .setOnClickListener(ignored -> openUrl(getString(R.string.license_url)));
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
            if (!dialogs.maySubmit(token, isAdded(), !button.isEnabled()))
                return;
            var column = UiFactory.scrollingColumn(requireContext());
            var box = new TextInputLayout(requireContext());
            box.setHint(getString(R.string.about_family_name));
            var field = new TextInputEditText(box.getContext());
            field.setSingleLine(true);
            // Keep one over-limit character so truncation cannot
            // turn an invalid name into a different valid name.
            field.setFilters(
                    new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(33)});
            field.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                    | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
            box.addView(field);
            column.content().addView(box);
            var prompt = new MaterialAlertDialogBuilder(requireContext())
                                 .setTitle(getString(R.string.about_family_next, before))
                                 .setView(column.scroll())
                                 .setNegativeButton(R.string.action_cancel, null)
                                 .setPositiveButton(R.string.plan_review,
                                         (source, which) -> {
                                             if (!dialogs.maySubmit(
                                                         token, isAdded(), !button.isEnabled()))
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
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.plan_review)
                        .setMessage(getString(R.string.about_family_confirm, before, after))
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.plan_save,
                                (source, which) -> {
                                    if (!dialogs.maySubmit(token, isAdded(), !button.isEnabled()))
                                        return;
                                    button.setEnabled(false);
                                    model.addressReview(
                                            "ADMIN FAMILY-SAVE " + before + " " + after, result -> {
                                                if (!dialogs.isCurrent(token) || !isAdded())
                                                    return;
                                                model.addressReview("TRUST", raw -> {
                                                    if (!dialogs.isCurrent(token) || !isAdded())
                                                        return;
                                                    String saved =
                                                            TrustSummary.savedMembership(raw);
                                                    bindFamily(model, button, token, saved);
                                                    boolean ok = result != null
                                                            && result.contains("result=ok\n")
                                                            && after.equals(saved);
                                                    Toast.makeText(requireContext(),
                                                                 ok ? R.string.plan_saved
                                                                    : R.string.plan_fail,
                                                                 Toast.LENGTH_LONG)
                                                            .show();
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
    private String dataDirectory(@NonNull Context context) {
        File base = context.getExternalFilesDir(null);
        if (base == null) {
            base = context.getFilesDir();
        }
        if (base == null) {
            return getString(R.string.about_data_unavailable);
        }
        return new File(base, DATA_DIRECTORY_NAME).getAbsolutePath();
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
