;; See the LICENSE file at the top of the project tree for copyright
;; and license details.
;;
;; openi2pd: GNU Guix package template.
;;
;; Local-source package template. The default source is a local-file for
;; this checkout and the version matches libi2pd/version.h. Callers can
;; pass their own verified source and version through openi2pd-package.
;; No base32 hash, origin fetcher or lockfile is invented or checked in.

(define-module (openi2pd)
  #:use-module (guix gexp)
  #:use-module (guix licenses)
  #:use-module (guix packages)
  #:use-module (guix build-system cmake)
  #:use-module (gnu packages boost)
  #:use-module (gnu packages cmake)
  #:use-module (gnu packages compression)
  #:use-module (gnu packages ncurses)
  #:use-module (gnu packages ninja)
  #:use-module (gnu packages perl)
  #:use-module (gnu packages tls)
  #:use-module (gnu packages upnp)
  #:export (openi2pd openi2pd-package))

(define* (openi2pd-package
          #:key
          (source (local-file "../../" "openi2pd-checkout"
                              #:recursive? #t))
          (version "4.2.0"))
  (package
    (name "openi2pd")
    (version version)
    (source source)
    (build-system cmake-build-system)
    (arguments
     (list
      #:tests? #f
      #:phases
      #~(modify-phases %standard-phases
          ;; The repository's build directory contains the sources.
          (replace 'configure
            (lambda* (#:key outputs configure-flags #:allow-other-keys)
              (mkdir "build-guix")
              (chdir "build-guix")
              (apply invoke "cmake" "../build"
                     (string-append "-DCMAKE_INSTALL_PREFIX="
                                    (assoc-ref outputs "out"))
                     configure-flags)))
          (replace 'build (lambda _ (invoke "ninja")))
          (replace 'install (lambda _ (invoke "ninja" "install"))))
      #:configure-flags
      #~(list "-GNinja"
              "-DCMAKE_BUILD_TYPE=Release"
              "-DWITH_BINARY=ON"
              "-DWITH_LIBRARY=OFF"
              "-DWITH_UPNP=ON"
              "-DWITH_TORRENTS=ON"
              "-DI2PD_BUILD_TUI=ON"
              "-DI2PD_TUI_REQUIRED=ON"
              "-DI2PD_BUILD_TOOLS=ON"
              "-DI2PD_INSTALL_DOCS=ON"
              "-DI2PD_INSTALL_CONFIG=OFF"
              "-DI2PD_SERVICE_MANAGER=none")))
    (native-inputs (list cmake ninja perl))
    (inputs (list boost miniupnpc ncurses openssl zlib))
    (synopsis "C++ I2P router with native TUI, BitTorrent client and tools")
    (description
     "openi2pd is a C++ I2P router with a native terminal interface, an
integrated BitTorrent client and auxiliary tools. The installed technical
identifiers remain i2pd, i2pd-tui and the preserved service paths.")
    (home-page "https://github.com/daviduhden/openi2pd")
    (license bsd-3-clause)))

(define-public openi2pd (openi2pd-package))
