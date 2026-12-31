<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Embedding the native router

Use [libi2pd/api.h](https://github.com/daviduhden/openi2pd/blob/main/libi2pd/api.h)
when the application owns router startup and shutdown. Choose
[SAM](SAM.md) to connect to a separately managed process. The install
components `Libraries` and `Development` provide the static `libi2pd`,
`libi2pdclient`, `libi2pdlang` and internal privilege-separation archives
plus public headers and the exported CMake package; see
[CMake and POSIX Make](../../build-system.md#install-components).

1. Call `InitI2P` before `StartI2P`. Initialization can throw on provider
   failure and option misuse can exit the process. Select the log sink
   before handing control to the router.
2. Call `CreateLocalDestination` with existing private keys for a stable
   identity or use the fresh-key overload for a transient endpoint.
   Retain the shared handle while its service is active.
3. Register an incoming callback with `AcceptStream` or request a remote
   LeaseSet with `RequestLeaseSet`. A lookup is asynchronous.
   `CreateStream` can return null on a cache miss or creation failure.
   A non-null handle can still be connecting. Bound retries and retain
   callback state until outstanding work has completed.
4. Close streams with `DestroyStream`, then call `DestroyLocalDestination`
   for each endpoint and allow its service to stop before releasing it.
   Call `StopI2P` before `TerminateI2P`. The latter releases process-wide
   cryptographic resources.
