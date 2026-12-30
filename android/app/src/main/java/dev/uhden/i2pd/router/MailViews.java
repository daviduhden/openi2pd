/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private mail form controls.
 */
package dev.uhden.i2pd.router;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.text.InputFilter;
import android.text.InputType;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.textclassifier.TextClassifier;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.activity.result.contract.ActivityResultContract;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;

import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

/** Main-thread controls shared by the private screen and its dialogs. */
final class MailViews {
    private MailViews() {}

    sealed interface Selection permits NoDocument, Document {}
    enum NoDocument implements Selection { CANCELED, REFUSED }
    record Document(Uri uri) implements Selection {
        @Override
        public String toString() {
            return "Mail document";
        }
    }

    // Keep permission checks on the actual picker result. A previous
    // grant for the same URI cannot supply missing consent here.
    private abstract static class TextDocument<I> extends ActivityResultContract<I, Selection> {
        private final ActivityResultContract<I, Uri> picker;
        private final int permissions;

        TextDocument(ActivityResultContract<I, Uri> picker, int permissions) {
            this.picker = picker;
            this.permissions = permissions;
        }

        @Override
        @NonNull
        public Intent createIntent(@NonNull Context context, @NonNull I input) {
            return picker.createIntent(context, input).putExtra(Intent.EXTRA_LOCAL_ONLY, true);
        }

        @Override
        @NonNull
        public Selection parseResult(int code, @Nullable Intent result) {
            if (code != Activity.RESULT_OK)
                return NoDocument.CANCELED;
            if (result == null || (result.getFlags() & permissions) != permissions
                    || (result.getFlags() & Intent.FLAG_GRANT_PREFIX_URI_PERMISSION) != 0)
                return NoDocument.REFUSED;
            Uri uri = result.getData();
            if (uri == null || uri.toString().length() > 8192 || !"content".equals(uri.getScheme())
                    || uri.getAuthority() == null
                    || !uri.getAuthority().matches("(?:[0-9]{1,10}@)?[A-Za-z0-9._-]{1,255}")
                    || DocumentsContract.isTreeUri(uri))
                return NoDocument.REFUSED;
            // Check the standalone document shape before displaying
            // the provider. The worker verifies provider registration.
            var path = uri.getPathSegments();
            if (path.size() != 2 || !"document".equals(path.get(0)) || path.get(1).isEmpty())
                return NoDocument.REFUSED;
            return new Document(uri);
        }
    }

    static final class OpenText extends TextDocument<String[]> {
        OpenText() {
            super(new ActivityResultContracts.OpenDocument(), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }
    }

    static final class CreateText extends TextDocument<String> {
        CreateText() {
            // The worker opens "rw" to inspect the existing size before writing.
            super(new ActivityResultContracts.CreateDocument("text/plain"),
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        }
    }

    static void protect(View view) {
        view.setSaveFromParentEnabled(false);
        view.setSaveEnabled(false);
        view.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        if (view instanceof TextView text) {
            text.setAutoLinkMask(0);
            text.setLinksClickable(false);
            text.setTextClassifier(TextClassifier.NO_OP);
        }
        if (Build.VERSION.SDK_INT >= 30)
            view.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
    }

    static LinearLayout column(Context context) {
        var result = new LinearLayout(context);
        result.setOrientation(LinearLayout.VERTICAL);
        protect(result);
        return result;
    }

    static LinearLayout card(LinearLayout parent, @StringRes int heading) {
        var context = parent.getContext();
        var card = UiFactory.card(context);
        var panel = column(context);
        panel.addView(UiFactory.heading(context, context.getString(heading)));
        card.addView(panel);
        var params = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = context.getResources().getDimensionPixelSize(R.dimen.margin_small);
        parent.addView(card, params);
        return panel;
    }

    static AdaptiveGrid actions(LinearLayout parent) {
        var grid = new AdaptiveGrid(parent.getContext(), null);
        parent.addView(grid);
        return grid;
    }

    static TextView label(ViewGroup parent, CharSequence content) {
        var text = UiFactory.body(parent.getContext(), "");
        protect(text);
        text.setText(content);
        parent.addView(text);
        return text;
    }

    static TextInputEditText field(LinearLayout parent, @StringRes int label, int limit) {
        var box = new TextInputLayout(parent.getContext());
        box.setHint(label);
        box.setHintMaxLines(4);
        box.setHintAnimationEnabled(UiAppearance.motionEnabled(parent.getContext()));
        box.setBoxBackgroundMode(TextInputLayout.BOX_BACKGROUND_OUTLINE);
        protect(box);
        var input = new TextInputEditText(box.getContext());
        int flags = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        if (label == R.string.mail_password)
            flags |= InputType.TYPE_TEXT_VARIATION_PASSWORD;
        boolean multi = label == R.string.mail_body;
        input.setInputType(multi ? flags | InputType.TYPE_TEXT_FLAG_MULTI_LINE : flags);
        if (label == R.string.mail_password)
            input.setLongClickable(false);
        if (multi) {
            input.setMinLines(4);
            input.setGravity(android.view.Gravity.TOP | android.view.Gravity.START);
        }
        // Request a numeric keyboard without rewriting pasted input.
        if (label == R.string.mail_number)
            input.setRawInputType(InputType.TYPE_CLASS_NUMBER);
        input.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING
                | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        // Preserve an overflow witness, including a surrogate pair.
        input.setFilters(new InputFilter[] {new InputFilter.LengthFilter(limit + 2)});
        protect(input);
        box.addView(input);
        parent.addView(box);
        return input;
    }

    static String value(TextInputEditText field) {
        var text = field.getText();
        return text == null ? "" : text.toString();
    }

    static void editing(View root, boolean enabled) {
        if (root instanceof TextInputLayout || !(root instanceof ViewGroup group)) {
            root.setEnabled(enabled);
            return;
        }
        for (int i = 0; i < group.getChildCount(); ++i)
            editing(group.getChildAt(i), enabled);
    }
}
