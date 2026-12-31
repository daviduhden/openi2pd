<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent dependency and supply-chain notes.
-->

# Dependencies, build hardening and supply chain

- Keep external references read-only and outside the router source tree.
  Java comparison target remains `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`.
- Preserve maintained crypto/library floors: OpenSSL 3/4, LibreSSL for
  OpenBSD, Boost, C++23 toolchains, Android Java 25/NDK r30. Do not add
  crypto primitives or weaken signature/AEAD checks.
- Workflows remain `workflow_dispatch`/`workflow_call` only with manual
  supervisor approval, immutable action refs, least-privilege
  `GITHUB_TOKEN`, bounded artifacts and no secret logging.
- Build flags keep stack protector, PIE/RELRO/NX, MSVC CFG/ASLR/DEP/GS
  where supported, without imposing Linux-only flags on BSD/macOS.
  Static musl, Docker/OCI, Homebrew and Guix recipes explicitly pass
  `-DWITH_HARDENING=ON`; `check-packaging.cmake` pins them.
- Packaging keeps workers, init/service hardening, users/directories,
  SELinux/AppArmor and manuals aligned; never weaken isolation to simplify
  installation. SysVinit validates existing private directories' owner,
  group and `0700` mode. IRC ILITA/Irc2P examples use distinct key files
  (`irc-keys.dat` / `irc-irc2p-keys.dat`) and non-colliding ports
  (`6668`/`6669`). `docs/packaging/SELINUX.md` tracks the current candidate
  subpackage version. Checksum-dependent stable recipes stay pinned until a
  real published source archive exists.
- Upstream `PurpleI2P/i2pd` `openssl` review pin is
  `2b9d7aec32d0db5d69321db43e1a155d03f56479`; its bounded saved-packet
  Streaming change is present/adapted locally (`MAX_SAVED_PACKETS_PER_STREAM`
  64) and recorded in `docs/upstream-sync.md`/`.agents/audits/upstream-sync.md`.
  No runtime/compatibility claim follows from the ledger update.
- No runtime downloads or third-party telemetry; provenance/license files
  remain intact.
