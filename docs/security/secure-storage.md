<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: secure storage.

Documents secure persistent storage.

-->

# Secure persistent storage

The daemon requires a private, trusted data directory and holds an
exclusive `i2pd.lock` in it before initializing identities or cleaning
session state. Use restrictive ownership and modes (`0700` for private
directories, `0600` for keys and state), keep real subdirectories for
tags and destinations, and back up configuration, router/destination
keys and opt-in artifacts privately.

## Identity and key protection

Router keys, transport keys, destination private keys, lease access
material, service TLS keys, `i2pcontrol.passwd`, address-book state and
optional client credentials are sensitive. Keep them out of shared
directories, logs, diagnostics, exports, public artifacts and ordinary
backups. Within the daemon, managed identities and destination private
keys use create-only publication; private file inputs are read through
bounded descriptors and workspace copies are locked until explicitly
reviewed. Loading refuses multiply linked key files. A read error is not
a reason to delete an identity: stop the service, preserve the files and
inspect both staging and published names offline.

## Delegated storage

Shared private storage and delegated workers validate pinned directory
identity, reject symlinks/reparse points, hard-linked or foreign-owned
targets and unsafe leaf names, and publish through staging plus atomic
replacement or create-only identity publication. A failed or unavailable
worker fails closed; the core does not reopen a local fallback write.
Interruptions can leave an explicit staging state—stop the service and
inspect both names rather than deleting an identity after a read error.

Direct Sybil artifact removal revalidates the private owner-only
directory and leaf mode/link/owner before unlink and directory fsync;
mail staging recovery accepts a crash-left second link only when the
unique published leaf in the same store has the same private inode,
removing only the staging name.

## Platform storage

Android uses app-private storage and SAF grants without broad filesystem
access; backups and data extraction exclude private router data. Windows
requires a protected user/SYSTEM DACL on private directories and files,
rejects inherited/non-private directory DACLs and reparse points, and
uses delegated handles.

POSIX persistence paths use the shared directory-sync policy: an already
completed rename, link or unlink is not reported as failed solely because
the platform/filesystem returns `EINVAL`, `ENOTSUP` or `EROFS` for
directory `fsync`; regular-file `fsync` and all other errors remain
strict. No filesystem mode or deletion primitive promises physical erasure
on copy-on-write, journaled or flash media.

See [process capabilities](process-capabilities.md),
[security configuration](configuration.md), [privacy](privacy.md) and
[troubleshooting](../administration/README.md).
