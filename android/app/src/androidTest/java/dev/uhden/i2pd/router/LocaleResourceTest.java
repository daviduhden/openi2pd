/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: LocaleResourceTest.
 *
 * Instrumentation test that builds locale-overridden contexts for
 * supported Spanish, Russian and Simplified Chinese catalogs, checks
 * unsupported locales fall back to English, and verifies the active UI
 * locale without mutating the process locale.
 *
 * It is intended for the manual device job.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Configuration;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.Locale;

/*
 * The Android product ships English, Spanish, Russian and Simplified
 * Chinese UI catalogs. Unsupported locales must fall back to English;
 * supported locales must resolve a translated catalog.
 *
 * <p>The test uses createConfigurationContext rather than changing the
 * process/device default locale and is prepared for the manual device
 * job.</p>
 */
@RunWith(AndroidJUnit4.class)
public final class LocaleResourceTest {
    private static final int[] SAMPLE_STRINGS = {
            R.string.action_start,
            R.string.action_stop,
            R.string.action_exit,
            R.string.action_graceful_stop,
            R.string.action_cancel_graceful_stop,
            R.string.action_reload_tunnels_config,
            R.string.gracefulShutdownInProgress,
            R.string.uninitialized,
            R.string.starting,
            R.string.startedOkay,
            R.string.startFailed,
            R.string.stopped,
            R.string.services_http_proxy,
            R.string.services_socks_proxy,
            R.string.menu_item_battery_optimizations_str,
            R.string.battery_optimizations_enabled,
            R.string.battery_optimizations_enabled_dialog,
            R.string.os_version_does_not_support_battery_optimizations_show_os_dialog_api,
            R.string.tunnels_reloading,
            R.string.autostart_enabled,
            R.string.notification_channel_name,
            R.string.notification_channel_description,
            R.string.torrent_creation_failed_unknown,
            R.string.torrent_create_source_invalid,
            R.string.log_row_description,
            R.string.torrent_status_downloading,
            R.string.torrent_status_seeding,
            R.string.torrent_verified_all,
            R.string.torrent_not_verified_all,
            R.string.torrent_verification_unknown,
            R.string.torrent_error_random,
            R.string.operation_permission_denied,
            R.string.operation_timed_out,
            R.string.torrent_invalid_tracker,
            R.string.torrent_reannounce,
            R.string.torrent_reannounce_all,
            R.string.torrent_storage_stale,
            R.string.torrent_storage_permission_required,
            R.string.torrent_storage_status_unavailable,
            R.string.torrent_storage_status_private,
            R.string.torrent_storage_status_revoked,
            R.string.torrent_storage_status_read_only,
            R.string.torrent_storage_status_cancelling,
            R.string.torrent_storage_status_broker_unavailable,
            R.string.torrent_storage_status_reconnecting,
            R.string.torrent_storage_status_connected,
            R.string.router_status_firewalled,
            R.string.identity_art_title,
            R.string.identity_icon_title,
            R.string.identity_qr_accessibility,
            R.string.about_security_label,
            R.string.about_security_backup_excluded,
            R.string.about_security_processes_ok,
            R.string.about_security_credentials,
            R.string.mail_reply_all,
            R.string.irc_invited,
            R.string.pref_local_network_title,
            R.string.hosts_scope_all,
            R.string.torrent_jump_page_hint,
    };

    @Test
    public void supportedLocalesUseTheirCatalogsAndOthersFallBack() {
        Context base = ApplicationProvider.getApplicationContext();
        Context englishContext = localized(base, "en");
        String[] english = new String[SAMPLE_STRINGS.length];
        for (int i = 0; i < SAMPLE_STRINGS.length; i++) {
            english[i] = englishContext.getString(SAMPLE_STRINGS[i]);
        }

        for (String tag : new String[] {"es-ES", "ru-RU", "zh-CN"}) {
            Configuration configuration = new Configuration(base.getResources().getConfiguration());
            configuration.setLocale(Locale.forLanguageTag(tag));
            Context localized = base.createConfigurationContext(configuration);
            boolean translated = false;
            for (int i = 0; i < SAMPLE_STRINGS.length; i++) {
                String value = localized.getString(SAMPLE_STRINGS[i]);
                if (!value.equals(english[i])) {
                    translated = true;
                }
            }
            assertTrue("locale " + tag + " did not select a translated catalog", translated);
            assertNotEquals(tag, englishContext.getString(R.string.identity_art_title),
                    localized.getString(R.string.identity_art_title));
            assertNotEquals(tag, englishContext.getString(R.string.identity_icon_title),
                    localized.getString(R.string.identity_icon_title));
            assertNotEquals(tag, englishContext.getString(R.string.identity_qr_accessibility),
                    localized.getString(R.string.identity_qr_accessibility));
            for (int id : new int[] {R.string.torrent_reannounce, R.string.torrent_storage_stale,
                         R.string.torrent_storage_permission_required})
                assertNotEquals(tag, englishContext.getString(id), localized.getString(id));
            assertNotEquals(tag, localized.getString(R.string.torrent_reannounce),
                    localized.getString(R.string.torrent_reannounce_all));
        }
        assertEquals("启动", localized(base, "zh-CN").getString(R.string.action_start));

        // Traditional Chinese is deliberately not shipped: a zh-TW or
        // zh-Hant device must fall back to English rather than show
        // Simplified text as if it were Traditional.
        for (String tag : new String[] {"zh-TW", "zh-Hant", "zh-HK"}) {
            Configuration configuration = new Configuration(base.getResources().getConfiguration());
            configuration.setLocale(Locale.forLanguageTag(tag));
            Context localized = base.createConfigurationContext(configuration);
            for (int i = 0; i < SAMPLE_STRINGS.length; i++) {
                assertEquals("Traditional Chinese locale " + tag + " must fall back to English",
                        english[i], localized.getString(SAMPLE_STRINGS[i]));
            }
        }

        for (String tag : new String[] {"de-DE", "fr-FR", "tr-TR", "ar-EG"}) {
            Configuration configuration = new Configuration(base.getResources().getConfiguration());
            configuration.setLocale(Locale.forLanguageTag(tag));
            Context localized = base.createConfigurationContext(configuration);
            for (int i = 0; i < SAMPLE_STRINGS.length; i++) {
                assertEquals("unsupported locale " + tag + " changed string resource " + i,
                        english[i], localized.getString(SAMPLE_STRINGS[i]));
            }
        }
    }

    @Test
    public void appearanceAndDiagnosticLabelsPreserveTheirStoredValues() {
        Context base = ApplicationProvider.getApplicationContext();
        Context english = localized(base, "en");
        for (String tag : new String[] {"en", "es-ES", "ru-RU", "zh-CN"}) {
            Context context = localized(base, tag);
            var resources = context.getResources();
            var keys = resources.getStringArray(R.array.pref_theme_values);
            assertArrayEquals(new String[] {"system", "light", "dark", "oled"}, keys);
            assertArrayEquals(new String[] {context.getString(R.string.pref_theme_system),
                                      context.getString(R.string.pref_theme_light),
                                      context.getString(R.string.pref_theme_dark),
                                      context.getString(R.string.pref_theme_oled)},
                    resources.getStringArray(R.array.pref_theme_labels));
            for (String key : keys)
                assertEquals(key, UiAppearance.Theme.from(key).key);
            String level = context.getString(R.string.pref_loglevel_debug);
            String label = context.getString(R.string.log_window_level, 5, level, 300);
            assertTrue(label.contains(level) && label.contains("5") && label.contains("300"));
            if (!tag.equals("en"))
                for (int id : new int[] {R.string.pref_theme_oled, R.string.pref_reduce_motion,
                             R.string.pref_reduce_motion_summary, R.string.log_window_level})
                    assertNotEquals(tag, english.getString(id), context.getString(id));
        }
    }

    @Test
    public void russianPluralCategoriesSelectDistinctForms() {
        Context base = ApplicationProvider.getApplicationContext();
        Configuration configuration = new Configuration(base.getResources().getConfiguration());
        configuration.setLocale(Locale.forLanguageTag("ru-RU"));
        Context ru = base.createConfigurationContext(configuration);
        // Compare templates, not formatted counts. Different digits
        // would make even an incorrect one-form catalog pass.
        String one = ru.getResources().getQuantityString(R.plurals.torrent_count, 1);
        String few = ru.getResources().getQuantityString(R.plurals.torrent_count, 2);
        String many = ru.getResources().getQuantityString(R.plurals.torrent_count, 5);
        assertTrue("Russian one/few forms must differ: " + one + " / " + few, !one.equals(few));
        assertTrue("Russian few/many forms must differ: " + few + " / " + many, !few.equals(many));
        assertEquals(one, ru.getResources().getQuantityString(R.plurals.torrent_count, 21));
        assertEquals(few, ru.getResources().getQuantityString(R.plurals.torrent_count, 22));
        assertEquals(many, ru.getResources().getQuantityString(R.plurals.torrent_count, 11));
        // Spanish many and other share the plural template. Older
        // Android releases can select other for both counts.
        Configuration esConfig = new Configuration(base.getResources().getConfiguration());
        esConfig.setLocale(Locale.forLanguageTag("es-ES"));
        Context es = base.createConfigurationContext(esConfig);
        assertEquals(es.getResources().getQuantityString(R.plurals.torrent_count, 2),
                es.getResources().getQuantityString(R.plurals.torrent_count, 1_000_000));
        assertTrue("Spanish plural forms must differ",
                !es.getResources()
                        .getQuantityString(R.plurals.torrent_count, 1)
                        .equals(es.getResources().getQuantityString(R.plurals.torrent_count, 2)));
        Context zh = localized(base, "zh-CN");
        String chinese = zh.getResources().getQuantityString(R.plurals.torrent_count, 1);
        assertEquals(chinese, zh.getResources().getQuantityString(R.plurals.torrent_count, 2));
        assertEquals(chinese, zh.getResources().getQuantityString(R.plurals.torrent_count, 5));
    }

    @Test
    public void presentationVocabularyLocalizesWithoutChangingOpaqueData() {
        Context base = ApplicationProvider.getApplicationContext();
        String opaque = "資料-Русский-español-\uD83D\uDE80";
        for (String tag : new String[] {"en", "es-ES", "ru-RU", "zh-CN"}) {
            Context context = localized(base, tag);
            assertEquals(context.getString(R.string.torrent_status_downloading),
                    UiText.torrentStatus(context, "downloading"));
            assertEquals(context.getString(R.string.torrent_verified_all),
                    UiText.torrentVerification(context, "1"));
            assertEquals(context.getString(R.string.torrent_not_verified_all),
                    UiText.torrentVerification(context, "0"));
            assertEquals(context.getString(R.string.torrent_verification_unknown),
                    UiText.torrentVerification(context, null));
            assertEquals(context.getString(R.string.torrent_verification_unknown),
                    UiText.torrentVerification(context, "seeding"));
            assertEquals(context.getString(R.string.torrent_error_random),
                    UiText.diagnostic(context, "Random source failure"));
            assertEquals(context.getString(R.string.operation_permission_denied),
                    UiText.diagnostic(
                            context, RouterErrorText.describe(new SecurityException(opaque))));
            assertEquals(context.getString(R.string.router_status_firewalled),
                    UiText.routerStatus(context, "Firewalled"));
            assertEquals(opaque, UiText.diagnostic(context, opaque));
            assertEquals(context.getString(R.string.torrent_command_unknown),
                    UiText.diagnostic(context, "command outcome unknown"));
            assertEquals(context.getString(R.string.torrent_removal_unavailable),
                    UiText.diagnostic(context, "removal unavailable"));
            assertEquals(context.getString(R.string.torrent_error_location),
                    UiText.diagnostic(context, "payload storage unavailable"));
            assertEquals(context.getString(R.string.torrent_storage_recheck),
                    UiText.diagnostic(context, "recheck payload storage before resuming"));
            assertEquals(context.getString(R.string.torrent_comments_private),
                    UiText.diagnostic(context, "comments disabled for private torrents"));
            assertEquals(context.getString(R.string.torrent_invalid_comment),
                    UiText.diagnostic(context, "comments disabled, duplicate, invalid or full"));
            assertEquals(context.getString(R.string.torrent_invalid_comment),
                    UiText.diagnostic(context, "comment ID not found"));
            assertEquals("future-state", UiText.torrentStatus(context, "future-state"));
            String formatted = context.getString(R.string.torrent_file_progress, opaque, "999");
            assertTrue(formatted.contains(opaque) && formatted.contains("999"));
            assertEquals(UiFormat.count(context, 12345), UiText.counter(context, "12345"));
            assertEquals(
                    java.text.NumberFormat
                            .getPercentInstance(
                                    context.getResources().getConfiguration().getLocales().get(0))
                            .format(0.42),
                    UiText.percent(context, 42));
        }
    }

    @Test
    public void unsupportedLocalePresentationUsesEnglishResources() {
        Context base = ApplicationProvider.getApplicationContext();
        Context english = localized(base, "en");
        for (String tag : new String[] {"zh-Hant", "zh-TW", "fr-FR", "de-DE"}) {
            Context context = localized(base, tag);
            assertEquals(english.getString(R.string.torrent_status_seeding),
                    UiText.torrentStatus(context, "seeding"));
            assertEquals(english.getString(R.string.operation_cancelled),
                    UiText.diagnostic(context, "Operation cancelled"));
        }
    }

    private static Context localized(Context base, String tag) {
        Configuration configuration = new Configuration(base.getResources().getConfiguration());
        configuration.setLocale(Locale.forLanguageTag(tag));
        return base.createConfigurationContext(configuration);
    }

    @Test
    public void explicitLocaleVariantsHaveCanonicalPreferenceValues() {
        assertEquals("es", UiText.languageChoice(Locale.forLanguageTag("es-MX")));
        assertEquals("ru", UiText.languageChoice(Locale.forLanguageTag("ru-RU")));
        assertEquals("zh-CN", UiText.languageChoice(Locale.forLanguageTag("zh-Hans")));
        assertEquals("zh-CN", UiText.languageChoice(Locale.forLanguageTag("zh-SG")));
        assertEquals("en", UiText.languageChoice(Locale.forLanguageTag("zh-Hant-CN")));
        assertEquals("en", UiText.languageChoice(Locale.forLanguageTag("zh-Latn-CN")));
        assertEquals("en", UiText.languageChoice(Locale.forLanguageTag("zh-TW")));
        assertEquals("en", UiText.languageChoice(Locale.forLanguageTag("de-DE")));
    }
}
