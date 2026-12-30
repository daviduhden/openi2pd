# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Included by check-packaging.cmake. The Perl inventory checks the
# control stanzas and their negative fixtures. Keep the corresponding
# build, installed package and unprivileged integration checks together.

read_file("${PROJECT_ROOT}/debian/i2pd-mail-openpgp.install" openpgp_manifest)
assert_contains("${openpgp_manifest}" "usr/bin/i2pd-mail\nusr/share/man/man1/i2pd-mail.1"
  "OpenPGP mail command and manual")
assert_contains("${openpgp_manifest}" "NOTICE usr/share/doc/i2pd-mail-openpgp"
  "OpenPGP mail notice")

foreach(required IN ITEMS
    "with_openpgp=OFF" "gpgme_backport=OFF"
    "pkg.i2pd.openpgp) with_openpgp=ON"
    "pkg.i2pd.openpgp requires pkg.i2pd.mail"
    "dpkg-vendor --is Debian"
    "runtime=libgpgme11t64" "minimum=1.24.2-3+deb13u1"
    "runtime=libgpgme45" "minimum=2.3.1-1"
    [=[dpkg --compare-versions "$version" ge "$minimum"]=]
    [=["$installed" = "installed $version"]=]
    [=[pc_version=$(pkgconf --modversion gpgme) ||]=]
    "-DI2PD_WITH_OPENPGP=$with_openpgp" "-DI2PD_GPGME_BACKPORT=$gpgme_backport"
    "substvars=debian/i2pd-mail-openpgp.substvars"
    "records != 1 || providers != 1 || floors > 1"
    "missing or unexpected GPGME runtime dependency"
    [=[printf 'openpgp:Depends=%s (>= %s)\n' "$runtime" "$minimum"]=])
  assert_contains("${debian_driver}" "${required}" "Debian GPGME selection and runtime floor")
endforeach()
assert_contains("${debian_rules}"
  "execute_after_dh_shlibdeps:\n\tsh debian/build-driver.sh openpgp-depends"
  "Verify the linked ABI after generating the library dependencies")
foreach(required IN ITEMS
    "a default package depends on an OpenPGP provider"
    "i2pd-mail-openpgp" "--openpgp DIR"
    "cannot confirm the installation state"
    "conflicting GPGME dependencies"
    [=[dpkg --compare-versions "$version" ge "$declared"]=]
    [=[dpkg --compare-versions "$version" lt '3~']=]
    "require_minimum gpg 2.4.6" "require_minimum gpg-agent 2.4.6"
    "require_minimum libgpgme11t64 1.24.2-3+deb13u1"
    "require_minimum libgpgme45 2.3.1-1")
  assert_contains("${debian_tests_smoke}" "${required}" "Installed Debian OpenPGP split")
endforeach()

read_file("${PROJECT_ROOT}/.github/workflows/debian-derivatives.yml" debian_workflow)
foreach(suite IN ITEMS stable testing)
  string(REGEX MATCH "id: debian-${suite}-openpgp\n[^\n]+\n[^\n]+\n[^\n]+\n[^\n]+"
    openpgp_job "${debian_workflow}")
  foreach(required IN ITEMS "image: debian:${suite}" "pinned: debian:${suite}@sha256:"
      [=[profiles: "pkg.i2pd.mail pkg.i2pd.openpgp"]=] [=[autopkgtest: "1"]=])
    assert_contains("${openpgp_job}" "${required}" "Manual Debian ${suite} OpenPGP build")
  endforeach()
endforeach()
foreach(required IN ITEMS
    "lifecycle_packages+=(i2pd-mail-openpgp)"
    "client profiles do not match the requested matrix job"
    "debian-stable-openpgp:libgpgme45 | debian-testing-openpgp:libgpgme11t64"
    "DEB_BUILD_PROFILES=pkg.i2pd.openpgp"
    "OpenPGP without mail was accepted"
    [=[check_mail "$TREE"]=]
    "cases=(test-mail-pgp-mime test-mail-workspace)"
    "cases+=(test-mail-pgp-worker test-mail-openpgp)"
    "mail workspace fixture does not match the requested profile"
    "libgpgme-dev \"$runtime\" gpg gpg-agent gpgconf"
    "-DI2PD_HAVE_GPGME_IMPORT=1"
    "setpriv --reuid=nobody --regid=nogroup --clear-groups --no-new-privs"
    [=[HOME="$fixture_dir/home" "$fixture_dir/$name" </dev/null >/dev/null 2>&1]=]
    [=["$status" -eq 0 ] || fail "$name failed or skipped]=])
  assert_contains("${debian_derivative_script}" "${required}" "Unprivileged Debian OpenPGP tests")
endforeach()
