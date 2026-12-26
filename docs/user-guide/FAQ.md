<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Frequently asked questions

## Does starting the router route every application through I2P?

No. Configure a compatible application or use a local proxy. Start with
[your first connection](getting-started.md). Use a separate browser
profile so other browsing keeps its own settings.

## Does I2P guarantee anonymity?

No. Applications can disclose identity through accounts, content or
connections outside I2P. Keep local control services private. Review
[service settings](services.md) before exposing any application.

## Why is a running service unable to reach a site?

The router needs peer records and working tunnels. A destination can
also be offline. Check several destinations and the router status
before editing settings. See [troubleshooting](troubleshooting.md).

## Can I replace the Java router without changing my setup?

Check the [feature comparison](../FEATURE-PARITY.md) and client
requirements first. Preserve existing configuration and keys. Avoid
sharing a writable data directory between implementations.
