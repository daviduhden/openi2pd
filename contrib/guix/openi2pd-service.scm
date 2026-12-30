;; See the LICENSE file at the top of the project tree for copyright
;; and license details.
;;
;; openi2pd: GNU Guix System service template.
;;
;; Extends shepherd-root-service-type with the preserved i2pd service
;; identity, i2pd account/group and paths. The service is not enabled by
;; installing the package; it must be declared explicitly in the
;; operating-system services list. The Shepherd stop signal is SIGINT
;; with a 660-second grace period. The process-group caveat is recorded
;; here and in docs/packaging/GUIX.md.

(define-module (openi2pd-service)
  #:use-module (guix gexp)
  #:use-module (guix records)
  #:use-module (gnu packages admin)
  #:use-module (gnu services)
  #:use-module (gnu services shepherd)
  #:use-module (gnu system shadow)
  #:use-module (openi2pd)
  #:export (openi2pd-configuration
            openi2pd-configuration?
            openi2pd-service-type))

(define-record-type* <openi2pd-configuration>
  openi2pd-configuration make-openi2pd-configuration
  openi2pd-configuration?
  (package openi2pd-configuration-package (default openi2pd))
  (config-file openi2pd-configuration-config-file
               (default "/etc/i2pd/i2pd.conf"))
  (tunnels-file openi2pd-configuration-tunnels-file
                (default "/etc/i2pd/tunnels.conf"))
  (tunnels-directory openi2pd-configuration-tunnels-directory
                     (default "/etc/i2pd/tunnels.conf.d"))
  (data-directory openi2pd-configuration-data-directory
                  (default "/var/lib/i2pd"))
  (run-directory openi2pd-configuration-run-directory
                 (default "/run/i2pd"))
  (log-directory openi2pd-configuration-log-directory
                 (default "/var/log/i2pd")))

(define (openi2pd-shepherd-service config)
  (let ((package (openi2pd-configuration-package config))
        (config-file (openi2pd-configuration-config-file config))
        (tunnels-file (openi2pd-configuration-tunnels-file config))
        (tunnels-directory (openi2pd-configuration-tunnels-directory config))
        (data-directory (openi2pd-configuration-data-directory config))
        (run-directory (openi2pd-configuration-run-directory config)))
    (shepherd-service
     (documentation "Run the openi2pd I2P router in the foreground.")
     (provision '(i2pd))
     (requirement '(networking user-processes))
     (respawn? #t)
     (start
      #~(make-forkexec-constructor
         (list #$(file-append package "/bin/i2pd")
               "--service"
               "--foreground"
               #$(string-append "--conf=" config-file)
               #$(string-append "--tunconf=" tunnels-file)
               #$(string-append "--tunnelsdir=" tunnels-directory)
               (string-append "--certsdir="
                              #$(file-append package "/share/i2pd/certificates"))
               #$(string-append "--datadir=" data-directory)
               #$(string-append "--pidfile=" run-directory "/i2pd.pid")
               "--log=syslog")
         #:user "i2pd"
         #:group "i2pd"
         #:directory #$data-directory
         #:file-creation-mask #o077
         #:environment-variables
         (list #$(string-append "HOME=" data-directory)
               "PATH=/run/current-system/profile/bin:/run/current-system/profile/sbin"
               "LC_ALL=C")))
     ;; make-kill-destructor sends SIGINT to the service process group and
     ;; expires after the 660-second grace period. The router still performs
     ;; its ordered stop, but worker processes also receive SIGINT directly;
     ;; this is not equivalent to systemd's main-process-only KillMode=mixed.
     (stop #~(make-kill-destructor SIGINT #:grace-period 660)))))

(define (openi2pd-accounts config)
  (list (user-group
         (name "i2pd")
         (system? #t))
        (user-account
         (name "i2pd")
         (group "i2pd")
         (system? #t)
         (comment "openi2pd router")
         (home-directory (openi2pd-configuration-data-directory config))
         (create-home-directory? #f)
         (shell (file-append shadow "/sbin/nologin")))))

(define (openi2pd-activation config)
  ;; Only create a service-owned leaf under administrator-owned parents.
  ;; Never take over an existing directory owned by a different account.
  #~(let* ((account (getpwnam "i2pd"))
           (uid (passwd:uid account))
           (gid (passwd:gid account)))
      (define (check-parent directory)
        (unless (string=? directory "/")
          (check-parent (dirname directory)))
        (let ((info (lstat directory)))
          (unless (and (eq? (stat:type info) 'directory)
                       (zero? (stat:uid info))
                       (zero? (logand (stat:perms info) #o022)))
            (error "Unsafe parent of an i2pd service directory" directory))))
      (define (prepare-directory directory)
        (unless (and (string-prefix? "/" directory)
                     (not (string-suffix? "/" directory))
                     (not (string-contains directory "//"))
                     (not (string-contains directory "/./"))
                     (not (string-contains directory "/../"))
                     (not (member (basename directory) '("." ".."))))
          (error "Invalid i2pd service directory" directory))
        (check-parent (dirname directory))
        (if (file-exists? directory)
            (let ((info (lstat directory)))
              (unless (and (eq? (stat:type info) 'directory)
                           (= (stat:uid info) uid))
                (error "Unexpected i2pd service directory or owner" directory)))
            (mkdir directory #o700))
        (chmod directory #o700)
        (chown directory uid gid))
      (when (or (zero? uid) (zero? gid))
        (error "The i2pd service account must be unprivileged"))
      (for-each prepare-directory
                (list #$(openi2pd-configuration-data-directory config)
                      #$(openi2pd-configuration-run-directory config)
                      #$(openi2pd-configuration-log-directory config)))))

(define openi2pd-service-type
  (service-type
   (name 'openi2pd)
   (extensions
    (list (service-extension shepherd-root-service-type
                             (lambda (config)
                               (list (openi2pd-shepherd-service config))))
          (service-extension account-service-type openi2pd-accounts)
          (service-extension activation-service-type openi2pd-activation)))
   (default-value (openi2pd-configuration))
   (description "Run the openi2pd I2P router as the i2pd service account.")))
