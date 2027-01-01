---
name: openi2pd-android-material-expressive
description: Use when changing openi2pd Android Material 3 Expressive Views, theme roles, adaptive or monochrome launcher icons, notification or tile icons, shortcuts, About branding, dynamic or OLED color, or store appearance, excluding native JNI and SAF storage mechanics.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd Android Material 3 Expressive

Android uses Java 25 and Material 3 Expressive Views, with no Kotlin/Compose
migration. Theme roles come from the canonical OpenI2Pd palette and assets;
screens, icons, notifications, tiles, shortcuts, appearance settings, About
and store metadata must stay consistent with the design system.

## Activate when

Use this skill for Android Material 3 Expressive theme/role changes, adaptive/
monochrome/themed launcher icons, notification and Quick Settings tile icons,
shortcut icons/labels, toolbar/About branding, dynamic color, OLED black,
high contrast, motion/reduced-motion behavior and Fastlane/store appearance
or screenshot hygiene. Use `openi2pd-android` for service/JNI/SAF/lifecycle and
Java 25 build mechanics, `openi2pd-iconography` for icon geometry and
`openi2pd-design-system` for shared tokens.

Read [`../../../AGENTS.md`](../../../AGENTS.md) and the Android guide
[`../openi2pd-android/SKILL.md`](../openi2pd-android/SKILL.md) first.
Follow
[`AGENTS.md#permanent-autonomous-development-policy`](../../../AGENTS.md#permanent-autonomous-development-policy)
and keep the static-only ban on local Gradle, tests, scripts, validators,
emulators and local compiler `-fsyntax-only` (as well as builds/generators).

## Inspect first

- `android/app/src/main/res/values/colors.xml`,
  `values-night/colors.xml`, `values/themes.xml`, `values-v31/themes.xml`,
  `values/appearance.xml`, `values/motion.xml`, `values/styles.xml`,
  `values/dimens.xml`, `values/strings.xml` and the
  `values-es`/`values-ru`/`values-zh-rCN` catalogs.
- `android/app/src/main/res/drawable/ic_logo*.xml`,
  `ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml`,
  `bg_logo_plate.xml`, `mipmap-anydpi/ic_launcher.xml`,
  `mipmap-anydpi-v33/ic_launcher.xml`, notification/tile resources and
  theme-tinted action drawables (`ic_*.xml`).
- `android/app/src/main/res/xml/shortcuts.xml`,
  `android/app/src/main/AndroidManifest.xml` shortcut metadata and
  `android/app/src/test/java/dev/uhden/i2pd/router/AndroidBrandingResourcesTest.java`.
- `UiAppearance.java`, `SettingsFragment.java`, `UiFactory.java`,
  `MainActivity.java` and About/shortcut resources for appearance and
  shortcut behavior.
- `assets/branding/symbol*.svg`, `assets/branding/icons/app/openi2pd-*.svg`,
  `icons/scalable/*.svg`, `icons/monochrome/*.svg`,
  `assets/branding/colors.md`, `design-tokens.json`.
- `android/fastlane/metadata/android/`, `docs/android-modernization.md`,
  `docs/user-guide/android/recovery.md`, `docs/design/BRAND-GUIDELINES.md`,
  `docs/design/ICONOGRAPHY.md` and `docs/design/DESIGN-SYSTEM.md`.

## Reference sources

- [`references/material-expressive.md`](references/material-expressive.md) —
  Android Material mapping, icon/resources, appearance and store checklist.
- [`../../../docs/design/BRAND-GUIDELINES.md#android-material-3-expressive-rules`](../../../docs/design/BRAND-GUIDELINES.md#android-material-3-expressive-rules)
  — Android brand rules.
- [`../../../docs/design/DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive`](../../../docs/design/DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive)
  — Material role mapping.
- [`../../../docs/android-modernization.md`](../../../docs/android-modernization.md)
  — current Android presentation architecture and pending device checks.

## Reconnaissance

Apply the preflight with several read-only specialists and ask for:

1. Material color attribute/theme role mapping and missing light/dark/OLED/
   high-contrast states;
2. launcher foreground/background/monochrome layers, safe zone, splash,
   notification/tile and shortcut resources;
3. dynamic color and high-contrast precedence, motion/reduced-motion rules;
4. toolbar/About lockup and translated content descriptions/labels;
5. Fastlane title/description and screenshot hygiene;
6. exact strings/resources in all four locales and pending device checks.

Do not let specialists run Gradle, Android tools, emulators, tests, scripts,
validators or compilers `-fsyntax-only`.

## Parallel implementation

- Split theme XML, drawable/icon resources, Java presentation behavior and
  store metadata by disjoint files; coordinate shared `styles.xml` and
  `UiAppearance` ownership with `openi2pd-android`.
- Icon geometry changes go through `openi2pd-iconography`/`openi2pd-branding`
  before Android vector adaptation; keep Android colors/vector fills canonical.
- Do not edit `build.gradle`, JNI, AIDL or SAF broker code in this workstream;
  those belong to `openi2pd-android`.
- Report proposed tracking rows to the coordinator; do not edit shared tracking.

## Conventions

- Map brand roles to Material attributes: `primary`/`on-primary`,
  `primary-container`/`on-primary-container`, `secondary`/on-secondary,
  `tertiary`, `surface`/`background`/`on-surface`/`on-background`,
  `surface-variant`/`on-surface-variant`, `outline`/`outline-variant`,
  `error`/`on-error`, `surface-container-*`, `selected`/`focus`. Do not add
  independent brand hex values in XML or Java. `brand_surface_container*`
  must map to canonical `surface-container*` tokens
  (`brand_surface_container` is `#DCE7EF` light and `#273746` night), not
  substitute background/surface-variant.
- Appearance: support system, light, dark and OLED black using the canonical
  `light`, `dark` and `oled` theme sets; high contrast uses the canonical
  `high-contrast` roles (`ThemeOverlay.OpenI2Pd.HighContrast`) and takes
  precedence over optional dynamic color. Dynamic color preserves the brand
  accent where used and must not weaken contrast; OLED uses pure black
  background/surface/lowest container while keeping raised surfaces, outlines
  and accents distinct. Motion requires animator capability and the app motion
  preference; disable indeterminate/decorative motion when reduced motion
  applies.
- Launcher: adaptive icon foreground/background on the canonical
  `ic-launcher-background` plate with the symbol inside the 72 dp safe zone;
  API 33+ monochrome/themed layer; no legacy PNG mipmap fallback; splash uses
  platform API 31+ attributes. Notification and Quick Settings tile icons use
  the monochrome symbol with transparent padding, never a color launcher
  bitmap. Static shortcuts are registered in `res/xml/shortcuts.xml` via
  `android.app.shortcuts` metadata on `MainActivity`: five entries (`home`,
  `torrents`, `mail`, `irc`, `settings`) with localized short/long labels in
  all four catalogs and existing theme-tinted vector icons
  (`ic_dashboard`, `ic_transfers`, `ic_mail`, `ic_irc`, `ic_settings`). Their
  `OPEN_*` intent actions are consumed once by `MainActivity`, persisted
  across rotation/async setup decisions and routed to Home/Torrents/Mail/IRC/
  Settings when available. There is no home-screen app widget;
  `Widget.OpenI2Pd.*` names are Material component styles. The toolbar uses the theme-tinted monochrome symbol and About uses
  `ic_logo` on `bg_logo_plate` with semantic text roles and preserved
  license/attribution text.
- Accessibility: TalkBack content descriptions all four locales, decorative
  icons marked decorative, 48 dp touch targets, 3:1 non-text/focus contrast,
  font scaling up to 200%, RTL, no status conveyed only by icon color or
  animation.
- Store metadata under `android/fastlane/metadata/android/` keeps the exact
  title `OpenI2Pd`, all four locales, no added download/security claims and no
  private data; screenshots must be sanitized and show current OpenI2Pd
  imagery, not old purple i2pd web-console UI. Translation/store validation
  and editorial review remain pending until manually performed.
- Launcher foreground/background/monochrome, splash, toolbar, notification
  and Quick Settings marks derive from canonical `symbol.svg` (`ic_logo*`,
  `ic_launcher_*`, `bg_logo_plate`). Android action and shortcut drawables are
  Material-style theme-tinted vectors; they are not all generated exports of
  the canonical scalable/monochrome families, and the branding validator
  deliberately skips them from fill checks. Do not claim path parity or add
  hardcoded brand hex.
- No runtime icon fonts, downloaded assets, external fonts or tracking
  images.
- Keep the legal header and existing Java 25/Android conventions from
  `openi2pd-android` and `openi2pd-i18n`.

## Known issues and decisions

- Android application ID remains `dev.uhden.i2pd`; the app-specific data
  directory and log tag keep the frozen `open-i2pd` spelling. Current visible
  product label and localized dialog/notification/About/accessibility text
  use exact `OpenI2Pd`; ASCII/fallback/localized strings never translate or
  recase it. Technical identifiers (application ID, namespace, actions,
  `ThemeOverlay.OpenI2Pd.*`, `Widget.OpenI2Pd.*` and other existing
  `OpenI2Pd` identifiers) remain unchanged; never global-replace lowercase
  `openi2pd`, preserve historical records' original spelling, and keep the
  supplied vector wordmark/logo artwork and `logo-original.png` unchanged
  (SVG accessible titles and terminal live-text marks use `OpenI2Pd`).
- Existing `UiAppearance` reads system/light/dark/OLED choices before
  inflation; high contrast overrides dynamic color; dynamic color retains the
  brand accent; OLED uses the canonical `oled` set with pure-black base
  surfaces; motion checks animator scale and the app preference. Preserve
  these behaviors and their tests; device verification remains pending.
- Existing launcher resources include adaptive and API 33 monochrome layers
  without legacy PNG mipmaps; minSdk is 29. Keep new resource qualifiers and
  `values-*` catalogs aligned with all four locales. Android surface-container
  resources were corrected to the canonical `surface-container` values
  (`#DCE7EF` light and `#273746` night); preserve them.
- Static shortcut resources and labels are covered by the prepared
  `AndroidBrandingResourcesTest` source contract. `MainActivity` consumes the
  `OPEN_*` actions safely with rotation/setup handling; device/launcher
  verification remains pending. No app widget exists.
- Fastlane metadata is fixture/editorial work; do not claim store publication
  or visual acceptance from static inspection. The I18N and Android skills own
  translation parity and service/lifecycle contracts.
- Material icon fonts and separate color palettes are not part of the
  project; do not add them for convenience.

## Do not

- Do not migrate to Kotlin/Compose, add a bundled JDK/font/icon pack or
  introduce a runtime asset download.
- Do not hardcode non-palette brand colors, alter the core symbol geometry,
  move the app icon outside the adaptive safe zone or use a color image for a
  status-bar/tile glyph.
- Do not replace/remove the frozen application ID, data directory, log tag or
  unrelated service/JNI/SAF behavior in a visual change.
- Do not include real identities, keys, paths, credentials or personal data in
  screenshots, store metadata or docs.
- Do not run Gradle, Android tools, emulators, tests, scripts, validators or
  `-fsyntax-only` locally; no Git writes/commits/push.

## Prepare for CI

- Prepare manual-CI Android JVM/Lint and device lanes plus the branding,
  locale and docs checks without running them locally.
- Inspect XML/vector syntax, palette values, resource references/qualifiers,
  all four locale catalogs, Fastlane metadata, static shortcut metadata and
  icon/source mapping statically.
- Record launcher/themed icon, notification/tile, static shortcut labels/
  icons and implemented routing, themes (system/light/dark/OLED/high
  contrast/dynamic), surface-container surfaces, large text/RTL/TalkBack,
  reduced motion and screenshot/store checks as pending device/manual
  validation. Do not claim visual or device validation.

## Tracking

Use the `ANDROID`/`BRAND`/`DOCS` ownership areas and report proposed rows to
the coordinator; do not edit tracking files directly. Separate source review
from Android CI/device/store validation.

## References

- [Android Material Expressive checklist](references/material-expressive.md)
- [Android skill](../openi2pd-android/SKILL.md)
- [Brand guidelines](../../../docs/design/BRAND-GUIDELINES.md)
- [Android modernization](../../../docs/android-modernization.md)
- [Global policy](../../../AGENTS.md)
