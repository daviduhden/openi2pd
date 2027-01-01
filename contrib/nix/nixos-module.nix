# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# OpenI2Pd: NixOS module template.
#
# Defines services.openi2pd while preserving the i2pd.service unit name,
# i2pd account, configuration paths and runtime paths. The service is
# disabled by default and is never enabled or started by installing the
# package. The package owns only Nix store paths; configuration and state
# live under /etc/i2pd, /var/lib/i2pd, /run/i2pd and /var/log/i2pd.
#
{ config, lib, pkgs, ... }:

let
  cfg = config.services.openi2pd;
in
{
  options.services.openi2pd = {
    enable = lib.mkEnableOption "the OpenI2Pd I2P router";

    package = lib.mkOption {
      type = lib.types.package;
      default = pkgs.openi2pd;
      defaultText = lib.literalExpression "pkgs.openi2pd";
      description = "OpenI2Pd package built from the local Nix template.";
    };
  };

  config = lib.mkIf cfg.enable {
    users.groups.i2pd = { };

    users.users.i2pd = {
      isSystemUser = true;
      group = "i2pd";
      home = "/var/lib/i2pd";
      createHome = false;
      shell = "${pkgs.shadow}/bin/nologin";
      description = "OpenI2Pd router";
    };

    systemd.services.i2pd = {
      description = "OpenI2Pd I2P router";
      documentation = [ "man:i2pd(1)" ];
      wantedBy = [ "multi-user.target" ];
      wants = [ "network-online.target" ];
      after = [ "network-online.target" ];
      startLimitIntervalSec = 300;
      startLimitBurst = 5;

      # Opt into the canonical packaged restart contract with the two
      # matching exit-status directives below.
      environment.OPENI2PD_RESTART = "systemd-v1";

      serviceConfig = {
        Type = "exec";
        User = "i2pd";
        Group = "i2pd";
        WorkingDirectory = "/var/lib/i2pd";
        StateDirectory = "i2pd";
        StateDirectoryMode = "0700";
        RuntimeDirectory = "i2pd";
        RuntimeDirectoryMode = "0700";
        LogsDirectory = "i2pd";
        LogsDirectoryMode = "0700";
        UMask = "0077";
        ExecStart = lib.concatStringsSep " " [
          "${cfg.package}/bin/i2pd"
          "--conf=/etc/i2pd/i2pd.conf"
          "--tunconf=/etc/i2pd/tunnels.conf"
          "--tunnelsdir=/etc/i2pd/tunnels.conf.d"
          "--certsdir=${cfg.package}/share/i2pd/certificates"
          "--datadir=/var/lib/i2pd"
          "--pidfile=/run/i2pd/i2pd.pid"
          "--service"
          "--foreground"
          "--log=stdout"
        ];
        ExecReload = "${pkgs.coreutils}/bin/kill -HUP $MAINPID";
        KillSignal = "SIGINT";
        KillMode = "mixed";
        TimeoutStopSec = 660;
        SendSIGKILL = true;
        SuccessExitStatus = [ 75 ];
        RestartForceExitStatus = [ 75 ];
        Restart = "on-failure";
        RestartSec = 5;
        LimitNOFILE = 8192;
        NoNewPrivileges = true;
        RestrictAddressFamilies = [ "AF_UNIX" "AF_INET" "AF_INET6" "AF_NETLINK" ];
        ProtectKernelLogs = true;
        MemoryDenyWriteExecute = true;
        PrivateTmp = true;
        ProtectSystem = "strict";
        ProtectHome = true;
        ProtectControlGroups = true;
        ProtectKernelModules = true;
        ProtectKernelTunables = true;
        ProtectClock = true;
        ProtectHostname = true;
        RestrictNamespaces = true;
        RestrictRealtime = true;
        RestrictSUIDSGID = true;
        LockPersonality = true;
        SystemCallArchitectures = "native";
        CapabilityBoundingSet = "";
        ReadWritePaths = [ "/var/lib/i2pd" "/run/i2pd" ];
        StandardOutput = "journal";
        StandardError = "journal";
        SyslogIdentifier = "open-i2pd";
      };
    };
  };
}
