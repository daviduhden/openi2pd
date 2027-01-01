<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd Android Material 3 Expressive checklist.
-->
# Android Material 3 Expressive checklist

Use with `SKILL.md`. The design-system and brand guideline pages are the
normative visual references; `openi2pd-android` owns lifecycle/JNI/SAF.

## Resource map

| Area | Paths | Rule |
|---|---|---|
| Colors/themes | `res/values/colors.xml`, `values-night/colors.xml`, `values/themes.xml`, `values-v31/themes.xml`, `values/appearance.xml`, `values/motion.xml`, `values/styles.xml` | Canonical palette roles only; `brand_surface_container` maps to canonical `surface-container` (`#DCE7EF` light, `#273746` night); overlays implement `high-contrast`, `oled`, brand accent and reduced motion |
| Launcher | `mipmap-anydpi/ic_launcher.xml`, `mipmap-anydpi-v33/ic_launcher.xml`, `drawable/ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml`, `bg_logo_plate.xml` | Adaptive foreground/background on canonical `ic-launcher-background` plate, API 33+ monochrome, no legacy PNG fallback; foreground/monochrome derive from `symbol.svg` |
| In-app marks | `drawable/ic_logo*.xml`, `bg_logo_plate.xml` | Derived from `symbol.svg`; toolbar/notification/tile use theme-tinted monochrome silhouette; About uses `ic_logo` on `bg_logo_plate` with semantic text roles |
| Action drawables | `res/drawable/ic_*.xml` | Android Material-style theme-tinted vectors; not all generated from canonical scalable/monochrome families; no hardcoded brand hex |
| Notification/tile | `ic_logo_monochrome.xml` / monochrome symbol derivative | Single tintable silhouette, transparent padding; not a color bitmap |
| Static shortcuts | `res/xml/shortcuts.xml`, `android.app.shortcuts` metadata, `values*/strings.xml` labels | Five entries (`home`, `torrents`, `mail`, `irc`, `settings`); localized short/long labels all four locales; reuse existing tinted drawables (`ic_dashboard`, `ic_transfers`, `ic_mail`, `ic_irc`, `ic_settings`); `MainActivity` consumes/routes `OPEN_*` actions once with rotation/setup handling |
| App widget | none | No home-screen app widget exists; `Widget.OpenI2Pd.*` names are Material component styles, not app widgets |
| Store metadata | `android/fastlane/metadata/android/{en-US,es-ES,ru-RU,zh-CN}/` | exact `OpenI2Pd` title unchanged, factual descriptions, sanitized current OpenI2Pd screenshots |

## Appearance contract

- System/light/dark/OLED black choices map to canonical theme sets; OLED uses
  pure-black background/surface/lowest container while raised containers,
  outlines and accents remain distinct.
- High contrast uses canonical `high-contrast` roles and overrides optional
  dynamic color.
- Dynamic color is optional, retains brand accent identity and must not weaken
  text/control/focus/icon contrast.
- Reduced motion disables optional animation and indeterminate indicators;
  animator capability is required before motion.
- All four locales; font scaling to 200%; RTL; 48 dp targets; 3:1 non-text and
  focus contrast; localized content descriptions; no color-only state.
- App icons in `assets/branding/icons/app/` use the 64×64 navy plate, canonical
  symbol geometry and additive badge; Windows per-app ICO generation and
  Android action-drawable canonical parity are not claimed or validated.

## Manual checks pending

- Launcher adaptive/monochrome/themed icons and splash on API 29/31/33+.
- Notification and Quick Settings tile silhouettes on light/dark taskbars.
- Static shortcut icons/labels and `OPEN_*` destination routing on launchers
  (including rotation/setup paths).
- Toolbar monochrome mark and About `ic_logo`/plate identity,
  system/light/dark/OLED/high contrast/dynamic themes, surface-container
  surfaces, large text, RTL, TalkBack and reduced motion.
- Store metadata/screenshots editorial and publication acceptance; no private
  identities, keys, tokens, paths or old purple i2pd web-console imagery.
- Prepared `AndroidBrandingResourcesTest` is a source contract only; visual,
  device, Lint and JVM runs remain manual CI/device work.
