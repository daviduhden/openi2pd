# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: i2pd.spec.
#
# Fedora RPM spec for the prebuilt static musl i2pd binary. The inputs
# come from contrib/static/package.sh: Source0 is the binary under the
# target architecture name and %{srcdir} points at the source tree. Only
# the daemon, configuration, certificates, man page, systemd sysusers/
# tmpfiles policy, logrotate fragment and licenses are packaged.
#

%global debug_package %{nil}

Name:           i2pd
Version:        %{ver}
Release:        %{rel}
Summary:        openi2pd I2P router written in C++ (static build)
License:        BSD-3-Clause AND Apache-2.0 AND BSL-1.0 AND Zlib AND MIT AND GPL-3.0-or-later WITH GCC-exception-3.1
URL:            https://github.com/daviduhden/openi2pd
Source0:        i2pd-%{_target_cpu}

BuildRequires: systemd-rpm-macros

Requires: systemd
%{?systemd_requires}
Requires: logrotate
Recommends: ca-certificates

%description
openi2pd is an I2P router written in C++. This fully static binary (musl,
bundled OpenSSL, Boost, zlib and miniupnpc) does not depend on the
distribution release.

%prep
%build

%install
S=%{srcdir}
install -D -m 0755 %{SOURCE0} %{buildroot}%{_bindir}/i2pd
install -d -m 0755 %{buildroot}%{_datadir}/i2pd
install -D -m 0644 "$S/contrib/i2pd.conf" \
  %{buildroot}%{_sysconfdir}/i2pd/i2pd.conf
install -D -m 0644 "$S/contrib/subscriptions.txt" \
  %{buildroot}%{_sysconfdir}/i2pd/subscriptions.txt
install -D -m 0644 "$S/contrib/tunnels.conf" \
  %{buildroot}%{_sysconfdir}/i2pd/tunnels.conf
install -D -m 0644 "$S/contrib/tunnels.d/README" \
  %{buildroot}%{_sysconfdir}/i2pd/tunnels.conf.d/README
install -D -m 0644 "$S/contrib/i2pd.logrotate" \
  %{buildroot}%{_sysconfdir}/logrotate.d/i2pd
install -D -m 0644 "$S/contrib/i2pd.service" \
  %{buildroot}%{_unitdir}/i2pd.service
install -D -m 0644 "$S/contrib/sysusers.d/i2pd.conf" \
  %{buildroot}%{_sysusersdir}/i2pd.conf
install -D -m 0644 "$S/contrib/tmpfiles.d/i2pd.conf" \
  %{buildroot}%{_tmpfilesdir}/i2pd.conf
install -D -m 0644 "$S/man/i2pd.1" \
  %{buildroot}%{_mandir}/man1/i2pd.1
install -D -m 0644 "$S/LICENSE" %{buildroot}%{_licensedir}/i2pd/LICENSE
install -D -m 0644 "$S/NOTICE" %{buildroot}%{_licensedir}/i2pd/NOTICE
install -D -m 0644 "$S/contrib/static/BUNDLED-NOTICES" \
  %{buildroot}%{_licensedir}/i2pd/BUNDLED-NOTICES
install -D -m 0644 "$S/ChangeLog" %{buildroot}%{_docdir}/i2pd/ChangeLog
install -D -m 0644 "$S/README.md" %{buildroot}%{_docdir}/i2pd/README.md
cp -r "$S/contrib/certificates" \
  %{buildroot}%{_datadir}/i2pd/certificates

%post
%systemd_post i2pd.service
%tmpfiles_create i2pd.conf

%preun
%systemd_preun i2pd.service

%postun
%systemd_postun_with_restart i2pd.service

%files
%dir %{_licensedir}/i2pd
%license %{_licensedir}/i2pd/LICENSE
%license %{_licensedir}/i2pd/NOTICE
%license %{_licensedir}/i2pd/BUNDLED-NOTICES
%dir %{_docdir}/i2pd
%{_docdir}/i2pd/ChangeLog
%{_docdir}/i2pd/README.md
%{_bindir}/i2pd
%dir %{_sysconfdir}/i2pd
%config(noreplace) %{_sysconfdir}/i2pd/i2pd.conf
%config(noreplace) %{_sysconfdir}/i2pd/tunnels.conf
%config(noreplace) %{_sysconfdir}/i2pd/subscriptions.txt
%dir %{_sysconfdir}/i2pd/tunnels.conf.d
%config(noreplace) %{_sysconfdir}/i2pd/tunnels.conf.d/README
%config(noreplace) %{_sysconfdir}/logrotate.d/i2pd
%{_unitdir}/i2pd.service
%{_sysusersdir}/i2pd.conf
%{_tmpfilesdir}/i2pd.conf
%{_mandir}/man1/i2pd.1*
%dir %{_datadir}/i2pd
%dir %{_datadir}/i2pd/certificates
%{_datadir}/i2pd/certificates/family
%{_datadir}/i2pd/certificates/reseed

%changelog
* Wed Dec 23 2026 openi2pd maintainers <daviduhden@users.noreply.github.com> - %{ver}-%{rel}
- Maintain prebuilt static musl RPM packaging for local/distribution use;
  it is not a source-build Fedora submission.
