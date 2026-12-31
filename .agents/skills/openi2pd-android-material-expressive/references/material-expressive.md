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
| Colors/themes | `res/values/colors.xml`, `values-night/colors.xml`, `values/styles.xml` | Canonical palette roles only; Material attributes map to semantic roles |
| Launcher | `mipmap-anydpi/ic_launcher.xml`, `mipmap-anydpi-v33/ic_launcher.xml`, `drawable/ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml`, `bg_logo_plate.xml` | Adaptive foreground/background, API 33+ monochrome, canonical plate, no legacy PNG fallback |
| In-app marks | `drawable/ic_logo*.xml` | Light/dark-aware symbol or lockup; toolbar/About use correct contrast |
| Notification/tile | monochrome symbol derivative | Single tintable silhouette, transparent padding; not a color bitmap |
| Shortcuts | shortcut resources/labels | Distinct scalable/monochrome icons, localized labels all four locales |
| Store metadata | `android/fastlane/metadata/android/{en-US,es-ES,ru-RU,zh-CN}/` | `openi2pd` title unchanged, factual descriptions, sanitized current screenshots |

## Appearance contract

- System/light/dark/OLED black choices; OLED raises surfaces above pure black.
- High contrast strengthens text/controls/outlines and overrides optional
  dynamic color.
- Dynamic color is optional, retains brand accent identity and must not weaken
  text/control/focus/icon contrast.
- Reduced motion disables optional animation and indeterminate indicators;
  animator capability is required before motion.
- All four locales; font scaling to 200%; RTL; 48 dp targets; 3:1 non-text and
  focus contrast; localized content descriptions; no color-only state.

## Manual checks pending

- Launcher adaptive/monochrome/themed icons and splash on API 29/31/33+.
- Notification and Quick Settings tile silhouettes on light/dark taskbars.
- Shortcut icons/labels, toolbar/About lockup, system/light/dark/OLED/high
  contrast/dynamic themes, large text, RTL, TalkBack and reduced motion.
- Store metadata/screenshots editorial and publication acceptance; no private
  identities, keys, tokens, paths or old purple i2pd web-console imagery.
