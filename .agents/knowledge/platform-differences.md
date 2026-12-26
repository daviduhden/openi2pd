<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Platform differences

Source constraints to verify in the selected build graph:

- OpenBSD uses libc++, LibreSSL and pre-pledge worker creation. Check
  imsg size and descriptor ownership before applying a Linux IPC change.
- Linux peer credentials at socket creation can differ from credentials
  after dropping privileges. Trace sender identity per channel.
- Windows SDK macros and reserved device basenames affect tests too.
  Keep process attribute storage alive until CreateProcess returns.
- Android Java 25 language support does not supply every JDK API on API 29.
  Compare JNI declarations, emitted headers, native symbols and device
  results separately.
- Check [package coverage](../../docs/packaging/COMPATIBILITY.md) before
  extrapolating from a recipe to a working host installation.
