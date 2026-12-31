<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: perl migration.

Documents project documentation.

-->

# Maintaining the Perl tools

The project moved portable command-line and maintenance code from
Python to Perl. The router runs without Perl. Install Perl 5.16 or later
for `i2pdctl` and the Perl checks. Use core modules for portable scripts.
Keep platform-specific service setup in the native service manager.

## Find the owner

| Task | Entry point | Regression coverage |
|---|---|---|
| Local administration | `tools/scripts/i2pdctl` | `tools/tests/i2pdctl.t` |
| Create client authentication records | `tools/scripts/provision-client-auth.pl` | `tools/tests/client-auth.t` |
| Update package versions and source references | `tools/scripts/update-packaging-metadata.pl` | `tools/tests/update-packaging-metadata.t` |
| Compare package definitions | `scripts/packaging/check-packaging-inventory.pl` | `tools/tests/packaging-inventory.t` |
| Review documentation navigation, workflow definitions and source contracts | `tools/scripts/check-*.pl` | `tools/tests/maintenance-checkers.t` |
| Check translations | `i18n/check-i18n-catalogs.pl`, `android/tools/check-android-locales.pl` | [Language policy](../i18n.md) |
| Check Java and native interfaces | `android/tools/check-android-jni-symbols.pl` | [JNI status](../android-jni-status.md) |

Use `tools/CMakeLists.txt` to trace installation and test registration.
Keep the extensionless `i2pdctl` in inventories that select files by suffix.

## Preserve the command contract

Keep machine-readable output on stdout. Return a failing exit status and
a concise message on stderr for invalid input or failed operations. Avoid
including a credential, full request, private key or environment dump in an
error message. Test malformed data with synthetic values.

Pass program arguments as a list and keep interpreter source in files.
POSIX shell drivers own sequencing. The Make front end supplies targets and
overrides. For portability, isolate temporary files, check process status
and account for the differences between Windows pipes and POSIX descriptors.
Avoid unbounded reads or waits when invoking a helper.

The [administrative client](../tools/i2pdctl.md) can use the installed
SSL modules or the OpenSSL command-line client. HTTPS failure must never
select plain HTTP. Use a trusted local endpoint because the client accepts
self-signed certificates without authenticating the server.

## Exercise changes

From the repository root, select the suites relevant to the patch.

```sh
perl -c tools/scripts/i2pdctl
prove -v tools/tests/i2pdctl.t tools/tests/perl-portability.t
I2PDCTL_TLS_BACKEND=openssl prove -v tools/tests/i2pdctl.t
prove -v tools/tests/maintenance-checkers.t
prove -v tools/tests/update-packaging-metadata.t tools/tests/packaging-inventory.t
```

The client suite uses a local HTTP server and a temporary OpenSSL
substitute. It exercises request framing, IPv6 operands, truncated responses
and failure handling. A real TLS handshake with the target provider requires
a separate integration test. Check the [test guide](../testing.md) for the
native test graph and the [CI matrix](../maintainers/continuous-integration.md) for
platform coverage.
