<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Experimental ReactOS support

ReactOS support is experimental, untested and source-only. It reuses the
Windows PE/Win32 backend and adds no separate fork. No ReactOS executable,
package, service or workflow is produced; do not claim runtime compatibility
from this page.

## Enabling the source gate

Configure a Win32 PE toolchain with `-DI2PD_EXPERIMENTAL_REACTOS=ON`. CMake
rejects the option on non-Windows targets and defines
`I2PD_EXPERIMENTAL_REACTOS=1` for capability reporting. The normal Windows
10+ API level remains declared for compilation; ReactOS must provide the
required symbols or a future reviewed delay-load path before startup can
succeed.

## Capability and security policy

1. Probe API groups (not individual exports) at runtime before use:
   Winsock core, named pipes and peer identity, restricted tokens, Job
   Objects, process mitigations, AppContainer, DPAPI, Credential Manager and
   BCrypt/legacy random.
2. Refuse the component when a required API is missing. Do not weaken the
   Windows 10+ backend to work around absent AppContainer, ACL, token, console
   or provider features.
3. Keep private storage fail-closed on non-NTFS/persistent-ACL filesystems.
   OTR/OpenPGP and credential storage stay disabled unless their provider and
   private-home guarantees exist.
4. Keep local IPC local. A future remote-client-only ReactOS design may use
   outbound authenticated TLS to SAM or I2PControl, never a bridged TUI pipe.
5. Do not add ReactOS to release matrices, package builders or emulators until
   a supervisor authorizes a real toolchain and host validation report.

See [ReactOS compatibility](../platforms/reactos.md) and the
[FreeDOS remote-client analysis](freedos-remote-client.md) for the remote
administration boundary.
