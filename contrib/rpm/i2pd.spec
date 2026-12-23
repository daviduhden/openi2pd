# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: i2pd.spec.
#
# Fedora RPM spec for openi2pd: CMake/Ninja build, router, TUI, native
# tools and i2pdctl, SELinux policy module, documentation, packaged
# configuration, systemd sysusers/tmpfiles policy and service scripts.
#

%global _cmake_generator Ninja
%global _vpath_srcdir build
%global selinuxtype targeted
%global modulename openi2pd

Name:          i2pd
Version:       4.1.0
Release:       1%{?dist}
Summary:       C++ daemon for accessing the I2P network
Conflicts:     i2pd-git

License:       BSD-3-Clause
URL:           https://github.com/daviduhden/openi2pd
Source0:       https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz
Source1:       source.sha256

BuildRequires: gcc-c++ >= 13
BuildRequires: cmake >= 3.24
BuildRequires: ninja-build
BuildRequires: zlib-devel >= 1.2.11
BuildRequires: boost-devel >= 1.81
# Fedora packages the compiled Boost.JSON/URL libraries separately.
%if 0%{?fedora}
BuildRequires: boost-json
BuildRequires: boost-url
%endif
BuildRequires: openssl-devel >= 3.0.2
BuildRequires: miniupnpc-devel >= 2.2.6
BuildRequires: ncurses-devel
BuildRequires: systemd-rpm-macros
BuildRequires: perl-generators
BuildRequires: perl-interpreter
BuildRequires: git-core >= 2.28
BuildRequires: checkpolicy
BuildRequires: selinux-policy-devel
BuildRequires: make
BuildRequires: gawk
BuildRequires: m4
BuildRequires: bzip2

Requires: systemd
Requires: logrotate
Recommends: ca-certificates
Suggests: %{name}-tui
# Pull the policy module only on hosts that already ship the SELinux
# policy store; containers and non-SELinux systems stay policy-free.
Requires: (%{name}-selinux if selinux-policy-%{selinuxtype})


%description
C++ implementation of I2P.

This package contains the router daemon, default configuration and
read-only certificates, the systemd unit with sysusers/tmpfiles policy,
the logrotate fragment, the router manual page, README and changelog.


%package tui
Summary:       ncurses TUI for the openi2pd router
Requires: %{name} = %{version}-%{release}

%description tui
Terminal user interface for monitoring and controlling the openi2pd
router over its local IPC channel. This package contains the TUI binary,
manual page, desktop entry and hicolor icons; it does not install a
service or a second router.


%package tools
Summary:       Auxiliary tools and i2pdctl for openi2pd
Requires: perl
Recommends: openssl

%description tools
Native auxiliary tools for working with I2P keys, destinations,
RouterInfo files, families and base64 data, plus the Perl i2pdctl
I2PControl client. The tools do not depend on the router package; the
Perl client can use IO::Socket::SSL or the openssl command for its
HTTPS fallback.


%package selinux
Summary:       SELinux policy for openi2pd
BuildArch:     noarch
Requires: %{name} = %{version}-%{release}
Requires: selinux-policy-%{selinuxtype}
Requires(pre): policycoreutils
Requires(post): policycoreutils
Requires(posttrans): policycoreutils
Requires(postun): policycoreutils
%{?selinux_requires}

%description selinux
SELinux targeted policy module for the openi2pd router. The module is
installed and reloaded by the distribution SELinux policy macros and is
only required automatically when selinux-policy-%{selinuxtype} is
present.


%package doc
Summary:       Documentation and branding for openi2pd
BuildArch:     noarch

%description doc
Filtered project documentation and branding assets installed by CMake.
This package does not depend on the router daemon.


%prep
(cd "%{_sourcedir}" && sha256sum -c "%{SOURCE1}")
%autosetup -n openi2pd-%{version}


%build
%cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_INSTALL_PREFIX=%{_prefix} \
  -DCMAKE_INSTALL_SYSCONFDIR=%{_sysconfdir} \
  -DCMAKE_INSTALL_LOCALSTATEDIR=%{_localstatedir} \
  -DWITH_LIBRARY=OFF \
  -DWITH_STATIC=OFF \
  -DWITH_UPNP=ON \
  -DWITH_TORRENTS=ON \
  -DI2PD_BUILD_TUI=ON \
  -DI2PD_BUILD_TOOLS=ON \
  -DI2PD_INSTALL_DOCS=ON \
  -DI2PD_INSTALL_CONFIG=ON \
  -DI2PD_SERVICE_MANAGER=systemd \
  -DBUILD_TESTING=ON \
  -DI2PD_REQUIRE_PERL=ON
%cmake_build
make -C contrib/selinux -f /usr/share/selinux/devel/Makefile \
  NAME=%{selinuxtype} %{modulename}.pp


%install
%cmake_install

# Keep licences in /usr/share/licenses instead of duplicating CMake's
# docdir copies; the tools attribution moves to the tools subpackage.
rm -f %{buildroot}%{_docdir}/%{name}/LICENSE \
      %{buildroot}%{_docdir}/%{name}/NOTICE \
      %{buildroot}%{_docdir}/%{name}/LICENSE.i2pd-tools
install -d %{buildroot}%{_licensedir}/%{name}
install -m 0644 LICENSE %{buildroot}%{_licensedir}/%{name}/LICENSE
install -m 0644 NOTICE %{buildroot}%{_licensedir}/%{name}/NOTICE
install -D -m 0644 LICENSE %{buildroot}%{_licensedir}/%{name}-tui/LICENSE
install -D -m 0644 tools/LICENSE %{buildroot}%{_licensedir}/%{name}-tools/LICENSE
install -D -m 0644 LICENSE %{buildroot}%{_licensedir}/%{name}-selinux/LICENSE
install -D -m 0644 docs/LICENSE %{buildroot}%{_licensedir}/%{name}-doc/LICENSE
install -D -m 0644 docs/packaging/SELINUX.md %{buildroot}%{_docdir}/%{name}/SELINUX.md
install -D -m 0644 tools/README.md %{buildroot}%{_docdir}/%{name}/README.i2pd-tools
install -D -m 0644 contrib/i2pd.logrotate %{buildroot}%{_sysconfdir}/logrotate.d/i2pd

# Fedora's Perl packaging expects the system interpreter path in scripts.
sed -i '1s|^#!/usr/bin/env perl$|#!/usr/bin/perl|' \
  %{buildroot}%{_bindir}/i2pdctl

install -D -m 0644 contrib/selinux/%{modulename}.if \
  %{buildroot}%{_datadir}/selinux/devel/include/distributed/%{modulename}.if
bzip2 -9 contrib/selinux/%{modulename}.pp
install -D -m 0644 contrib/selinux/%{modulename}.pp.bz2 \
  %{buildroot}%{_datadir}/selinux/packages/%{selinuxtype}/%{modulename}.pp.bz2


%check
%ctest --output-on-failure --timeout 300 -L unit


%post
%systemd_post i2pd.service
%tmpfiles_create %{_tmpfilesdir}/openi2pd.conf


%preun
%systemd_preun i2pd.service


%postun
%systemd_postun_with_restart i2pd.service


%pre selinux
%selinux_relabel_pre -s %{selinuxtype}


%post selinux
%selinux_modules_install -s %{selinuxtype} %{_datadir}/selinux/packages/%{selinuxtype}/%{modulename}.pp.bz2


%posttrans selinux
%selinux_relabel_post -s %{selinuxtype}


%postun selinux
if [ $1 -eq 0 ]; then
    %selinux_modules_uninstall -s %{selinuxtype} %{modulename}
fi


%files
%dir %{_licensedir}/%{name}
%license %{_licensedir}/%{name}/LICENSE
%license %{_licensedir}/%{name}/NOTICE
%{_bindir}/i2pd
%dir %{_sysconfdir}/i2pd
%config(noreplace) %{_sysconfdir}/i2pd/i2pd.conf
%config(noreplace) %{_sysconfdir}/i2pd/tunnels.conf
%config(noreplace) %{_sysconfdir}/i2pd/subscriptions.txt
%dir %{_sysconfdir}/i2pd/tunnels.conf.d
%config(noreplace) %{_sysconfdir}/i2pd/tunnels.conf.d/*.conf
%{_sysconfdir}/i2pd/tunnels.conf.d/README
%config(noreplace) %{_sysconfdir}/logrotate.d/i2pd
%{_unitdir}/i2pd.service
%{_sysusersdir}/openi2pd.conf
%{_tmpfilesdir}/openi2pd.conf
%{_mandir}/man1/i2pd.1*
%dir %{_datadir}/i2pd
%dir %{_datadir}/i2pd/certificates
%{_datadir}/i2pd/certificates/family
%{_datadir}/i2pd/certificates/reseed
%dir %{_docdir}/%{name}
%{_docdir}/%{name}/README.md
%{_docdir}/%{name}/changelog


%files tui
%{_bindir}/i2pd-tui
%{_mandir}/man1/i2pd-tui.1*
%{_datadir}/applications/openi2pd.desktop
%{_datadir}/icons/hicolor/scalable/apps/openi2pd.svg
%{_datadir}/icons/hicolor/256x256/apps/openi2pd.png
%dir %{_licensedir}/%{name}-tui
%license %{_licensedir}/%{name}-tui/LICENSE


%files tools
%{_bindir}/autoconf_i2pd
%{_bindir}/b33address
%{_bindir}/b33offlinekeys
%{_bindir}/famtool
%{_bindir}/i2pbase64
%{_bindir}/keygen
%{_bindir}/keyinfo
%{_bindir}/offlinekeys
%{_bindir}/regaddr
%{_bindir}/regaddr_3ld
%{_bindir}/regaddralias
%{_bindir}/routerinfo
%{_bindir}/vain
%{_bindir}/verifyhost
%{_bindir}/x25519
%{_bindir}/i2pdctl
%{_mandir}/man1/i2pdctl.1*
%{_mandir}/man1/openi2pd-tools.1*
%{_mandir}/man1/autoconf_i2pd.1*
%{_mandir}/man1/b33address.1*
%{_mandir}/man1/b33offlinekeys.1*
%{_mandir}/man1/famtool.1*
%{_mandir}/man1/i2pbase64.1*
%{_mandir}/man1/keygen.1*
%{_mandir}/man1/keyinfo.1*
%{_mandir}/man1/offlinekeys.1*
%{_mandir}/man1/regaddr.1*
%{_mandir}/man1/regaddr_3ld.1*
%{_mandir}/man1/regaddralias.1*
%{_mandir}/man1/routerinfo.1*
%{_mandir}/man1/vain.1*
%{_mandir}/man1/verifyhost.1*
%{_mandir}/man1/x25519.1*
%{_docdir}/%{name}/README.i2pd-tools
%dir %{_licensedir}/%{name}-tools
%license %{_licensedir}/%{name}-tools/LICENSE


%files selinux
%{_datadir}/selinux/packages/%{selinuxtype}/%{modulename}.pp.bz2
%{_datadir}/selinux/devel/include/distributed/%{modulename}.if
%ghost %{_sharedstatedir}/selinux/%{selinuxtype}/active/modules/200/%{modulename}
%{_docdir}/%{name}/SELINUX.md
%dir %{_licensedir}/%{name}-selinux
%license %{_licensedir}/%{name}-selinux/LICENSE


%files doc
%dir %{_docdir}/%{name}/assets
%{_docdir}/%{name}/docs
%{_docdir}/%{name}/assets/branding
%dir %{_licensedir}/%{name}-doc
%license %{_licensedir}/%{name}-doc/LICENSE


%changelog
* Wed Dec 23 2026 openi2pd maintainers <daviduhden@users.noreply.github.com> - 4.1.0-1
- Modernize Fedora RPM packaging for Fedora 44/45/Rawhide and Atomic:
  source checksum verification, CMake macros, split TUI/tools/SELinux/doc
  subpackages, sysusers/tmpfiles policy and no packaged /var directories.
- Hardening and stability release with IPC, build and Android improvements.
- Upgrade-compatible with existing configuration, data and service paths.

* Mon Dec 21 2026 openi2pd maintainers <daviduhden@users.noreply.github.com> - 4.0.0-1
- First stable openi2pd release.
- C++23 native router, TUI, I2PSnark, tools and Android application.
- Multithreaded worker isolation, OpenSSL/LibreSSL support and CMake build.

* Sat Oct 17 2026 openi2pd maintainers <daviduhden@users.noreply.github.com> - 2.61.0-2
- openi2pd fork: C++23, CMake/Ninja, POSIX make, ncurses TUI.
- Removed the HTTP administrative console.
- Integrated i2pd-tools and i2pd_docs_en.

* Mon Jul 20 2026 orignal <orignal@i2pmail.org> - 2.61.0
- update to 2.61.0

* Mon Apr 20 2026 orignal <orignal@i2pmail.org> - 2.60.0
- update to 2.60.0

* Mon Feb 09 2026 orignal <orignal@i2pmail.org> - 2.59.0
- update to 2.59.0

* Mon Sep 08 2025 orignal <orignal@i2pmail.org> - 2.58.0
- update to 2.58.0

* Mon Jun 02 2025 orignal <orignal@i2pmail.org> - 2.57.0
- update to 2.57.0

* Tue Feb 11 2025 orignal <orignal@i2pmail.org> - 2.56.0
- update to 2.56.0

* Mon Dec 30 2024 orignal <orignal@i2pmail.org> - 2.55.0
- update to 2.55.0

* Sun Oct 6 2024 orignal <orignal@i2pmail.org> - 2.54.0
- update to 2.54.0

* Tue Jul 30 2024 orignal <orignal@i2pmail.org> - 2.53.1
- update to 2.53.1

* Fri Jul 19 2024 orignal <orignal@i2pmail.org> - 2.53.0
- update to 2.53.0

* Sun May 12 2024 orignal <orignal@i2pmail.org> - 2.52.0
- update to 2.52.0

* Sat Apr 06 2024 orignal <orignal@i2pmail.org> - 2.51.0
- update to 2.51.0

* Sat Jan 06 2024 orignal <orignal@i2pmail.org> - 2.50.2
- update to 2.50.2

* Sat Dec 23 2023 r4sas <r4sas@i2pmail.org> - 2.50.1
- update to 2.50.1

* Mon Dec 18 2023 orignal <orignal@i2pmail.org> - 2.50.0
- update to 2.50.0

* Mon Sep 18 2023 orignal <orignal@i2pmail.org> - 2.49.0
- update to 2.49.0

* Mon Jun 12 2023 orignal <orignal@i2pmail.org> - 2.48.0
- update to 2.48.0

* Sat Mar 11 2023 orignal <orignal@i2pmail.org> - 2.47.0
- update to 2.47.0

* Mon Feb 20 2023 r4sas <r4sas@i2pmail.org> - 2.46.1
- update to 2.46.1

* Wed Feb 15 2023 orignal <orignal@i2pmail.org> - 2.46.0
- update to 2.46.0

* Wed Jan 11 2023 orignal <orignal@i2pmail.org> - 2.45.1
- update to 2.45.1

* Tue Jan 3 2023 orignal <orignal@i2pmail.org> - 2.45.0
- update to 2.45.0

* Sun Nov 20 2022 orignal <orignal@i2pmail.org> - 2.44.0
- update to 2.44.0

* Mon Aug 22 2022 orignal <orignal@i2pmail.org> - 2.43.0
- update to 2.43.0

* Tue May 24 2022 r4sas <r4sas@i2pmail.org> - 2.42.1
- update to 2.42.1

* Sun May 22 2022 orignal <orignal@i2pmail.org> - 2.42.0
- update to 2.42.0

* Sun Feb 20 2022 r4sas <r4sas@i2pmail.org> - 2.41.0
- update to 2.41.0

* Mon Nov 29 2021 orignal <i2porignal@yandex.ru> - 2.40.0
- update to 2.40.0

* Tue Aug 24 2021 r4sas <r4sas@i2pmail.org> - 2.39.0-2
- changed if statements to cover fedora 35

* Mon Aug 23 2021 orignal <i2porignal@yandex.ru> - 2.39.0
- update to 2.39.0
- fixed build on fedora 36

* Mon May 17 2021 orignal <i2porignal@yandex.ru> - 2.38.0
- update to 2.38.0

* Mon Mar 15 2021 orignal <i2porignal@yandex.ru> - 2.37.0
- update to 2.37.0

* Mon Feb 15 2021 orignal <i2porignal@yandex.ru> - 2.36.0
- update to 2.36.0

* Mon Nov 30 2020 orignal <i2porignal@yandex.ru> - 2.35.0
- update to 2.35.0

* Tue Oct 27 2020 orignal <i2porignal@yandex.ru> - 2.34.0
- update to 2.34.0

* Mon Aug 24 2020 orignal <i2porignal@yandex.ru> - 2.33.0
- update to 2.33.0

* Tue Jun 02 2020 r4sas <r4sas@i2pmail.org> - 2.32.1
- update to 2.32.1

* Mon May 25 2020 r4sas <r4sas@i2pmail.org> - 2.32.0
- update to 2.32.0
- updated systemd service file (#1394)

* Thu May 7 2020 Anatolii Vorona <vorona.tolik@gmail.com> - 2.31.0-3
- added RPM logrotate config

* Fri Apr 10 2020 orignal <i2porignal@yandex.ru> - 2.31.0
- update to 2.31.0

* Tue Feb 25 2020 orignal <i2porignal@yandex.ru> - 2.30.0
- update to 2.30.0

* Mon Oct 21 2019 orignal <i2porignal@yandex.ru> - 2.29.0
- update to 2.29.0

* Tue Aug 27 2019 orignal <i2porignal@yandex.ru> - 2.28.0
- update to 2.28.0

* Wed Jul 3 2019 orignal <i2porignal@yandex.ru> - 2.27.0
- update to 2.27.0

* Fri Jun 7 2019 orignal <i2porignal@yandex.ru> - 2.26.0
- update to 2.26.0

* Thu May 9 2019 orignal <i2porignal@yandex.ru> - 2.25.0
- update to 2.25.0

* Thu Mar 21 2019 orignal <i2porignal@yandex.ru> - 2.24.0
- update to 2.24.0

* Mon Jan 21 2019 orignal <i2porignal@yandex.ru> - 2.23.0
- update to 2.23.0

* Fri Nov 09 2018 r4sas <r4sas@i2pmail.org> - 2.22.0
- update to 2.22.0
- add support of tunnelsdir option

* Mon Oct 22 2018 orignal <i2porignal@yandex.ru> - 2.21.1
- update to 2.21.1

* Thu Oct 4 2018 orignal <i2porignal@yandex.ru> - 2.21.0
- update to 2.21.0

* Thu Aug 23 2018 orignal <i2porignal@yandex.ru> - 2.20.0
- update to 2.20.0

* Tue Jun 26 2018 orignal <i2porignal@yandex.ru> - 2.19.0
- update to 2.19.0

* Mon Feb 05 2018 r4sas <r4sas@i2pmail.org> - 2.18.0-2
- Fixed blocking system shutdown for 10 minutes (#1089)

* Thu Feb 01 2018 r4sas <r4sas@i2pmail.org> - 2.18.0-1
- Added to conflicts i2pd-git package
- Fixed release versioning
- Fixed paths with double slashes

* Tue Jan 30 2018 orignal <i2porignal@yandex.ru> - 2.18.0
- update to 2.18.0

* Sat Jan 27 2018 l-n-s <supervillain@riseup.net> - 2.17.0-1
- Added certificates and default configuration files
- Merge i2pd with i2pd-systemd package
- Fixed package changelogs to comply with guidelines

* Mon Dec 04 2017 orignal <i2porignal@yandex.ru> - 2.17.0
- update to 2.17.0

* Mon Nov 13 2017 orignal <i2porignal@yandex.ru> - 2.16.0
- update to 2.16.0

* Thu Aug 17 2017 orignal <i2porignal@yandex.ru> - 2.15.0
- update to 2.15.0

* Thu Jun 01 2017 orignal <i2porignal@yandex.ru> - 2.14.0
- update to 2.14.0

* Thu Apr 06 2017 orignal <i2porignal@yandex.ru> - 2.13.0
- update to 2.13.0

* Tue Feb 14 2017 orignal <i2porignal@yandex.ru> - 2.12.0
- update to 2.12.0

* Mon Dec 19 2016 orignal <i2porignal@yandex.ru> - 2.11.0
- update to 2.11.0

* Thu Oct 20 2016 Anatolii Vorona <vorona.tolik@gmail.com> - 2.10.0-3
- add support C7
- move rpm-related files to contrib folder

* Sun Oct 16 2016 Oleg Girko <ol@infoserver.lv> - 2.10.0-1
- update to 2.10.0

* Sun Aug 14 2016 Oleg Girko <ol@infoserver.lv> - 2.9.0-1
- update to 2.9.0

* Sun Aug 07 2016 Oleg Girko <ol@infoserver.lv> - 2.8.0-2
- rename daemon subpackage to systemd

* Sat Aug 06 2016 Oleg Girko <ol@infoserver.lv> - 2.8.0-1
- update to 2.8.0
- remove wrong rpath from i2pd binary
- add daemon subpackage with systemd unit file

* Sat May 21 2016 Oleg Girko <ol@infoserver.lv> - 2.7.0-1
- update to 2.7.0

* Tue Apr 05 2016 Oleg Girko <ol@infoserver.lv> - 2.6.0-1
- update to 2.6.0

* Tue Jan 26 2016 Yaroslav Sidlovsky <zawertun@gmail.com> - 2.3.0-1
- initial package for version 2.3.0
