/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: AndroidSecurityStatus.
 *
 * Read-only inspection of the installed manifest, platform network
 * policy and capture preference for the About security card.
 */
package dev.uhden.i2pd.router;

import android.content.ComponentName;
import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PermissionInfo;
import android.content.pm.ProviderInfo;
import android.content.pm.ServiceInfo;
import android.content.res.XmlResourceParser;
import android.security.NetworkSecurityPolicy;

import java.util.HashSet;
import java.util.Objects;
import java.util.Set;

import org.xmlpull.v1.XmlPullParser;

import dev.uhden.i2pd.router.receivers.BootUpReceiver;

/**
 * Collects the effective Android security controls without native code,
 * service binding or user data.
 *
 * <p>This inspection is read-only and runs on the UI thread while the
 * About view is bound. Any package or network-policy query failure
 * degrades to a warning line instead of throwing or exposing diagnostic
 * details. The returned text contains only localized labels and safe
 * aggregate states.</p>
 */
final class AndroidSecurityStatus {
    private static final String TILE_PERMISSION =
            "android.permission.BIND_QUICK_SETTINGS_TILE";
    private static final int COMPONENT_FLAGS = PackageManager.GET_ACTIVITIES
            | PackageManager.GET_SERVICES | PackageManager.GET_RECEIVERS
            | PackageManager.GET_PROVIDERS;

    private AndroidSecurityStatus() {
        // Static inspection helpers.
    }

    private static final String[] REQUIRED_BACKUP_DOMAINS = {
            "root", "file", "database", "sharedpref", "external",
            "device_root", "device_file", "device_database", "device_sharedpref"};

    /** Read one immutable snapshot from the installed package. */
    static SecurityStatus.Snapshot read(Context context) {
        Objects.requireNonNull(context, "context");
        Context app = context.getApplicationContext();
        if (app == null)
            app = context;
        try {
            PackageManager manager = app.getPackageManager();
            String packageName = app.getPackageName();
            ApplicationInfo application = null;
            try {
                application = app.getApplicationInfo();
            } catch (RuntimeException unavailable) {
                application = null;
            }
            boolean debuggable = application == null
                    || (application.flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
            boolean backupExcluded = false;
            if (application != null
                    && (application.flags & ApplicationInfo.FLAG_ALLOW_BACKUP) == 0
                    && backupRulesExcludeAll(app)) {
                backupExcluded = true;
            }
            boolean cleartextBlocked = false;
            try {
                cleartextBlocked =
                        !NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted()
                                && networkConfigDeniesCleartext(app);
            } catch (RuntimeException unavailable) {
                cleartextBlocked = false;
            }
            boolean captureProtected = false;
            try {
                captureProtected = UiAppearance.protectedScreen(app);
            } catch (RuntimeException unavailable) {
                captureProtected = false;
            }
            return new SecurityStatus.Snapshot(debuggable, backupExcluded, cleartextBlocked,
                    exportedMinimal(manager, app, packageName),
                    processIsolationVerified(manager, app, packageName), BuildConfig.WITH_IRC,
                    captureProtected);
        } catch (RuntimeException unavailable) {
            return new SecurityStatus.Snapshot(true, false, false, false, false,
                    BuildConfig.WITH_IRC, false);
        }
    }

    /** Require both Android 12+ cloud and device-transfer sections to exclude all roots. */
    private static boolean backupRulesExcludeAll(Context app) {
        XmlResourceParser parser = null;
        try {
            parser = app.getResources().getXml(R.xml.data_extraction_rules);
            Set<String> cloud = new HashSet<>();
            Set<String> device = new HashSet<>();
            String section = null;
            int event = parser.getEventType();
            while (event != XmlPullParser.END_DOCUMENT) {
                if (event == XmlPullParser.START_TAG) {
                    final String name = parser.getName();
                    if ("cloud-backup".equals(name)) {
                        section = "cloud";
                    } else if ("device-transfer".equals(name)) {
                        section = "device";
                    } else if ("exclude".equals(name) && section != null
                            && ".".equals(parser.getAttributeValue(null, "path"))) {
                        final String domain = parser.getAttributeValue(null, "domain");
                        if (domain != null) {
                            if ("cloud".equals(section))
                                cloud.add(domain);
                            else
                                device.add(domain);
                        }
                    }
                } else if (event == XmlPullParser.END_TAG) {
                    final String name = parser.getName();
                    if ("cloud-backup".equals(name) && "cloud".equals(section))
                        section = null;
                    else if ("device-transfer".equals(name) && "device".equals(section))
                        section = null;
                }
                event = parser.next();
            }
            for (String domain : REQUIRED_BACKUP_DOMAINS) {
                if (!cloud.contains(domain) || !device.contains(domain))
                    return false;
            }
            return true;
        } catch (Exception unavailable) {
            return false;
        } finally {
            if (parser != null)
                parser.close();
        }
    }

    /** Reject any per-domain cleartext exception and require a denying base config. */
    private static boolean networkConfigDeniesCleartext(Context app) {
        XmlResourceParser parser = null;
        try {
            parser = app.getResources().getXml(R.xml.network_security_config);
            boolean baseDenies = false;
            boolean inBase = false;
            int event = parser.getEventType();
            while (event != XmlPullParser.END_DOCUMENT) {
                if (event == XmlPullParser.START_TAG) {
                    String name = parser.getName();
                    if ("base-config".equals(name))
                        inBase = true;
                    String value = parser.getAttributeValue(null, "cleartextTrafficPermitted");
                    if (value == null)
                        value = parser.getAttributeValue(
                                "http://schemas.android.com/apk/res/android",
                                "cleartextTrafficPermitted");
                    if ("true".equalsIgnoreCase(value))
                        return false;
                    if (inBase && "base-config".equals(name))
                        baseDenies = "false".equalsIgnoreCase(value);
                } else if (event == XmlPullParser.END_TAG
                        && "base-config".equals(parser.getName())) {
                    inBase = false;
                }
                event = parser.next();
            }
            return baseDenies;
        } catch (Exception unavailable) {
            return false;
        } finally {
            if (parser != null)
                parser.close();
        }
    }

    /** Render the complete read-only status card text. */
    static String render(Context context) {
        Objects.requireNonNull(context, "context");
        int[] lines = SecurityStatus.evaluate(read(context)).resourceIds();
        StringBuilder output = new StringBuilder();
        for (int line : lines) {
            if (output.length() > 0)
                output.append('\n');
            output.append(context.getString(line));
        }
        return output.toString();
    }

    private static boolean exportedMinimal(
            PackageManager manager, Context context, String packageName) {
        try {
            ActivityInfo launcher =
                    manager.getActivityInfo(new ComponentName(context, MainActivity.class), 0);
            ServiceInfo tile = manager.getServiceInfo(
                    new ComponentName(context, I2PdQSTileService.class), 0);
            if (!launcher.exported || !tile.exported
                    || !TILE_PERMISSION.equals(tile.permission))
                return false;
            if (serviceExported(manager, context, RouterService.class)
                    || serviceExported(manager, context, TorrentSafStorageService.class)
                    || serviceExported(manager, context, Su3VerifierService.class)
                    || serviceExported(manager, context, IrcSessionService.class)
                    || receiverExported(manager, context))
                return false;
            PackageInfo info = manager.getPackageInfo(packageName, COMPONENT_FLAGS);
            boolean launcherSeen = false;
            boolean tileSeen = false;
            if (info.activities != null) {
                for (ActivityInfo activity : info.activities) {
                    if (!activity.exported)
                        continue;
                    if (MainActivity.class.getName().equals(activity.name)
                            && activity.permission == null) {
                        launcherSeen = true;
                    } else if (!strongPermission(manager, activity.permission)) {
                        return false;
                    }
                }
            }
            if (info.services != null) {
                for (ServiceInfo service : info.services) {
                    if (!service.exported)
                        continue;
                    if (I2PdQSTileService.class.getName().equals(service.name)) {
                        if (!TILE_PERMISSION.equals(service.permission))
                            return false;
                        tileSeen = true;
                    } else if (!strongPermission(manager, service.permission)) {
                        return false;
                    }
                }
            }
            if (info.receivers != null) {
                for (ActivityInfo receiver : info.receivers)
                    if (receiver.exported && !strongPermission(manager, receiver.permission))
                        return false;
            }
            if (info.providers != null) {
                for (ProviderInfo provider : info.providers)
                    if (provider.exported
                            && (!strongPermission(manager, provider.readPermission)
                                    || !strongPermission(manager, provider.writePermission)))
                        return false;
            }
            return launcherSeen && tileSeen;
        } catch (PackageManager.NameNotFoundException | RuntimeException unavailable) {
            return false;
        }
    }

    private static boolean serviceExported(
            PackageManager manager, Context context, Class<?> type) {
        try {
            return manager
                    .getServiceInfo(new ComponentName(context, type),
                            PackageManager.MATCH_DISABLED_COMPONENTS)
                    .exported;
        } catch (PackageManager.NameNotFoundException absent) {
            // An absent variant component (for example IRC compiled out of
            // the manifest) cannot be exported. Query failures still fail
            // the enclosing check through its RuntimeException handler.
            return false;
        }
    }

    private static boolean receiverExported(PackageManager manager, Context context) {
        try {
            return manager
                    .getReceiverInfo(new ComponentName(context, BootUpReceiver.class), 0)
                    .exported;
        } catch (PackageManager.NameNotFoundException absent) {
            return false;
        }
    }

    private static boolean strongPermission(PackageManager manager, String permission) {
        if (permission == null || permission.isEmpty())
            return false;
        try {
            PermissionInfo info = manager.getPermissionInfo(permission, 0);
            final int base = info.protectionLevel & PermissionInfo.PROTECTION_MASK_BASE;
            // PROTECTION_FLAG_PRIVILEGED only lets privileged apps hold the
            // permission; it never upgrades a normal/dangerous base level.
            return base == PermissionInfo.PROTECTION_SIGNATURE
                    || base == PermissionInfo.PROTECTION_SIGNATURE_OR_SYSTEM;
        } catch (PackageManager.NameNotFoundException | RuntimeException unavailable) {
            return false;
        }
    }

    private static boolean processIsolationVerified(
            PackageManager manager, Context context, String packageName) {
        try {
            ServiceInfo router = manager.getServiceInfo(
                    new ComponentName(context, RouterService.class), 0);
            ServiceInfo broker = manager.getServiceInfo(
                    new ComponentName(context, TorrentSafStorageService.class), 0);
            ServiceInfo verifier = manager.getServiceInfo(
                    new ComponentName(context, Su3VerifierService.class), 0);
            ServiceInfo irc = manager.getServiceInfo(
                    new ComponentName(context, IrcSessionService.class),
                    PackageManager.MATCH_DISABLED_COMPONENTS);
            return router.enabled && !isolated(router)
                    && !stopWithTask(router)
                    && (packageName + ":router").equals(router.processName)
                    && broker.enabled && !isolated(broker)
                    && !stopWithTask(broker)
                    && (packageName + ":torrent_storage").equals(broker.processName)
                    && verifier.enabled && isolated(verifier) && !verifier.exported
                    && (packageName + ":su3_verifier").equals(verifier.processName)
                    && irc.enabled == BuildConfig.WITH_IRC && isolated(irc) && !irc.exported
                    && (packageName + ":irc_session").equals(irc.processName);
        } catch (PackageManager.NameNotFoundException | RuntimeException unavailable) {
            return false;
        }
    }

    private static boolean isolated(ServiceInfo service) {
        return (service.flags & ServiceInfo.FLAG_ISOLATED_PROCESS) != 0;
    }

    private static boolean stopWithTask(ServiceInfo service) {
        return (service.flags & ServiceInfo.FLAG_STOP_WITH_TASK) != 0;
    }
}
