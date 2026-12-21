# December 21 parity validation

## 21abfaea97ccb40fe7b1f6dc972780ccd80164da

| Workflow | Manual run | Evidence |
|---|---|---|
| agent | [50793808676](https://github.com/daviduhden/openi2pd/actions/runs/50793808676) | Knowledge check and contract passed |
| val | [50793813705](https://github.com/daviduhden/openi2pd/actions/runs/50793813705) | ASan with UBSan, UBSan and TSan each passed 286 tests. Fuzz smoke passed 15 |
| bsd | [50793818874](https://github.com/daviduhden/openi2pd/actions/runs/50793818874) | OpenBSD 8.0 passed 282 including four initial skips rerun separately with four passes |
| soak | [50793824148](https://github.com/daviduhden/openi2pd/actions/runs/50793824148) | Source archive and loopback recovery passed for 1800 seconds |
| android | [50793829189](https://github.com/daviduhden/openi2pd/actions/runs/50793829189) | 226 host and 66 API 29 tests passed. Lint reported no issues |
| linux | [50793833626](https://github.com/daviduhden/openi2pd/actions/runs/50793833626) | GCC 13 and Clang 17 passed 286 including eight root skips rerun unprivileged. Six interoperability checks per provider |
| ssl3 | [50793838349](https://github.com/daviduhden/openi2pd/actions/runs/50793838349) | OpenSSL 3 GCC and Clang passed 286 each |
| ssl4 | [50793842891](https://github.com/daviduhden/openi2pd/actions/runs/50793842891) | OpenSSL 4 GCC and Clang passed 286 each |
| win | [50793848062](https://github.com/daviduhden/openi2pd/actions/runs/50793848062) | MSVC 36 passes. MSYS2 269 selected, POSIX socket case skipped |
| pack | [50793852455](https://github.com/daviduhden/openi2pd/actions/runs/50793852455) | Packaging and service jobs passed |
| crypto | [50793858050](https://github.com/daviduhden/openi2pd/actions/runs/50793858050) | Instrumented provider concurrency passed |
| sec | [50793863278](https://github.com/daviduhden/openi2pd/actions/runs/50793863278) | Dependency review and SBOM jobs passed |

The Java interoperability lane does not prove complete live hybrid
exchanges. Android emulator results cover the selected device image.
Retain MSYS package and Node Buffer deprecation notices, OpenBSD
guest SSH host-key notices, apt force-yes, Java provider and JNI
loading diagnostics, Gradle visibility and protobuf Unsafe warnings
as external diagnostics. Linux package sandbox setup reported
Landlock ABI 8 instead of 10. This limits package sandbox assurance.
Do not infer worker isolation from that installer output.
