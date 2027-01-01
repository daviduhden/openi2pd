/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * OpenI2Pd: version.
 *
 * Defines OpenI2Pd, I2P protocol and network version constants together
 * with the stringification macros used for RouterInfo and
 * administrative output.
 *
 */

#ifndef _VERSION_H_
#define _VERSION_H_

#define CODENAME "Open"

#define XSTRINGIZE(x) STRINGIZE(x)
#define STRINGIZE(x) #x

#define MAKE_VERSION(a, b, c) STRINGIZE(a) "." STRINGIZE(b) "." STRINGIZE(c)
#define MAKE_VERSION_NUMBER(a, b, c) ((a * 100 + b) * 100 + c)

#define I2PD_VERSION_MAJOR 4
#define I2PD_VERSION_MINOR 3
#define I2PD_VERSION_MICRO 1
#define I2PD_VERSION_PATCH 0
#define I2PD_VERSION MAKE_VERSION (I2PD_VERSION_MAJOR, I2PD_VERSION_MINOR, I2PD_VERSION_MICRO)

#define VERSION I2PD_VERSION

#define I2PD_PRODUCT_DISPLAY_NAME "OpenI2Pd"
#define I2PD_PRODUCT_IDENTIFIER "openi2pd"
#define I2PD_PRODUCT_VERSION I2PD_VERSION

#define I2PD_NET_ID 2

#define I2P_VERSION_MAJOR 0
#define I2P_VERSION_MINOR 9
#define I2P_VERSION_MICRO 71
#define I2P_VERSION_PATCH 0
#define I2P_VERSION MAKE_VERSION (I2P_VERSION_MAJOR, I2P_VERSION_MINOR, I2P_VERSION_MICRO)
#define I2P_VERSION_NUMBER MAKE_VERSION_NUMBER (I2P_VERSION_MAJOR, I2P_VERSION_MINOR, I2P_VERSION_MICRO)

#endif
