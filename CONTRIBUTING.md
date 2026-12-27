<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Contributing to openi2pd

Start with a small, reproducible problem or a focused improvement.
Check [current priorities](ROADMAP.md) and discuss new dependencies,
protocol changes and storage migrations before submitting a patch.

## Set up a checkout

```sh
git clone https://github.com/daviduhden/openi2pd.git
cd openi2pd
cmake -S build -B out -G Ninja -DBUILD_TESTING=ON
cmake --build out
ctest --test-dir out --output-on-failure --no-tests=error
```

Install the [dependencies](docs/dependencies.md) before configuring CMake.
See the [developer guide](docs/development/README.md) for Windows,
OpenBSD and Android builds. Keep the source directory `build/` intact.

## Find the right component

| Change | Where to start | Check alongside it |
|---|---|---|
| Routing or message formats | `libi2pd/` | [Protocol contracts](docs/protocols/README.md) and fixtures in `tests/interop/` |
| Client services and torrents | `libi2pd_client/` | Callers in `daemon/`, `tui/` and `android/` |
| Worker operations | `privsep/` | Both endpoints and the [capability model](docs/security/process-capabilities.md) |
| Tools and packages | `tools/`, `contrib/`, `debian/` | Install components, manual pages and [distribution scope](docs/packaging/COMPATIBILITY.md) |

## Write and review changes

- Follow the [architecture](docs/architecture.md). Keep routing independent
  of UI and client code. Use C++23 with explicit ownership, bounded input
  and cancellation behavior. Check library support on OpenBSD and Windows.
- Android uses Java 25. Verify runtime API availability on Android 10.
  Use Perl for portable tooling and POSIX shell for simple orchestration.
- Follow the [coding conventions](docs/about/contributing.md).
  Document public contracts and update examples, install manifests and
  translations when they change. Preserve upstream notices and the
  [license](LICENSE). Use material you have the right to contribute.
- Include a focused regression for a fix. Test the affected configurations
  and report exact commands, platform, compiler and any missing coverage.
  Use synthetic data and isolated peers for [integration tests](docs/testing.md).
- Submit a pull request against `main` with focused commits and short
  imperative subjects in US English. Explain user impact, compatibility,
  risks and rollback. Maintainers run additional manual CI as appropriate.

## Submit a patch

Separate mechanical formatting from behavior changes. For a bug fix,
include the smallest input that reproduces it and explain what the
regression test checks. For a user-visible change, update the relevant
guide and the [documentation index](docs/index.md) when needed.

All contributions are welcome, including AI-assisted changes. Disclosure
is optional. Contributors remain responsible for testing and correctness.
Use [private vulnerability reporting](https://github.com/daviduhden/openi2pd/security/advisories/new)
for security concerns and follow the [security policy](.github/SECURITY.md).
