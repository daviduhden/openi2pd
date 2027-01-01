<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Proxy auto-configuration helper.
-->

# Browser proxy auto-configuration

OpenI2Pd does not run a web proxy-configuration server. A reviewed,
local-only Proxy Auto-Configuration (PAC) template is shipped at
[`contrib/proxyscript/i2pProxy.pac`](https://github.com/daviduhden/openi2pd/blob/main/contrib/proxyscript/i2pProxy.pac).

## Behavior

- Hostnames ending in `.i2p` use the configured HTTP proxy
  (`PROXY 127.0.0.1:4444` by default).
- URLs carrying an `i2paddresshelper=` parameter or the legacy
  `http://i2p/<base64-destination>/` form use the same proxy.
- All other URLs use the browser's normal route (`DIRECT`).
- Requests for `.i2p` names never fall back to `DIRECT` when the local
  proxy is unavailable.
- The template deliberately omits the historical Java status-keyword
  command URLs and embedded password, so remote pages cannot change the
  proxy mode for the browser session.

## Configuration

Edit `i2pProxy` in a local copy of the template to match
`httpproxy.address` and `httpproxy.port` in `i2pd.conf` (default
`127.0.0.1:4444`). Install or reference the file through the browser's
local proxy settings; do not fetch it over the network. Keep the HTTP
proxy bound to loopback and enable authentication in `i2pd.conf` when
other local users share the machine.

## Limitations

PAC only selects a proxy; it does not change DNS resolution or protect
non-I2P traffic. Some browsers cache PAC results, so restart the browser
or reload its proxy settings after editing the file. Browser support for
local PAC files and automatic proxy detection varies; test the setup with a
known I2P service before relying on it.
