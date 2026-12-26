<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Declare a router family

A family identifies routers under common control. Other routers can use
this information when choosing diverse paths. A declaration publicly
links the participating routers. Leave `family` unset for an independent
router.

## Configure membership

1. Confirm the family name and certificate with the operator. If creating
   a family, use [famtool](../tools/famtool.md) in a private directory.
   Protect the private signing key separately from the public certificate.
2. Install only the public `.crt` in the `family` subdirectory of the
   certificate directory. Keep the matching key in
   `<data-directory>/family/<name>.key` with private permissions for
   the service account. Never place it in a certificate bundle.
3. Set the global option `family = example` using the actual family name
   in place of `example`. Restart the router. Verify the resulting
   RouterInfo using the public certificate and famtool.

Startup can fail when the configured identity cannot be signed or when
using delegated router signing. Check paths, permissions and the signing
mode. Remove the option and restart to withdraw membership. Keep the
key protected. Remote routers decide which certificates to trust.
