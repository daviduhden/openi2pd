/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: preserve distribution fortification levels.
 */

#ifndef OPENI2PD_HARDENED_HEADERS_H
#define OPENI2PD_HARDENED_HEADERS_H

// Force this header before system headers on optimized GNU-style
// compilations. A package can already supply a higher level. Defining
// _FORTIFY_SOURCE on the command line a second time produces warnings
// and can override the stronger choice in the toolchain.
#if defined(__OPTIMIZE__) && __OPTIMIZE__ > 0
#if !defined(_FORTIFY_SOURCE) || (_FORTIFY_SOURCE + 0) < 2
#undef _FORTIFY_SOURCE
#define _FORTIFY_SOURCE 2
#endif
#endif

#endif
