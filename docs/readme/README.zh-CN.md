[English](../../README.md) | 简体中文 | [Español](README.es.md) | [Français](README.fr.md) | [Português (Brasil)](README.pt-BR.md) | [Deutsch](README.de.md) | [日本語](README.ja.md)

> 本文是英文 README 的翻译。如与英文版有出入，以英文 README 为准。欢迎通过 pull request 指正。

# Whyfy

一个用 [Blood](https://github.com/anomalyco/blood) 编写的 Wi-Fi 切换器，适用于
macOS、Linux 和 Windows。在 macOS 上驻留在菜单栏，在 Linux 和 Windows 上驻留在系统
托盘；它监视当前 Wi-Fi 连接，当信号变弱时切换到信号更强的已保存网络。连接断开时会
自动重新连接。

| 系统 | 安装方式 | 状态 |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew cask、curl 安装脚本，或从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载 DMG/ZIP | 稳定 |
| Linux x64 | 从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载 `.deb` 或 `.tar.gz` | 新增 |
| Windows 10 和 11 (x64) | 从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载 `.zip` | 实验性 |

Whyfy 是一个可在登录时启动的单一应用；没有需要另外运行或照看的守护进程。

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="Whyfy 弹出面板，显示当前网络及其信号、Auto switch 开关以及附近的已保存网络">
  </picture>
</p>

## 系统要求

### macOS

- macOS 15 或更高版本，运行于 Apple Silicon（在 macOS 27.2 上开发和测试）
- Blood 0.0.27 或更高版本，以及 Xcode Command Line Tools
- 本地代码签名身份，使 macOS 在重新构建后仍保留位置权限

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- x86-64 Linux，glibc 2.35 或更高版本，GLib 2.72 或更高版本
- GTK 3（3.24.33 或更高版本）、GIO、Cairo/Pango 和 libsystemd
- 由 NetworkManager 管理 Wi-Fi 适配器
- 可在 Ubuntu 22.04 和 24.04、Debian 12 和 13、Fedora 45 上运行

### Windows 10 和 11 (x64)

- 64 位 x64 上的 Windows 10 或 11
- 免费的 Microsoft Visual C++ Redistributable (x64)，链接见下方[安装](#windows-10-和-11-x64)

## 安装

### macOS (Apple Silicon)

使用 Homebrew。较新的 Homebrew 版本会要求你信任一次第三方 tap：

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

或者使用 curl 安装。此方式会下载最新的 GitHub release，校验其 SHA-256 校验和，将
`Whyfy.app` 安装到 `/Applications`（如果该目录不可写则安装到 `~/Applications`），
清除隔离标记，为 `whyfy` CLI 创建链接并打开应用：

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

安装脚本还接受 `WHYFY_VERSION=1.1.1` 来固定版本，以及 `WHYFY_NO_OPEN=1` 来跳过打开
应用。

或者从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载 DMG 或
ZIP，然后将 `Whyfy.app` 拖到 Applications 文件夹。构建目前使用本地证书签名，而非
经过公证；Homebrew cask 和 curl 安装脚本会替你清除隔离标记。手动下载时，首次运行
请右键点按 `Whyfy.app` 并选择 **Open**（打开）。

### Linux x64

从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载最新版本，并
先对照其 `.sha256` 文件校验。Ubuntu 和 Debian 使用
`whyfy_<version>_amd64.deb`；任何受支持的发行版（包括 Fedora）可使用
`whyfy-<version>-linux-x64.tar.gz`。Whyfy 使用 NetworkManager 读取和加入网络，并且
只加入 NetworkManager 中已保存的连接。

从 `.deb` 安装：

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

这会安装 `/usr/bin/whyfy`、一个桌面入口和文档。从应用菜单启动 Whyfy，或运行：

```sh
/usr/bin/whyfy
```

升级时，退出 Whyfy，下载新的 `.deb`，然后运行
`sudo apt install ./whyfy_<new-version>_amd64.deb`。卸载：

```sh
sudo apt remove whyfy
```

移除软件包会保留配置和日志。如果登录时启动处于开启状态，请在移除前将其关闭，或
删除 `~/.config/autostart/whyfy.desktop`；当 `/usr/bin/whyfy` 不存在时该入口会被
跳过，重新安装后则会恢复工作。

从 `.tar.gz` 安装：

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` 为当前用户安装到 `~/.local` 下，无需 root 权限。从应用菜单启动 Whyfy，
或运行：

```sh
~/.local/bin/whyfy
```

升级时，退出 Whyfy，解压新压缩包并再次运行 `./install.sh`。卸载时，退出 Whyfy，
然后在解压后的归档中运行 `./uninstall.sh`。`uninstall.sh` 会移除已安装文件和自启动
入口，并保留 `~/.config/whyfy` 和 `~/.local/state/whyfy`。这两个脚本都拒绝以 root
身份运行。

登录时启动可在弹出面板中切换，或使用：

```sh
whyfy --enable-login
whyfy --disable-login
```

对于 `.deb`，使用 `/usr/bin/whyfy --enable-login` 和
`/usr/bin/whyfy --disable-login`；对于 tarball，如果该目录不在 `PATH` 中，请使用
`~/.local/bin/whyfy`。自启动入口为 `~/.config/autostart/whyfy.desktop`。

配置从 `~/.config/whyfy/config.json` 读取（当 `XDG_CONFIG_HOME` 是绝对路径时，则从
`$XDG_CONFIG_HOME/whyfy/config.json` 读取）。日志写入
`~/.local/state/whyfy/logs/whyfy.log`（当 `XDG_STATE_HOME` 是绝对路径时，则写入
`$XDG_STATE_HOME/whyfy/logs/whyfy.log`）。示例配置位于 tarball 的
`~/.local/share/whyfy/config.example.json` 和 `.deb` 的
`/usr/share/doc/whyfy/config.example.json`：

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

对于 `.deb`，请改为运行
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json`。

托盘和桌面说明：

- 在 GNOME 上，托盘需要 AppIndicator 扩展（Ubuntu 自带）。根据这些桌面已公布的行为，
  在 GNOME 上单击会打开托盘菜单，双击会打开弹出面板；在 KDE 及类似桌面上，单击会
  打开弹出面板。这些点击行为是预期行为，并未在真实桌面会话中测试。
- 在 Wayland 上，弹出面板出现的位置由桌面决定。
- 如果保存的密码错误或缺失，桌面可能会询问密码。
- NetworkManager 将信号强度报告为 0–100 的质量值。Whyfy 将其映射到 -100 至 -40
  dBm，因此强于约 -40 dBm 的信号都会显示为 -40。
- 如果没有可用的托盘宿主，弹出面板会改为作为普通窗口打开。

### Windows 10 和 11 (x64)

从 [GitHub Releases](https://github.com/inuoshios/whyfy/releases) 下载
`whyfy-<version>-windows-x64.zip` 并先对照其 `.sha256` 文件校验。zip 包含
`whyfy.exe`、`readme.txt`、`config.example.json` 和 `LICENSE`。

Whyfy 需要免费的 Microsoft Visual C++ Redistributable (x64)。它不包含在 zip 中，
不过许多 Windows PC 已经安装。如果缺失，Windows 会显示错误
`VCRUNTIME140.dll was not found`，并且 `whyfy.exe` 无法启动。请从 Microsoft 官方
链接安装：

<https://aka.ms/vc14/vc_redist.x64.exe>

Windows 构建未进行代码签名。启动 `whyfy.exe` 时，Microsoft Defender SmartScreen
可能会显示 "Windows protected your PC"，或提示已阻止未识别的应用启动。点击
**More info**（更多信息），然后点击 **Run anyway**（仍要运行）。浏览器也可能警告
该文件不常被下载；只有当你从本项目的 GitHub Releases 下载时，才保留该文件。

解压整个文件夹并运行 `whyfy.exe`。通知区域会出现托盘图标（你可能需要点击时钟附近
的小箭头）。点击图标打开弹出面板，在其中可以开启或关闭 Auto switch、立即扫描、
重新连接、开启或关闭 Start at login、打开日志文件或退出。Whyfy 从不开启或关闭
Wi-Fi。

在 Windows 11 24H2 及更高版本上，Windows 可能会要求你允许位置访问，然后 Whyfy
才能读取 Wi-Fi 网络名称。如果弹出面板显示 Location 按钮，点击它并允许 Whyfy 访问
位置。

配置可选，位于 `%APPDATA%\Whyfy\config.json`。Whyfy 不会创建 `%APPDATA%\Whyfy`
文件夹；复制示例前请先创建它：

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

日志和运行状态保存在 `%LOCALAPPDATA%\Whyfy`；日志文件为
`%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`。弹出面板中的 Logs 按钮会打开该文件。

移除 Whyfy：

1. 从托盘图标打开弹出面板并关闭 Start at login。
2. 在弹出面板中点击 Quit。
3. 删除解压 Whyfy 的文件夹。
4. 可选：删除 `%APPDATA%\Whyfy` 和 `%LOCALAPPDATA%\Whyfy`。

Windows 设置中没有安装程序，也没有卸载条目。如果你开启了 Start at login，但未先
将其关闭就删除了应用，请删除
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `Whyfy`
值。

## Wi-Fi 不可用

在 Linux 和 Windows 上，当 Whyfy 找不到可用的 Wi-Fi 适配器，或 Wi-Fi 服务未运行时
（Linux 上是 NetworkManager，Windows 上是 WLAN AutoConfig），它会显示
**Wi-Fi unavailable**（Wi-Fi 不可用），其下显示 **No adapter or service**（无适配器
或服务）。Whyfy 不会猜测是哪一个。在此期间，Whyfy 不会扫描或重新连接，Auto switch
会暂停，并且 `whyfy --scan` 会失败并报错
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`。
请检查 Wi-Fi 适配器是否已启用，以及 NetworkManager 或 WLAN AutoConfig 服务是否正在
运行；Whyfy 会自行重新检测到无线网卡。这与 **Wi-Fi is off**（Wi-Fi 已关闭）不同，
后者表示存在无线网卡但已关闭。

## 校验下载文件

下载文件附有 `.sha256` 文件，其中包含 SHA-256 哈希和文件名。在运行或安装之前先
校验下载内容。如果哈希不匹配，请删除下载的文件并重新获取。

在 Linux 上，将下载文件及其 `.sha256` 文件放在同一文件夹中并运行：

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

在 macOS 上：

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

curl 安装脚本会替你执行这项检查。

在 Windows 上，可在 PowerShell 中运行：

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

或在 Command Prompt 中运行：

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

哈希必须与 `whyfy-<version>-windows-x64.zip.sha256` 的第一部分一致，忽略大小写和
空格。

## 从源码构建

### macOS

```sh
make cert       # 一次性：创建 "Whyfy Local Dev" 签名身份
make test       # 94 项测试；Mac 上运行 88 项，跳过 6 项 Linux 和 Windows 测试
make install    # 构建，安装到 ~/Applications，启用登录时启动，并启动应用
make package    # 构建 dist/：DMG、ZIP、校验和以及渲染好的 Homebrew cask
```

`make install` 会将应用放入 `~/Applications/Whyfy.app`，将 CLI 放入
`~/.local/bin/whyfy`，把 Whyfy 注册为登录项并打开它。如果 macOS 在首次启动时请求
位置访问权限，点击 **Allow**（允许）。如果 macOS 提示该登录项需要批准，请在
**System Settings → General → Login Items**（系统设置 → 通用 → 登录项）中批准。

其他目标：

| 目标 | 作用 |
|---|---|
| `make run` | 构建 `build/Whyfy.app` 并启动它（用于开发） |
| `make check` | `blood check` 和 `blood lint` |
| `make logs` | 跟踪 `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | 禁用登录时启动，退出应用，移除应用和 CLI；保留配置和日志 |
| `make package` | 在 `dist/` 下构建 DMG/ZIP 发布产物和 Homebrew cask |
| `make clean` | 移除 `build/` 和根目录下残留的二进制文件 |

### Linux x64

安装 Blood 0.0.27 或更高版本、Clang 16 或更高版本，以及 GTK 3 和 libsystemd 开发
头文件。在 Ubuntu 和 Debian 上：

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

`package.blood` 中的包含路径仅适用于 Debian 和 Ubuntu；在 Fedora 上构建会因
`glibconfig.h` 失败。在其他发行版上，请使用发布版 `.tar.gz`，或使用
`scripts/build-linux-release.sh` 构建；该脚本在 Ubuntu 22.04 容器中使用 Clang 18
构建（需要 Docker），因此生成的单一二进制文件既可运行于 Ubuntu 22.04 和 Debian 12，
也可运行于更新的发行版。在 Linux x86_64 上，
`scripts/package-linux.sh build/whyfy` 会在 `dist/linux/` 下构建 `.tar.gz`、`.deb`
及其 `.sha256` 文件。

### Windows x64

CI 使用固定的 Blood 0.0.27，在装有 Clang/LLVM、Visual Studio C++ 工具和 Windows SDK
的 Windows runner 上构建。安装 Blood 0.0.27 或更高版本及这些工具，然后在仓库根目录
运行：

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Windows 原生 C 测试使用以下命令运行：

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` 会将下载包打包为
`dist/whyfy-<version>-windows-x64.zip`，并附带其 `.sha256` 文件。

## 菜单栏

点击 `∞` 状态项（带小型信号格图标）打开 Whyfy 弹出面板。标题显示 `∞ −46`（当前
RSSI）、`∞ ?`（未连接或被阻止）或 `∞ off`（Wi-Fi 已关闭）。

弹出面板跟随系统的浅色或深色外观。它几乎是实心的，在微妙的玻璃质感之上覆盖一层随
主题着色的底色，使文字在任何窗口上都保持可读：

- **Current network card**（当前网络卡片）：带情绪圆点的 Wi-Fi 球体、网络名称、信号
  状态、安全性和 PHY 模式、大号 RSSI，以及 16 秒信号迷你折线图。信号较弱时颜色会
  从青色变为暖琥珀色。
- **Scan now / Reconnect tiles**（立即扫描 / 重新连接磁贴）：刷新附近网络，或立即
  加入允许的最强网络（即使 Auto switch 关闭也可用）。
- **Auto switch card**（自动切换卡片）：切换自动切换；其说明文字显示 Whyfy 当前在
  做什么（`watching saved networks`（监视已保存网络）、`switching to Home 5G`（正在切换到
  Home 5G）、`stronger network found`（发现更强网络）、`monitoring only`（仅监视））。
- **Saved nearby list**（附近已保存网络列表）：最近一次扫描中允许的三个最强网络，
  显示信号格、RSSI 和状态标签（`Connected`（已连接）、`Best`（最佳））。升级过程
  中，目标行会显示它强多少，以及正在确认还是正在加入。
- **Start at login pill**（登录时启动胶囊按钮）：切换登录项。
- **Logs button and Quit pill**（日志按钮和退出胶囊按钮）。
- **Permission card**（权限卡片）：当位置访问权限缺失或被拒绝时，会取代实时内容
  显示，并带有一个 **Open Location Settings…**（打开定位设置…）按钮。

短暂提示（加入结果、扫描结果、配置错误）会以小型胶囊形式显示在页脚上方。扫描和
加入从不阻塞弹出面板：加入过程会持续更新面板，且在第一次加入完成前不能开始第二次
加入。

## 切换原理

规则位于 `core.blood`，与操作系统无关。每次扫描产生一个观测结果；监视器返回
“什么也不做”或“加入这个 SSID”。

1. **Wi-Fi is off**（Wi-Fi 已关闭）：Whyfy 从不打开 Wi-Fi、不切换也不扫描。在重新
   打开 Wi-Fi 前，菜单会一直显示 Wi-Fi is off（Wi-Fi 已关闭）。
2. **Failed join backoff**（加入失败退避）：加入失败后等待 30 秒，每次失败翻倍，
   最长 5 分钟。退避期间暂停扫描；手动操作仍然有效。
3. **Disconnected**（已断开）：立即加入扫描中允许的最强网络。冷却时间不会延迟重新
   连接。
4. **Connected**（已连接）：仅在以下条件全部满足时升级：
   - 允许的最强网络是不同的 SSID；
   - 它在**相同的扫描尺度**上比当前网络至少好 `switch_threshold_dbm`：两个值都来自
     扫描，使用每个网络最强的 BSSID。实时接口读数处于不同尺度，绝不与扫描值比较。
     如果当前 SSID 不在扫描结果中（或只有 RSSI 0），则该次扫描既不会切换也不计作
     确认，任何待定候选都会重置；
   - 上次成功加入后的冷却时间已过；
   - 它在连续 `confirm_scans` 次扫描中都是允许的最强网络。

当**白名单**（whitelist）非空时，允许的网络即白名单，否则为你的**已保存系统网络**
（macOS 上已保存的网络、Linux 上 NetworkManager 的连接，或 Windows 上已保存的
Wi-Fi 配置文件）。RSSI 为 0 的条目、空名称和 `<redacted>` 名称永远不会成为候选。
重复的 SSID 会合并到其最强 BSSID。

已连接网络的 RSSI 在所有位置都显示为同一个值：菜单栏标题、主卡片、Saved nearby
中的对应行、迷你折线图历史以及 `whyfy --status`。当最新扫描包含当前网络时使用该次
扫描中当前网络的最强读数，否则回退到实时接口读数。当已连接的 SSID 或该数据来源
变化时，迷你折线图历史会重新开始，因此绝不会绘制混合尺度。

## 配置

可选文件：

| 系统 | 路径 |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json`（当 `XDG_CONFIG_HOME` 是绝对路径时为 `$XDG_CONFIG_HOME/whyfy/config.json`） |
| Windows | `%APPDATA%\Whyfy\config.json` |

在 Windows 上，Whyfy 不会创建 `%APPDATA%\Whyfy` 文件夹；复制
`config.example.json` 前请先创建它。Linux tarball 将示例安装到
`~/.local/share/whyfy/config.example.json`，`.deb` 安装到
`/usr/share/doc/whyfy/config.example.json`。

缺失的键使用下面的默认值。未知键会被忽略。无效值会被拒绝：Whyfy 会记录原因，在
菜单中显示 "Config error: using defaults"（配置错误：使用默认值）30 秒，并使用默认
值运行。

```json
{
  "scan_interval": "5s",
  "switch_threshold_dbm": 10,
  "cooldown_period": "5m",
  "whitelist": [],
  "confirm_scans": 3,
  "apple_provider": false
}
```

| 字段 | 默认值 | 有效值 | 含义 |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` 到 `1h`，或以数字表示的秒数 | 两次扫描之间的时间 |
| `switch_threshold_dbm` | `10` | 整数 `1`–`60` | 触发升级所需的最小 RSSI 增益 |
| `cooldown_period` | `"5m"` | `1s` 到 `24h`，或以数字表示的秒数 | 成功加入后再次升级前的等待时间 |
| `whitelist` | `[]` | 最多 64 个 SSID，每个 1–32 字节 | 只允许加入这些 SSID；为空表示使用已保存网络 |
| `confirm_scans` | `3` | 整数 `1`–`20` | 升级前需要连续更强的扫描次数 |
| `apple_provider` | `false` | 布尔值 | 为兼容旧配置而接受并忽略 |

时长接受诸如 `"300ms"`、`"1m30s"`、`"1.5s"` 和 `"1h"` 的字符串。数字表示秒。

白名单条目也必须是系统中的已保存网络，才能无需密码加入：macOS 上已保存的网络、
Linux 上已保存的 NetworkManager 连接，或 Windows 上已保存的 Wi-Fi 配置文件。白名单
只是缩小 Whyfy 可选择的范围。

## CLI

CLI 本身从不操作 Wi-Fi；它与正在运行的应用通信。

```sh
whyfy --status      # 来自应用的当前状态
whyfy --scan        # 请应用扫描；打印附近网络
whyfy --help
whyfy --version
```

`--scan` 会向 `~/Library/Application Support/Whyfy/scan.request` 写入请求，并最多
等待 20 秒获取应用的结果。如果应用未运行，它会说明这一点。`--status` 打印
`~/Library/Application Support/Whyfy/status.txt`，应用在 Quit 时会删除该文件。

在 Linux 上这些文件是 `~/.local/state/whyfy/scan.request` 和
`~/.local/state/whyfy/status.txt`（当其为绝对路径时为
`$XDG_STATE_HOME/whyfy`）。在 Windows 上它们是
`%LOCALAPPDATA%\Whyfy\scan.request` 和 `%LOCALAPPDATA%\Whyfy\status.txt`。在
PowerShell 中，从包含 `whyfy.exe` 的文件夹运行 `.\whyfy.exe`；在 Command Prompt 中
运行 `whyfy`。

`--enable-login` 和 `--disable-login` 由 `make install`/`uninstall` 使用；请通过
`~/Applications/Whyfy.app/Contents/MacOS/whyfy` 运行它们。在 Linux 上，它们启用或
禁用 XDG 自启动入口；在 Windows 上，请在弹出面板中开启或关闭 Start at login。

## 架构

使用 Blood（`.blood` 文件）编写，带有小型原生桥接：两个用于 macOS API 的 Objective-C
文件，以及用于 Linux 和 Windows API 的 C 文件。

```text
.
├── main.blood              # 入口：运行应用或分派 CLI 模式
├── app.blood               # 主线程事件循环、任务状态、弹出面板 UI 模型
├── core.blood              # 纯切换策略（不调用操作系统）
├── config.blood            # JSON 配置解析、时长解析、校验
├── platform.blood          # C 桥接的类型化封装
├── paths.blood             # $HOME 下的文件位置（按操作系统区分）
├── protocol.blood          # JSON 扫描结果（CLI）和弹出面板 UI 模型
├── cli.blood               # --status、--scan、登录项辅助函数
├── app_tests.blood         # 9 项应用启动、刷新和 CLI 请求测试
├── core_tests.blood        # 28 项切换、RSSI 尺度和排序规则测试
├── config_tests.blood      # 16 项配置和时长测试
├── paths_tests.blood       # 20 项按操作系统的路径解析测试
├── runtime_tests.blood     # 20 项运行时循环和启动测试
├── version_tests.blood     # 1 项 VERSION 一致性测试
├── LICENSE                 # MIT 许可证
├── native/whyfy.m          # CoreLocation、CoreWLAN、CoreWiFi 加入、日志、登录项
├── native/whyfy_ui.m       # 自定义 AppKit 弹出面板：绘制、命中测试、状态项
├── native/whyfy_mac_theme.h  # 与对比度测试共享的 macOS 弹出面板调色板
├── native/whyfy_panel_toggle.h  # 菜单栏面板切换和命中测试策略
├── native/linux/           # NetworkManager 后端、GTK 弹出面板、StatusNotifierItem 托盘
├── native/windows/         # 原生 WLAN 后端、Win32 弹出面板、托盘图标
├── tests/
│   ├── macos-contrast/contrast_test.c  # macOS 弹出面板对比度回归检查
│   └── macos-toggle/toggle_test.c      # macOS 菜单栏面板切换策略检查
├── .github/
│   └── CODEOWNERS          # 仓库所有者
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # .deb 和 tarball 元数据、readme、安装/卸载
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # LSUIElement 应用包元数据 + 位置用途说明
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # Blood 清单、FFI 符号、框架、原生源码
```

Blood 负责所有决策、事件循环、UI 状态和 CLI。每一帧 Blood 都会将一个 `UiModel`
（主视觉文本、信号历史、自动切换说明、排序后的行、通知）编码为 JSON 并传给
`wf_ui_update`；原生弹出面板只负责绘制该模型，并将点击作为位掩码回报。它不包含切换
逻辑。Linux UI 为 GTK 3，使用 Cairo/Pango 绘制，并通过 GIO D-Bus 使用
StatusNotifierItem 托盘；Windows UI 为 Win32，使用 Direct2D/DirectWrite 绘制，并带有
通知区域图标。我们自己的 `extern service` 声明直接匹配 C ABI，因此项目不依赖 Blood
的 `objc` 包（该包仅限工作区使用，在撰写本文时对外部包不可用）。

扫描和加入使用桥接创建的不透明句柄，并由 Blood 轮询，期间 `ui_pump` 保持运行循环
存活。`monitor.decide` 保持纯函数，这就是为什么切换规则无需真实 Wi-Fi 即可测试。

## 测试范围

- **macOS：** 在真实硬件上测试。在开发用 Mac 上验证了实时行为：重新构建后仍保留
  位置权限、真实 SSID/RSSI 扫描、断开后自动重连、在两个已保存网络之间双向自动切换，
  以及针对运行中应用的 CLI 状态/扫描。
- **Linux：** 使用模拟 Wi-Fi（`mac80211_hwsim` 无线设备和 hostapd）以及虚拟屏幕
  （Xvfb）上的真实 NetworkManager 测试。Linux 未在真实 Wi-Fi 硬件或真实桌面会话中
  测试。发布二进制文件已在 Ubuntu 22.04 和 24.04、Debian 12 和 13、Fedora 45 上检查，
  安装包已在 Ubuntu 24.04 上完成安装、升级和移除测试。
- **Windows：** 仅在模拟 Wi-Fi 下、在没有 Wi-Fi 适配器的构建机器上测试。Windows 未在
  真实 Wi-Fi PC 上测试。

欢迎在 [github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues)
提交错误报告。请附上 Whyfy 版本（`whyfy --version`）、操作系统以及桌面环境或 Windows
版本、你做了什么、发生了什么和相关日志行。发布日志或截图前，请移除或替换 Wi-Fi
网络名称（SSID）、BSSID 及任何个人详细信息。

## 已知限制

- **CoreWiFi 是私有框架。** 已在 macOS 27.2 上验证。它可能在任何 macOS 更新中改变或
  消失。Whyfy 在使用前检查每个类和选择器，并回退到 `networksetup`；如果两者都无法
  加入，失败会记录日志并退避重试。只有已保存的、系统模式下的个人（PSK）网络才符合
  私有路径条件。
- **位置权限与签名绑定。** Ad-hoc 签名会在每次重新构建后丢失授权，这就是应用使用
  `make cert` 创建的本地证书签名的原因。移除证书或更改 bundle identifier 意味着
  需要重新批准位置访问权限。
- **发布构建尚未公证。** 这台 Mac 没有 Apple Developer ID 证书，因此 DMG/ZIP 使用
  本地证书，Homebrew cask 会在安装后移除隔离标记。要获得通过 Gatekeeper 检查的
  下载文件，请使用 Developer ID Application 身份（`SIGN_ID`、
  `SIGN_FLAGS="--timestamp --options runtime"`）构建，使用
  `NOTARIZE=1 NOTARY_PROFILE=... make package` 进行公证，并将生成的 DMG 发布到同一
  release。
- **Start at login** 使用 `SMAppService`。如果 macOS 报告 "requires approval"（需要
  批准），请在 **System Settings → General → Login Items**（系统设置 → 通用 → 登录项）
  中批准 Whyfy。
- **状态文件可能过期。** 如果应用被强杀而不是正常退出，`--status` 会打印其中残留的
  内容，直到应用再次运行。
- **Linux 加入失败可能阻塞足够久，导致 `--scan` 超时。** 加入失败后返回旧网络可能
  需要约 15 秒。如果 `whyfy --scan` 在此类加入期间超时，请再次运行。
- **真实的 Linux 和 Windows Wi-Fi 硬件未经测试。** Linux 仅使用模拟无线设备测试，
  Windows 仅使用模拟 Wi-Fi 测试。
- **测试覆盖规则和配置，而非真实 Wi-Fi。** 在开发用 Mac 上验证的实时行为包括：
  重新构建后仍保留位置权限、真实 SSID/RSSI 扫描、断开后自动重连、在两个已保存网络
  之间双向自动切换，以及针对运行中应用的 CLI 状态/扫描。

## 许可证

MIT。参见 [LICENSE](../../LICENSE)。

## 贡献

对于较大的更改，请先创建一个 issue。要提交更改，请 fork 仓库并向 `main` 发起 pull
request。所有检查都必须通过，并且由所有者批准后才能合并。不要在代码、日志或截图中
放入真实网络名称。译文位于 `docs/readme`；对英文 README 的更改不必在同一个 pull
request 中更新所有译文。
