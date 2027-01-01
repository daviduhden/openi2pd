;; See the LICENSE file at the top of the project tree for copyright
;; and license details.
;;
;; OpenI2Pd: GNU Guix package template.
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
  #:use-module (gnu packages)
  #:use-module (gnu packages boost)
  #:use-module (gnu packages cmake)
  #:use-module (gnu packages compression)
  #:use-module (gnu packages gnupg)
  #:use-module (gnu packages ncurses)
  #:use-module (gnu packages ninja)
  #:use-module (gnu packages perl)
  #:use-module (gnu packages tls)
  #:use-module (gnu packages upnp)
  #:export (openi2pd openi2pd-package))

(define* (openi2pd-package
          #:key
          (source
           (local-file "../../" "openi2pd-checkout"
                       #:recursive? #t
                       #:select? (lambda (path _stat)
                                   (not (member (basename path)
                                                '(".git" ".agents" "AGENTS.md"))))))
          (version "4.3.1")
          (mail? #f)
          (openpgp? #f)
          (irc? #f)
          (otr? #f))
  (when (and openpgp? (not mail?))
    (error "OpenPGP requires the mail client"))
  (when (and otr? (not irc?))
    (error "OTR requires the IRC client"))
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
          (replace 'install (lambda _ (invoke "ninja" "install")))
          ;; An older source may ignore new CMake options. Refuse an
          ;; output that is missing a requested client or its manual.
          (add-after 'install 'check-client-files
            (lambda* (#:key outputs #:allow-other-keys)
              ;; Check the provider definition even with mixed linkage.
              (when #$irc?
                (let ((status (system* "grep" "-Fq" "I2PD_HAVE_OTR=1"
                                       "compile_commands.json")))
                  (unless (equal? (status:exit-val status) (if #$otr? 0 1))
                    (error "Unexpected IRC provider selection"))))
              (when #$openpgp?
                (let ((provider-status
                       (system* "grep" "-Fq" "I2PD_HAVE_OPENPGP=1"
                                "compile_commands.json"))
                      (import-status
                       (system* "grep" "-Fq" "I2PD_HAVE_GPGME_IMPORT=1"
                                "compile_commands.json")))
                  (unless (and (equal? (status:exit-val provider-status) 0)
                               (equal? (status:exit-val import-status) 0))
                    (error "Unexpected OpenPGP provider selection"))))
              (let ((out (assoc-ref outputs "out")))
                (for-each
                 (lambda (client)
                   (invoke "test" "-x" (string-append out "/bin/" client))
                   (invoke "test" "-f"
                           (string-append out "/share/man/man1/" client ".1")))
                 (append (if #$mail? '("i2pd-mail") '())
                         (if #$irc? '("i2pd-irc") '())))))))
      #:configure-flags
      #~(list "-GNinja"
              "-DCMAKE_BUILD_TYPE=Release"
              "-DWITH_HARDENING=ON"
              "-DBUILD_TESTING=OFF"
              "-DWITH_BINARY=ON"
              "-DWITH_LIBRARY=OFF"
              "-DWITH_UPNP=ON"
              "-DWITH_TORRENTS=ON"
              "-DI2PD_BUILD_TUI=ON"
              "-DI2PD_TUI_REQUIRED=ON"
              #$(if mail? "-DI2PD_BUILD_MAIL=ON" "-DI2PD_BUILD_MAIL=OFF")
              #$(if irc? "-DI2PD_BUILD_IRC=ON" "-DI2PD_BUILD_IRC=OFF")
              #$(if openpgp? "-DI2PD_WITH_OPENPGP=ON" "-DI2PD_WITH_OPENPGP=OFF")
              #$(if otr? "-DI2PD_WITH_OTR=ON" "-DI2PD_WITH_OTR=OFF")
              #$(if (or irc? openpgp?) "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
                         "-DCMAKE_EXPORT_COMPILE_COMMANDS=OFF")
              "-DI2PD_APPLICATIONS_REQUIRED=ON"
              "-DI2PD_BUILD_TOOLS=ON"
              "-DI2PD_INSTALL_DOCS=ON"
              "-DI2PD_INSTALL_CONFIG=OFF"
              "-DI2PD_SERVICE_MANAGER=none")))
    (native-inputs
     (append (list cmake ninja perl)
             (if (or otr? openpgp?)
                 (list (specification->package "pkg-config"))
                 '())))
    (inputs
     (append (list boost miniupnpc ncurses openssl zlib)
             (if otr? (map specification->package '("libotr" "libgcrypt")) '())
             ;; The gpgme variable still names 1.x; select the
             ;; maintained 2.3.1+ package explicitly.
             (if openpgp? (list gpgme-2 gnupg) '())))
    (synopsis "OpenI2Pd C++ I2P router with native TUI, BitTorrent client and tools")
    (description
     "OpenI2Pd is a C++ I2P router with a native terminal interface, an
integrated BitTorrent client and auxiliary tools. The installed technical
identifiers remain i2pd, i2pd-tui and the preserved service paths.")
    (home-page "https://github.com/daviduhden/openi2pd")
    (license bsd-3-clause)))

(define-public openi2pd (openi2pd-package))
