# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Homebrew formula.
#
# Linux-only Homebrew formula. Upstream CMake supports Linux, OpenBSD,
# Windows and Android; macOS (Apple Silicon and Intel) is not supported.
#

class Openi2pd < Formula
  desc "C++ I2P router with native TUI, BitTorrent client and tools"
  homepage "https://github.com/daviduhden/openi2pd"
  url "https://github.com/daviduhden/openi2pd/releases/download/v4.2.0/openi2pd-4.2.0-source.tar.gz"
  sha256 "23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1"
  license "BSD-3-Clause"

  livecheck do
    url :stable
    strategy :github_latest
  end

  depends_on "cmake" => :build
  depends_on "ninja" => :build
  depends_on "boost"
  depends_on :linux
  depends_on "miniupnpc"
  depends_on "ncurses"
  depends_on "openssl@4"
  depends_on "perl"
  depends_on "zlib-ng-compat"

  conflicts_with "i2pd",
                because: "both install the same i2pd binary and configuration paths"

  deny_network_access!

  def install
    boost = dep("boost")
    miniupnpc = dep("miniupnpc")
    ncurses = dep("ncurses")
    openssl = dep("openssl")
    zlib = dep("zlib-ng-compat")
    prefixes = [boost, miniupnpc, ncurses, openssl, zlib].map(&:opt_prefix)
    miniupnpc_library = miniupnpc.opt_lib/shared_library("libminiupnpc")

    args = [
      "-DCMAKE_BUILD_TYPE=Release",
      "-DCMAKE_SKIP_RPATH=ON",
      "-DCMAKE_PREFIX_PATH=#{prefixes.join(";")}",
      "-DBOOST_ROOT=#{boost.opt_prefix}",
      "-DOPENSSL_ROOT_DIR=#{openssl.opt_prefix}",
      "-DZLIB_ROOT=#{zlib.opt_prefix}",
      "-DMINIUPNPC_INCLUDE_DIR=#{miniupnpc.opt_include}",
      "-DMINIUPNPC_LIBRARY=#{miniupnpc_library}",
      "-DWITH_BINARY=ON",
      "-DWITH_LIBRARY=OFF",
      "-DWITH_UPNP=ON",
      "-DWITH_TORRENTS=ON",
      "-DI2PD_BUILD_TUI=ON",
      "-DI2PD_BUILD_TOOLS=ON",
      "-DI2PD_INSTALL_DOCS=OFF",
      "-DI2PD_INSTALL_CONFIG=OFF",
      "-DI2PD_SERVICE_MANAGER=none",
    ]

    # Keep the executable portable across Linux ARM runner models.
    # Homebrew supplies the dependency runpath through its linker shim.
    if Hardware::CPU.arm?
      ENV.runtime_cpu_detection
      args << "-DCMAKE_C_FLAGS=-march=armv8-a"
      args << "-DCMAKE_CXX_FLAGS=-march=armv8-a"
    end

    system "cmake", "-S", "build", "-B", "build", "-G", "Ninja",
           *args, *std_cmake_args
    system "cmake", "--build", "build"
    system "cmake", "--install", "build"

    # CMake installs only LICENSE.i2pd-tools into share/doc/i2pd when
    # documentation is disabled. Replace that partial directory with the
    # selected notices under Homebrew's doc path.
    rm_r prefix/"share/doc/i2pd" if (prefix/"share/doc/i2pd").exist?
    doc.install "LICENSE", "NOTICE", "README.md", "ChangeLog"
    doc.install "docs/LICENSE" => "LICENSE.docs"
    doc.install "tools/LICENSE" => "LICENSE.i2pd-tools"
    doc.install "tools/README.md" => "README.i2pd-tools"

    # Keep sample configuration and tunnel examples in pkgshare; the
    # post-install steps copy them into etc only when absent.
    pkgshare.install "contrib/i2pd.conf", "contrib/subscriptions.txt",
                     "contrib/tunnels.conf", "contrib/tunnels.d"

    # i2pdctl uses core Perl and an optional openssl s_client fallback.
    # Keep the script in libexec and wrap it with openssl on PATH.
    libexec.install bin/"i2pdctl"
    (bin/"i2pdctl").write_env_script(
      libexec/"i2pdctl",
      PATH: "#{openssl.opt_bin}:${PATH}",
    )
  end

  post_install_steps do
    mkdir_p "i2pd", base: :etc
    mkdir_p "i2pd/tunnels.conf.d", base: :etc
    mkdir_p "lib/i2pd", base: :var
    mkdir_p "log/i2pd", base: :var
    mkdir_p "run/i2pd", base: :var

    unless_path_exists "i2pd/i2pd.conf", base: :etc do
      copy "i2pd.conf", "i2pd/i2pd.conf",
           source_base: :pkgshare, target_base: :etc
    end
    unless_path_exists "i2pd/subscriptions.txt", base: :etc do
      copy "subscriptions.txt", "i2pd/subscriptions.txt",
           source_base: :pkgshare, target_base: :etc
    end
    unless_path_exists "i2pd/tunnels.conf", base: :etc do
      copy "tunnels.conf", "i2pd/tunnels.conf",
           source_base: :pkgshare, target_base: :etc
    end
    unless_path_exists "i2pd/tunnels.conf.d/README", base: :etc do
      copy "tunnels.d/README", "i2pd/tunnels.conf.d/README",
           source_base: :pkgshare, target_base: :etc
    end
    unless_path_exists "i2pd/tunnels.conf.d/IRC-Ilita.conf", base: :etc do
      copy "tunnels.d/IRC-Ilita.conf", "i2pd/tunnels.conf.d/IRC-Ilita.conf",
           source_base: :pkgshare, target_base: :etc
    end
    unless_path_exists "i2pd/tunnels.conf.d/IRC-Irc2P.conf", base: :etc do
      copy "tunnels.d/IRC-Irc2P.conf", "i2pd/tunnels.conf.d/IRC-Irc2P.conf",
           source_base: :pkgshare, target_base: :etc
    end

    # Non-recursive: upgrades must not chmod existing keys, netDb or
    # torrent files; only the shared runtime directories change.
    set_permissions ["lib/i2pd", "log/i2pd", "run/i2pd"], "0700",
                    base: :var, recursive: false
  end

  def caveats
    <<~EOS
      This formula supports Linux only. Upstream CMake does not support macOS
      (Apple Silicon or Intel); macOS support remains pending an upstream port.
      Use the upstream i2pd formula on macOS instead.

      brew services manages a normal user systemd unit under the installing
      user. It does not create a dedicated i2pd account, install sysusers or
      tmpfiles policy, apply the packaged systemd User=i2pd/KillMode=mixed/
      KillSignal=SIGINT settings, or provide SELinux/AppArmor policy. Do not
      run the router with sudo. The systemd stop_timeout is 660 seconds, but
      the full SIGINT drain of a packaged service is not guaranteed through
      `brew services stop` because that user unit does not set KillSignal or
      KillMode=mixed.

      Default configuration is copied to #{etc}/i2pd only when a file is
      absent. Persistent data, logs and the pid file remain under
      #{var}/lib/i2pd, #{var}/log/i2pd and #{var}/run/i2pd. Certificates are
      read from #{opt_prefix}/share/i2pd/certificates.

      Enabling privsep.log requires log = file or log = syslog; the default
      stdout logging used by this service cannot use the isolated log worker.
      User-level isolation also requires the configured worker account and
      policy that Homebrew does not provision.

      This formula conflicts with the upstream i2pd formula because both
      install the i2pd binary and configuration paths.
    EOS
  end

  service do
    run [
      opt_bin/"i2pd",
      "--conf=#{etc}/i2pd/i2pd.conf",
      "--tunconf=#{etc}/i2pd/tunnels.conf",
      "--tunnelsdir=#{etc}/i2pd/tunnels.conf.d",
      "--certsdir=#{opt_prefix}/share/i2pd/certificates",
      "--datadir=#{var}/lib/i2pd",
      "--pidfile=#{var}/run/i2pd/i2pd.pid",
      "--service",
      "--foreground",
    ]
    working_dir var/"lib/i2pd"
    keep_alive crashed: true
    restart_delay 5
    stop_timeout 660
    log_path var/"log/i2pd/i2pd.log"
    error_log_path var/"log/i2pd/i2pd.log"
    environment_variables PATH: std_service_path_env
  end

  test do
    assert_match "openi2pd version #{version}",
                 shell_output("#{bin}/i2pd --version")
    assert_match "i2pd-tui #{version}",
                 shell_output("#{bin}/i2pd-tui --version")
    assert_match "usage: i2pdctl", shell_output("#{bin}/i2pdctl --help")
    assert_match "Usage: keygen", shell_output("#{bin}/keygen --help")

    system bin/"keygen", testpath/"keys.dat"
    assert_path_exists testpath/"keys.dat"
    assert_match "Signature Type: ED25519-SHA512",
                 shell_output("#{bin}/keyinfo -v #{testpath}/keys.dat")

    (testpath/"plain.txt").write "openi2pd homebrew test\n"
    (testpath/"plain.b64").write shell_output(
      "#{bin}/i2pbase64 #{testpath}/plain.txt",
    )
    assert_equal "openi2pd homebrew test\n",
                 shell_output("#{bin}/i2pbase64 -d #{testpath}/plain.b64")
  end
end
