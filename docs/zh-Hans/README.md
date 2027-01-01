<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd 快速入门

[English](../user-guide/getting-started.md) · [Español](../es/README.md) · [Русский](../ru/README.md) · 简体中文

OpenI2Pd 让应用通过本机上的 I2P 路由器接入 I2P 网络。每个应用都需要单独配置。下文链接指向英文详细指南。

## 安装和启动

请按[安装指南](../user-guide/install.md)选择适合系统的 OpenI2Pd 软件包。如果终端客户端单独打包，请一并安装。确认设备能上网，系统时间准确。

如果已安装系统服务，请按[服务管理指南](../service-management.md)操作。在使用项目所提供的 systemd 单元的 Linux 系统上，运行 `sudo systemctl start i2pd.service`，再用 `systemctl status i2pd.service` 确认服务已启动。管理员可运行 `sudo -u i2pd i2pd-tui --service --lang zh-Hans` 打开控制台。

在 Linux 或 OpenBSD 上，如果没有运行系统服务，可用个人账户运行 `i2pd --foreground --log=stdout`。终端会显示启动日志。用同一账户打开另一个终端，运行 `i2pd-tui --lang zh-Hans`。在 Windows 上，用同一账户依次启动 `i2pd.exe` 和 `i2pd-tui.exe --lang zh-Hans`。请勿让两个正在运行的实例共用数据目录。

## 检查连接

在[终端界面](../user-guide/terminal-interface.md)中按 `1` 查看状态，按 `0` 查看连接，按 `3` 查看隧道。首次启动时，路由器需要一些时间下载其他路由器的信息。按 `?` 可查看帮助。

建立连接和隧道后，在浏览器中创建单独的用户配置，将 HTTP 代理地址设为 `127.0.0.1`，端口设为 `4444`。如果修改过 [i2pd.conf](../user-guide/configuration.md) 中的 `[httpproxy]` 部分，请使用修改后的地址和端口。打开一个可信的 `.i2p` 域名的 HTTP 网站。使用完毕后，恢复浏览器原来的代理设置。

按 `q` 退出控制台后，路由器仍会运行。要停止路由器，请在运行前台进程的终端按 `Ctrl+C`，或用 `sudo systemctl stop i2pd.service` 停止 systemd 服务。在 Windows 上，可在状态页按 `s`。正常关闭可能需要几分钟。

## Android 和文件下载

在 [Android](../user-guide/android.md) 10 及以上版本中，选择适合设备的 APK，核实来源、签名和校验和。完成初始设置后，在主面板启动路由器。可通过面板或系统通知查看状态。离开应用后，服务仍可能继续运行。

在 Android 上打开种子管理页面。在电脑上，先在 `tunnels.conf` 中[配置下载会话](../user-guide/torrents.md)，再重启路由器并按 `4`。在列表中按 `a` 添加磁力链接，按 `A` 输入绝对路径导入 `.torrent` 文件，按 `p` 暂停或恢复传输。文件仅通过 I2P 传输。下载期间，客户端可能会上传已校验的分片。

## 更改代理端口

将 `i2pd.conf` 备份到安全位置。在 `[httpproxy]` 部分选择空闲端口，例如 `port = 4445`，保留 `address = 127.0.0.1`。重启路由器，然后修改浏览器的代理端口。如果路由器启动失败，请恢复配置文件，并将浏览器的端口改回原值。

## 保留下载的文件

在 Android 上，请为下载选择专用文件夹。更换文件夹后，已有文件仍留在原处。在电脑的终端界面中，按 `d` 可移除种子并保留文件。按 `D` 则会请求同时删除文件。

## 故障排查

- 如果控制台无法连接，请检查账户和数据目录。使用服务的默认目录时，请加上 `--service`。
- 如果没有隧道，请按 `6` 查看启动日志，检查系统时间和互联网连接。
- 如果下载停滞，请确认 I2P 中有可用的对等节点，磁盘有足够空间。在 Android 上，请重新授权访问原文件夹，保留已有数据。

请查阅[故障排查指南](../user-guide/troubleshooting.md)。分享日志前，请删除密钥和个人标识信息。
