<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Development references before the editorial split

The links below point to immutable snapshots in the development repository.
Use them to recover the wording of a historical check, migration or failure.
For current instructions consult the corresponding public page in the working
tree. Old task status and statements about the latest run have expired.

| Record | Preserved evidence |
|---|---|
| [Build audits](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/build-system.md#static-integration-audit) | Evolution of the MSVC selection, timer guard, CMP0007 and streaming fault coverage |
| [Package dependencies](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/dependencies.md#packaging-dependencies) | Package checks on 79cf34a95, including the previous Homebrew source |
| [Native ownership](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/cpp23-migration.md#validation-status) | Regression inventory before subsequent provider and lifetime changes |
| [Android history](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/android-modernization.md#validation-performed) | JNI counts and UI coverage for older releases, device gaps and tool failures |
| [Identity migration](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/REBRANDING.md) | Historical REBRAND and BRAND identifiers, validation checkpoints and earlier rename proposals |
| [Perl migration](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/development/perl-migration.md) | Historical validator migration, replaced embedded commands, baselines and equivalence review |

Offline, use `git show 2d41b35c2:<path>` with the original repository path.
Keep the Java fixture revision distinct from the version used for live tests.
