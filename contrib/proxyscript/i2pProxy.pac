/* See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: proxy auto-configuration helper.
 *
 * Strict-by-default PAC template: .i2p names and I2P address-helper
 * URLs use the local HTTP proxy; everything else uses the normal route.
 * Unlike the historical Java script there are no status-keyword command
 * URLs or embedded authentication passwords, so a remote page cannot
 * reconfigure the proxy session.
 *
 * Replace the proxy host and port below to match httpproxy.address and
 * httpproxy.port in i2pd.conf. Serve or install this file only from a
 * trusted local location.
 */

var normalRoute = "DIRECT";
var i2pProxy = "PROXY 127.0.0.1:4444";

function FindProxyForURL(url, host) {
    if (!url || !host)
        return normalRoute;

    var lowerHost = host.toLowerCase();
    while (lowerHost.length > 0 && lowerHost.charAt(lowerHost.length - 1) === ".")
        lowerHost = lowerHost.substring(0, lowerHost.length - 1);

    // Reject malformed or ambiguous host spellings rather than leaking a
    // request for an I2P name to the normal DNS route.
    if (lowerHost.length === 0 || lowerHost.length > 253)
        return normalRoute;

    if (lowerHost.length > 4 && lowerHost.substring(lowerHost.length - 4) === ".i2p")
        return i2pProxy;

    var lowerUrl = url.toLowerCase();
    if (lowerUrl.indexOf("i2paddresshelper=") !== -1)
        return i2pProxy;

    if (/^https?:\/\/i2p\/[a-z0-9~-]{516}(?:[\/?#]|$)/i.test(url))
        return i2pProxy;

    return normalRoute;
}
