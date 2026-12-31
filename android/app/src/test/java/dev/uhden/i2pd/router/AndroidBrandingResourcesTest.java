/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: AndroidBrandingResourcesTest.
 *
 * Pure-JVM source contract for canonical brand color roles and static
 * launcher shortcut resources.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import javax.xml.parsers.DocumentBuilderFactory;
import org.junit.Test;
import org.w3c.dom.Document;
import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.w3c.dom.NodeList;

public final class AndroidBrandingResourcesTest {
    private static final String ANDROID_NS = "http://schemas.android.com/apk/res/android";
    private static final String[] SHORTCUTS = {
            "home", "torrents", "mail", "irc", "settings"};
    private static final Map<String, String> SHORTCUT_ICONS = Map.of(
            "home", "@drawable/ic_dashboard",
            "torrents", "@drawable/ic_transfers",
            "mail", "@drawable/ic_mail",
            "irc", "@drawable/ic_irc",
            "settings", "@drawable/ic_settings");
    private static final Map<String, String> SHORTCUT_ACTIONS = Map.of(
            "home", "org.openi2pd.router.action.OPEN_HOME",
            "torrents", "org.openi2pd.router.action.OPEN_TORRENTS",
            "mail", "org.openi2pd.router.action.OPEN_MAIL",
            "irc", "org.openi2pd.router.action.OPEN_IRC",
            "settings", "org.openi2pd.router.action.OPEN_SETTINGS");

    @Test
    public void lightAndDarkColorsMatchCanonicalBrandTokens() throws Exception {
        Map<String, String> light = colors(main().resolve("res/values/colors.xml"));
        Map<String, String> night = colors(main().resolve("res/values-night/colors.xml"));
        assertEquals(expectedColors(false), light);
        assertEquals(expectedColors(true), night);
        assertEquals("#DCE7EF", light.get("brand_surface_container"));
        assertEquals("#273746", night.get("brand_surface_container"));
    }

    @Test
    public void manifestRegistersStaticShortcutsForTheLauncherActivity() throws Exception {
        Document manifest = parse(main().resolve("AndroidManifest.xml"));
        Element application = firstChild(manifest.getDocumentElement(), "application");
        assertNotNull("missing application element", application);
        Element activity = null;
        for (Element candidate : children(application, "activity")) {
            if (".MainActivity".equals(attr(candidate, "name"))) {
                activity = candidate;
                break;
            }
        }
        assertNotNull("missing MainActivity declaration", activity);
        boolean launcher = false;
        for (Element filter : children(activity, "intent-filter")) {
            boolean main = false;
            boolean category = false;
            for (Element action : children(filter, "action")) {
                main |= "android.intent.action.MAIN".equals(attr(action, "name"));
            }
            for (Element item : children(filter, "category")) {
                category |= "android.intent.category.LAUNCHER".equals(attr(item, "name"));
            }
            launcher |= main && category;
        }
        assertTrue("MainActivity must stay the launcher activity", launcher);
        Element shortcuts = null;
        for (Element item : children(activity, "meta-data")) {
            if ("android.app.shortcuts".equals(attr(item, "name"))) {
                shortcuts = item;
                break;
            }
        }
        assertNotNull("MainActivity lacks the shortcuts metadata", shortcuts);
        assertEquals("@xml/shortcuts", attr(shortcuts, "resource"));
        assertTrue(Files.isRegularFile(main().resolve("res/xml/shortcuts.xml")));
    }

    @Test
    public void shortcutsReferenceCanonicalIconsTargetsAndLocalizedLabels() throws Exception {
        Document document = parse(main().resolve("res/xml/shortcuts.xml"));
        assertEquals("shortcuts", document.getDocumentElement().getTagName());
        Map<String, Element> shortcuts = new LinkedHashMap<>();
        for (Element shortcut : children(document.getDocumentElement(), "shortcut")) {
            String id = attr(shortcut, "shortcutId");
            assertNotNull("shortcut without an id", id);
            assertTrue("duplicate shortcut id " + id, shortcuts.put(id, shortcut) == null);
        }
        assertEquals(Arrays.asList(SHORTCUTS), new ArrayList<>(shortcuts.keySet()));

        Map<String, Map<String, String>> catalogs = catalogs();
        for (String id : SHORTCUTS) {
            Element shortcut = shortcuts.get(id);
            assertNotNull("missing shortcut " + id, shortcut);
            assertEquals("true", attr(shortcut, "enabled"));
            String icon = attr(shortcut, "icon");
            assertEquals(SHORTCUT_ICONS.get(id), icon);
            String iconName = icon.substring("@drawable/".length());
            assertTrue("missing shortcut icon " + icon,
                    Files.isRegularFile(main().resolve("res/drawable/" + iconName + ".xml")));
            String shortKey = "shortcut_" + id + "_short";
            String longKey = "shortcut_" + id + "_long";
            assertEquals("@string/" + shortKey, attr(shortcut, "shortcutShortLabel"));
            assertEquals("@string/" + longKey, attr(shortcut, "shortcutLongLabel"));
            for (Map.Entry<String, Map<String, String>> catalog : catalogs.entrySet()) {
                String shortLabel = catalog.getValue().get(shortKey);
                String longLabel = catalog.getValue().get(longKey);
                assertTrue(catalog.getKey() + " lacks " + shortKey,
                        shortLabel != null && !shortLabel.isEmpty());
                assertTrue(catalog.getKey() + " lacks " + longKey,
                        longLabel != null && !longLabel.isEmpty());
                if (!catalog.getKey().equals("en")) {
                    assertNotEquals(catalog.getKey() + " long label is not translated",
                            catalogs.get("en").get(longKey), longLabel);
                }
            }
            List<Element> intents = children(shortcut, "intent");
            assertEquals("shortcut " + id + " needs one intent", 1, intents.size());
            Element intent = intents.get(0);
            assertEquals(SHORTCUT_ACTIONS.get(id), attr(intent, "action"));
            assertEquals("dev.uhden.i2pd", attr(intent, "targetPackage"));
            assertEquals("dev.uhden.i2pd.router.MainActivity", attr(intent, "targetClass"));
        }
    }

    @Test
    public void shortcutLabelsExistInEverySupportedLocaleCatalog() throws Exception {
        Map<String, Map<String, String>> catalogs = catalogs();
        assertEquals(List.of("en", "es", "ru", "zh-CN"), new ArrayList<>(catalogs.keySet()));
        for (String id : SHORTCUTS) {
            for (String suffix : new String[] {"_short", "_long"}) {
                String key = "shortcut_" + id + suffix;
                for (String locale : catalogs.keySet()) {
                    String value = catalogs.get(locale).get(key);
                    assertNotNull(locale + " missing " + key, value);
                    assertFalse(locale + " has empty " + key, value.trim().isEmpty());
                }
            }
        }
    }

    @Test
    public void mainActivityConsumesShortcutActionsOnceAndRoutesSafely() throws Exception {
        String source =
                Files.readString(main().resolve("java/dev/uhden/i2pd/router/MainActivity.java"));
        for (String action : SHORTCUT_ACTIONS.values()) {
            assertTrue("MainActivity lacks shortcut action " + action,
                    source.contains("\"" + action + "\""));
        }
        // Persist the handled marker and pending action only until they
        // can commit, so recreation never replays a launcher shortcut.
        assertTrue(source.contains("STATE_SHORTCUT_HANDLED"));
        assertTrue(source.contains("STATE_PENDING_SHORTCUT"));
        assertTrue(source.contains(
                "savedInstanceState.getBoolean(STATE_SHORTCUT_HANDLED, true)"));
        assertTrue(source.contains(
                "outState.putBoolean(STATE_SHORTCUT_HANDLED, shortcutActionHandled)"));
        assertTrue(source.contains(
                "outState.putString(STATE_PENDING_SHORTCUT, pendingShortcutAction)"));
        assertTrue(source.contains("if (!shortcutActionHandled)"));
        assertTrue(source.contains("consumeShortcutAction(getIntent())"));
        assertTrue(source.contains("String shortcut = takeShortcutAction(intent)"));
        assertTrue(source.contains("intent.setAction(null)"));
        // Setup and unavailable optional destinations keep the existing
        // safe screen instead of navigating through the wizard.
        assertTrue(source.contains(
                "setupMode || setupDecisionPending || setupDecisionDeferred"));
        assertTrue(source.contains("if (BuildConfig.WITH_MAIL)"));
        assertTrue(source.contains("if (BuildConfig.WITH_IRC)"));
        assertTrue(source.contains("case ACTION_OPEN_HOME -> showDestination(R.id.nav_home)"));
        assertTrue(source.contains("case ACTION_OPEN_TORRENTS -> openTransfers()"));
        assertTrue(source.contains("openDetail(Tool.MAIL)"));
        assertTrue(source.contains("openDetail(Tool.IRC)"));
        assertTrue(source.contains("openDetail(Tool.SETTINGS)"));
        assertTrue(source.contains("applyPendingShortcut();"));
    }

    private static Map<String, Map<String, String>> catalogs() throws Exception {
        Map<String, Map<String, String>> catalogs = new LinkedHashMap<>();
        catalogs.put("en", strings(main().resolve("res/values/strings.xml")));
        catalogs.put("es", strings(main().resolve("res/values-es/strings.xml")));
        catalogs.put("ru", strings(main().resolve("res/values-ru/strings.xml")));
        catalogs.put("zh-CN", strings(main().resolve("res/values-zh-rCN/strings.xml")));
        return catalogs;
    }

    private static Map<String, String> expectedColors(boolean dark) {
        Map<String, String> expected = new LinkedHashMap<>();
        expected.put("brand_primary", dark ? "#59D8D4" : "#007C7A");
        expected.put("brand_inverse_primary", dark ? "#007C7A" : "#59D8D4");
        expected.put("brand_on_primary", dark ? "#003735" : "#FFFFFF");
        expected.put("brand_primary_container", dark ? "#00504E" : "#C8F5F2");
        expected.put("brand_on_primary_container", dark ? "#C8F5F2" : "#003735");
        expected.put("brand_secondary", dark ? "#7CC7FF" : "#0067B1");
        expected.put("brand_on_secondary", dark ? "#002F4F" : "#FFFFFF");
        expected.put("brand_secondary_container", dark ? "#004A73" : "#D3E9FF");
        expected.put("brand_on_secondary_container", dark ? "#D3E9FF" : "#002F4F");
        expected.put("brand_tertiary", dark ? "#B7C7D6" : "#162737");
        expected.put("brand_on_tertiary", dark ? "#1B2B3A" : "#FFFFFF");
        expected.put("brand_tertiary_container", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_on_tertiary_container", dark ? "#DCE7EF" : "#162737");
        expected.put("brand_background", dark ? "#0B141C" : "#F7FAFC");
        expected.put("brand_on_background", dark ? "#E4EDF4" : "#162737");
        expected.put("brand_surface", dark ? "#101C26" : "#FFFFFF");
        expected.put("brand_on_surface", dark ? "#E4EDF4" : "#162737");
        expected.put("brand_surface_variant", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_on_surface_variant", dark ? "#C3D1DC" : "#3F5263");
        expected.put("brand_surface_dim", dark ? "#0B141C" : "#DCE7EF");
        expected.put("brand_surface_bright", dark ? "#273746" : "#FFFFFF");
        expected.put("brand_outline", dark ? "#91A2B1" : "#5C6E7E");
        expected.put("brand_outline_variant", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_surface_container_lowest", dark ? "#0B141C" : "#FFFFFF");
        expected.put("brand_surface_container_low", dark ? "#101C26" : "#FFFFFF");
        expected.put("brand_surface_container", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_surface_container_high", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_surface_container_highest", dark ? "#273746" : "#DCE7EF");
        expected.put("brand_fixed_primary", "#C8F5F2");
        expected.put("brand_fixed_primary_dim", "#C8F5F2");
        expected.put("brand_on_fixed_primary", "#003735");
        expected.put("brand_on_fixed_primary_variant", "#003735");
        expected.put("brand_fixed_secondary", "#D3E9FF");
        expected.put("brand_fixed_secondary_dim", "#D3E9FF");
        expected.put("brand_on_fixed_secondary", "#002F4F");
        expected.put("brand_on_fixed_secondary_variant", "#002F4F");
        expected.put("brand_fixed_tertiary", "#DCE7EF");
        expected.put("brand_fixed_tertiary_dim", "#DCE7EF");
        expected.put("brand_on_fixed_tertiary", "#162737");
        expected.put("brand_on_fixed_tertiary_variant", "#162737");
        expected.put("brand_selected", dark ? "#123B3A" : "#D6F4F1");
        expected.put("brand_focus", dark ? "#7CC7FF" : "#0067B1");
        expected.put("brand_disabled", dark ? "#4A5A69" : "#A7B5C0");
        expected.put("brand_error", dark ? "#FFB4AB" : "#B3261E");
        expected.put("brand_on_error", dark ? "#690005" : "#FFFFFF");
        expected.put("brand_error_container", dark ? "#93000A" : "#FFDAD6");
        expected.put("brand_on_error_container", dark ? "#FFDAD6" : "#410002");
        expected.put("brand_warning", dark ? "#FFD48A" : "#8A5A00");
        expected.put("brand_success", dark ? "#7ADFA0" : "#1E6B45");
        expected.put("chart_download", dark ? "#59D8D4" : "#007C7A");
        expected.put("chart_upload", dark ? "#7CC7FF" : "#0067B1");
        expected.put("chart_grid", dark ? "#273746" : "#DCE7EF");
        expected.put("ic_launcher_background", "#FFFFFF");
        return expected;
    }

    private static Map<String, String> colors(Path path) throws Exception {
        Map<String, String> colors = new LinkedHashMap<>();
        for (Element color : children(parse(path).getDocumentElement(), "color")) {
            String name = plainAttr(color, "name");
            String value = color.getTextContent().trim().toUpperCase(Locale.ROOT);
            assertTrue("duplicate color " + name, colors.put(name, value) == null);
        }
        return colors;
    }

    private static Map<String, String> strings(Path path) throws Exception {
        Map<String, String> strings = new LinkedHashMap<>();
        for (Element string : children(parse(path).getDocumentElement(), "string")) {
            String name = plainAttr(string, "name");
            assertTrue("duplicate string " + name, strings.put(name, string.getTextContent()) == null);
        }
        return strings;
    }

    private static Document parse(Path path) throws Exception {
        DocumentBuilderFactory factory = DocumentBuilderFactory.newInstance();
        factory.setNamespaceAware(true);
        factory.setFeature("http://apache.org/xml/features/disallow-doctype-decl", true);
        try (InputStream input = Files.newInputStream(path)) {
            return factory.newDocumentBuilder().parse(input);
        }
    }

    private static List<Element> children(Element parent, String tag) {
        List<Element> out = new ArrayList<>();
        NodeList nodes = parent.getChildNodes();
        for (int i = 0; i < nodes.getLength(); i++) {
            Node node = nodes.item(i);
            if (node instanceof Element element && tag.equals(element.getTagName())) {
                out.add(element);
            }
        }
        return out;
    }

    private static Element firstChild(Element parent, String tag) {
        List<Element> matches = children(parent, tag);
        return matches.isEmpty() ? null : matches.get(0);
    }

    private static String attr(Element element, String name) {
        return element.getAttributeNS(ANDROID_NS, name);
    }

    private static String plainAttr(Element element, String name) {
        return element.getAttribute(name);
    }

    private static Path main() {
        for (String candidate : new String[] {"src/main", "android/app/src/main"}) {
            Path path = Path.of(candidate);
            if (Files.isDirectory(path.resolve("res"))) {
                return path;
            }
        }
        throw new AssertionError("Missing Android app main sources");
    }
}
