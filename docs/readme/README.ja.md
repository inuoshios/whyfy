[English](../../README.md) | [简体中文](README.zh-CN.md) | [Español](README.es.md) | [Français](README.fr.md) | [Português (Brasil)](README.pt-BR.md) | [Deutsch](README.de.md) | 日本語

> これは英語版 README の翻訳です。内容に差異がある場合は英語版 README を基準とします。修正は pull request で歓迎します。

# Whyfy

[Blood](https://github.com/anomalyco/blood) で書かれた macOS、Linux、Windows 向けの
Wi-Fi スイッチャーです。macOS ではメニューバーに、Linux と Windows ではシステムト
レイに常駐し、現在の Wi-Fi 接続を監視して、受信状態が弱くなるとより強い保存済み
ネットワークに切り替えます。接続が切れると自動的に再接続します。

| システム | インストール方法 | 状態 |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew cask、curl インストーラー、または [GitHub Releases](https://github.com/inuoshios/whyfy/releases) から DMG/ZIP | 安定版 |
| Linux x64 | [GitHub Releases](https://github.com/inuoshios/whyfy/releases) から `.deb` または `.tar.gz` | 新規 |
| Windows 10 および 11 (x64) | [GitHub Releases](https://github.com/inuoshios/whyfy/releases) から `.zip` | 実験的 |

Whyfy はログイン時に起動できる単一のアプリです。別途実行したり邪魔にならないように
したりするデーモンはありません。

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="現在のネットワークと信号、Auto switch トグル、近くの保存済みネットワークを表示する Whyfy のポップオーバー">
  </picture>
</p>

## 要件

### macOS

- Apple Silicon 上の macOS 15 以降（macOS 27.2 で開発・テスト）
- Blood 0.0.27 以降と Xcode Command Line Tools
- 再ビルド後も macOS が位置情報の許可を保持するためのローカルコード署名 ID

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- glibc 2.35 以降と GLib 2.72 以降を備えた x86-64 Linux
- GTK 3（3.24.33 以降）、GIO、Cairo/Pango、libsystemd
- Wi-Fi アダプターを管理する NetworkManager
- Ubuntu 22.04 と 24.04、Debian 12 と 13、Fedora 45 で動作

### Windows 10 および 11 (x64)

- x64 上の Windows 10 または 11
- 無料の Microsoft Visual C++ Redistributable (x64)。下の
  [インストール](#windows-10-および-11-x64)にリンクがあります

## インストール

### macOS (Apple Silicon)

Homebrew を使う場合。最近の Homebrew では、サードパーティの tap を一度信頼するよう
求められます:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

または curl でインストールします。最新の GitHub リリースをダウンロードし、SHA-256
チェックサムを検証し、`Whyfy.app` を `/Applications`（書き込み不可なら
`~/Applications`）にインストールし、隔離フラグを解除し、`whyfy` CLI をリンクしてアプ
リを開きます:

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

インストーラーは `WHYFY_VERSION=1.1.1` でリリースを固定でき、`WHYFY_NO_OPEN=1` でア
プリを開く処理をスキップできます。

または [GitHub Releases](https://github.com/inuoshios/whyfy/releases) から DMG また
は ZIP をダウンロードし、`Whyfy.app` を Applications にドラッグします。現在のビルド
は公証済みではなくローカル証明書で署名されています。Homebrew cask と curl インス
トーラーが隔離フラグを解除します。手動でダウンロードした場合は、初回のみ
`Whyfy.app` を右クリックして **Open**（開く）を選択してください。

### Linux x64

[GitHub Releases](https://github.com/inuoshios/whyfy/releases) から最新リリースをダ
ウンロードし、まず `.sha256` ファイルで照合してください。Ubuntu と Debian では
`whyfy_<version>_amd64.deb` を、Fedora を含む対応ディストリビューションでは
`whyfy-<version>-linux-x64.tar.gz` を使用します。Whyfy は NetworkManager を使って
ネットワークを読み取り、接続し、NetworkManager にすでに保存されている接続にのみ接続
します。

`.deb` から:

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

これは `/usr/bin/whyfy`、デスクトップエントリ、ドキュメントをインストールします。
アプリケーションメニューから Whyfy を起動するか、次を実行します:

```sh
/usr/bin/whyfy
```

新しいリリースへのアップグレード: Whyfy を終了し、新しい `.deb` をダウンロードして
`sudo apt install ./whyfy_<new-version>_amd64.deb` を実行します。削除する場合:

```sh
sudo apt remove whyfy
```

パッケージを削除しても設定とログは保持されます。ログイン時に起動がオンになっていた
場合は、削除する前にオフにするか、`~/.config/autostart/whyfy.desktop` を削除してくだ
さい。`/usr/bin/whyfy` が存在しない間はこのエントリはスキップされ、再インストールす
ると再び機能します。

`.tar.gz` から:

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` は現在のユーザーの `~/.local` 以下にインストールし、root は不要です。
アプリケーションメニューから Whyfy を起動するか、次を実行します:

```sh
~/.local/bin/whyfy
```

アップグレードするには Whyfy を終了し、新しいアーカイブを展開して `./install.sh` を
再実行します。削除するには Whyfy を終了し、展開したアーカイブで `./uninstall.sh` を
実行します。`uninstall.sh` はインストールしたファイルと自動起動エントリを削除し、
`~/.config/whyfy` と `~/.local/state/whyfy` は保持します。両スクリプトとも root での
実行を拒否します。

ログイン時に起動はポップオーバーで切り替えるか、次のコマンドで切り替えます:

```sh
whyfy --enable-login
whyfy --disable-login
```

`.deb` では `/usr/bin/whyfy --enable-login` と `/usr/bin/whyfy --disable-login` を使
います。tarball では、そのディレクトリが `PATH` にない場合 `~/.local/bin/whyfy` を
使います。自動起動エントリは `~/.config/autostart/whyfy.desktop` です。

設定は `~/.config/whyfy/config.json`（`XDG_CONFIG_HOME` が絶対パスの場合は
`$XDG_CONFIG_HOME/whyfy/config.json`）から読み込まれます。ログは
`~/.local/state/whyfy/logs/whyfy.log`（`XDG_STATE_HOME` が絶対パスの場合は
`$XDG_STATE_HOME/whyfy/logs/whyfy.log`）に書き込まれます。サンプル設定は tarball では
`~/.local/share/whyfy/config.example.json`、`.deb` では
`/usr/share/doc/whyfy/config.example.json` にあります:

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

`.deb` では代わりに
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json` を実行して
ください。

トレイとデスクトップに関する注意:

- GNOME ではトレイに AppIndicator 拡張が必要です（Ubuntu には入っています）。これら
  のデスクトップの公開されている動作によると、GNOME ではシングルクリックでトレイメ
  ニューが開き、ダブルクリックでポップオーバーが開きます。KDE および同様のデスクト
  ップではシングルクリックでポップオーバーが開きます。これらのクリック動作は想定で
  あり、実際のデスクトップセッションではテストされていません。
- Wayland ではポップオーバーの表示位置をデスクトップが決めます。
- 保存されたパスワードが間違っているか存在しない場合、デスクトップがパスワードを尋ね
  ることがあります。
- NetworkManager は信号強度を 0～100 の品質値として報告します。Whyfy はそれを
  -100～-40 dBm にマッピングするため、約 -40 dBm より強い信号はすべて -40 と表示さ
  れます。
- 利用可能なトレイホストがない場合、ポップオーバーは代わりに通常のウィンドウとして
  開きます。

### Windows 10 および 11 (x64)

[GitHub Releases](https://github.com/inuoshios/whyfy/releases) から
`whyfy-<version>-windows-x64.zip` をダウンロードし、まず `.sha256` ファイルで照合し
てください。zip には `whyfy.exe`、`readme.txt`、`config.example.json`、`LICENSE` が
含まれています。

Whyfy には無料の Microsoft Visual C++ Redistributable (x64) が必要です。zip には含
まれていませんが、多くの Windows PC にはすでにインストールされています。見つからな
い場合、Windows は `VCRUNTIME140.dll was not found` というエラーを表示し、
`whyfy.exe` は起動しません。Microsoft の公式リンクからインストールしてください:

<https://aka.ms/vc14/vc_redist.x64.exe>

Windows ビルドはコード署名されていません。`whyfy.exe` を起動すると、Microsoft
Defender SmartScreen が「Windows protected your PC」と表示したり、認識されていない
アプリの起動を阻止したと通知したりすることがあります。**More info**（詳細情報）をク
リックし、次に **Run anyway**（実行する）をクリックしてください。ブラウザーがこの
ファイルは一般にダウンロードされていないと警告することもあります。このプロジェクト
の GitHub Releases からダウンロードした場合にのみ保持してください。

フォルダー全体を展開して `whyfy.exe` を実行します。通知領域にトレイアイコンが表示さ
れます（時計の近くの小さな矢印をクリックする必要がある場合があります）。アイコンを
クリックしてポップオーバーを開くと、Auto switch のオン/オフ、今すぐスキャン、再接
続、Start at login のオン/オフ、ログファイルを開く、終了ができます。Whyfy は Wi-Fi
をオンまたはオフにすることはありません。

Windows 11 24H2 以降では、Whyfy が Wi-Fi ネットワーク名を読み取る前に、Windows が
位置情報へのアクセスを許可するよう求めることがあります。ポップオーバーに Location
ボタンが表示された場合は、それをクリックして Whyfy に位置情報へのアクセスを許可し
てください。

設定は `%APPDATA%\Whyfy\config.json` に置くことができますが必須ではありません。
Whyfy は `%APPDATA%\Whyfy` フォルダーを作成しないので、サンプルをコピーする前に作成
してください:

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

ログと実行状態は `%LOCALAPPDATA%\Whyfy` に保存されます。ログファイルは
`%LOCALAPPDATA%\Whyfy\Logs\whyfy.log` です。ポップオーバーの Logs ボタンで開けます。

Whyfy を削除するには:

1. トレイアイコンからポップオーバーを開き、Start at login をオフにします。
2. ポップオーバーで Quit をクリックします。
3. Whyfy を展開したフォルダーを削除します。
4. 必要に応じて `%APPDATA%\Whyfy` と `%LOCALAPPDATA%\Whyfy` も削除します。

Windows の設定にはインストーラーもアンインストール項目もありません。Start at login
をオンにしたままアプリを削除した場合は、
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run` の `Whyfy` 値を
削除してください。

## Wi-Fi を利用できない場合

Linux と Windows では、Whyfy が使用可能な Wi-Fi アダプターを見つけられない場合、ま
たは Wi-Fi サービスが実行されていない場合（Linux では NetworkManager、Windows では
WLAN AutoConfig）に、**Wi-Fi unavailable**（Wi-Fi を利用できません）と、その下に
**No adapter or service**（アダプターまたはサービスがありません）を表示します。
Whyfy はどちらが原因か推測しません。この状態が続く間、Whyfy はスキャンも再接続もせ
ず、Auto switch は一時停止し、`whyfy --scan` は
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`
で失敗します。Wi-Fi アダプターが有効になっているか、NetworkManager または WLAN
AutoConfig サービスが実行されているかを確認してください。Whyfy は自動的に無線を再
検出します。これは、無線は存在するがオフになっていることを意味する
**Wi-Fi is off**（Wi-Fi がオフ）とは異なります。

## ダウンロードの検証

ダウンロードファイルには SHA-256 ハッシュとファイル名を記した `.sha256` ファイルがあ
ります。実行またはインストールする前にダウンロードを検証してください。ハッシュが一
致しない場合は、ダウンロードを削除して再取得してください。

Linux では、ダウンロードファイルとその `.sha256` ファイルを同じフォルダーに置いて次
を実行します:

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

macOS では:

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

curl インストーラーはこの確認を自動で行います。

Windows では PowerShell で:

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

またはコマンドプロンプトで:

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

ハッシュは `whyfy-<version>-windows-x64.zip.sha256` の先頭部分と一致している必要があ
ります。大文字と小文字や空白は無視します。

## ソースからビルド

### macOS

```sh
make cert       # 初回のみ: "Whyfy Local Dev" 署名 ID を作成
make test       # 94 テスト。Mac では 88 を実行し、Linux と Windows 向けの 6 をスキップ
make install    # ビルドして ~/Applications にインストールし、ログイン時に起動を有効にして起動
make package    # dist/ に DMG、ZIP、チェックサム、生成した Homebrew cask をビルド
```

`make install` はアプリを `~/Applications/Whyfy.app` に、CLI を
`~/.local/bin/whyfy` に配置し、Whyfy をログイン項目として登録して開きます。初回起動時
に macOS が位置情報へのアクセスを求めた場合は **Allow**（許可）をクリックします。
macOS がログイン項目の承認が必要と表示した場合は、
**System Settings → General → Login Items**（システム設定 → 一般 → ログイン項目）で
承認します。

その他のターゲット:

| ターゲット | 動作 |
|---|---|
| `make run` | `build/Whyfy.app` をビルドして起動（開発用） |
| `make check` | `blood check` と `blood lint` |
| `make logs` | `~/Library/Logs/Whyfy/whyfy.log` を表示し続ける |
| `make uninstall` | ログイン時に起動を無効にし、終了してアプリと CLI を削除。設定とログは保持 |
| `make package` | `dist/` に DMG/ZIP リリース成果物と Homebrew cask をビルド |
| `make clean` | `build/` とルートに残ったバイナリを削除 |

### Linux x64

Blood 0.0.27 以降、Clang 16 以降、GTK 3 と libsystemd の開発用ヘッダーをインストー
ルしてください。Ubuntu と Debian では:

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

`package.blood` のインクルードパスは Debian と Ubuntu 向けのみです。Fedora でのビル
ドは `glibconfig.h` で失敗します。他のディストリビューションではリリース版 `.tar.gz`
を使うか、`scripts/build-linux-release.sh` でビルドしてください。このスクリプトは
Clang 18 を入れた Ubuntu 22.04 コンテナーでビルドするため（Docker が必要）、1 つのバ
イナリが Ubuntu 22.04 と Debian 12 だけでなく新しいディストリビューションでも動作し
ます。Linux x86_64 では `scripts/package-linux.sh build/whyfy` が `dist/linux/` に
`.tar.gz`、`.deb`、それぞれの `.sha256` ファイルをビルドします。

### Windows x64

CI は固定された Blood 0.0.27 を使い、Clang/LLVM、Visual Studio C++ ツール、Windows
SDK を備えた Windows ランナー上でビルドします。Blood 0.0.27 以降とそれらのツールをイ
ンストールし、リポジトリのルートで次を実行します:

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Windows 用ネイティブ C テストは次で実行します:

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` はダウンロードを
`dist/whyfy-<version>-windows-x64.zip` として `.sha256` ファイルとともにパッケージ化
します。

## メニューバー

`∞` ステータス項目（小さな信号バーのグリフ付き）をクリックすると Whyfy のポップオー
バーが開きます。タイトルには `∞ −46`（現在の RSSI）、`∞ ?`（未接続またはブロック
中）、または `∞ off`（Wi-Fi がオフ）と表示されます。

ポップオーバーはシステムのライト/ダーク外観に従います。ほぼ不透明で、テーマ色の
ベースをわずかなガラス調の上に重ねており、どのウィンドウ上でもテキストが読みやすく
なっています:

- **Current network card**（現在のネットワークカード）: 状態ドット付きの Wi-Fi
  オーブ、ネットワーク名、信号状態、セキュリティと PHY モード、大きな RSSI、16 秒
  の信号スパークライン。信号が弱いと色が青緑から温かいアンバーに変わります。
- **Scan now / Reconnect tiles**（今すぐスキャン / 再接続タイル）: 近くのネットワー
  クを更新するか、許可された最も強いネットワークにすぐ接続します（Auto switch がオ
  フでも動作します）。
- **Auto switch card**（自動切り替えカード）: 自動切り替えを切り替えます。キャプショ
  ンには Whyfy が現在していることが表示されます（`watching saved networks`（保存済み
  ネットワークを監視中）、`switching to Home 5G`（Home 5G に切り替え中）、`stronger
  network found`（より強いネットワークを発見）、`monitoring only`（監視のみ））。
- **Saved nearby list**（近くの保存済みネットワーク一覧）: 最新スキャンで許可された
  上位 3 つのネットワークを、信号バー、RSSI、ステータスピル（`Connected`（接続済
  み）、`Best`（最適））付きで表示します。アップグレード中は、対象行にどれだけ強い
  か、確認中か接続中かを表示します。
- **Start at login pill**（ログイン時に起動ピル）: ログイン項目を切り替えます。
- **Logs button and Quit pill**（ログボタンと終了ピル）。
- **Permission card**（権限カード）: 位置情報へのアクセスがないか拒否されている場合、
  ライブ内容の代わりに表示され、**Open Location Settings…**（位置情報の設定を開
  く…）ボタンがあります。

短時間表示される通知（接続結果、スキャン結果、設定エラー）はフッターの上に小さなピ
ルとして表示されます。スキャンと接続はポップオーバーをブロックしません。接続中も
ポップオーバーは更新され続け、最初の接続が終わるまで 2 回目の接続は開始できません。

## 切り替えの仕組み

ルールは `core.blood` にあり、オペレーティングシステムから独立しています。各スキャン
は 1 つの観測を返し、モニターは「何もしない」か「この SSID に接続する」のどちらかを
返します。

1. **Wi-Fi is off**（Wi-Fi がオフ）: Whyfy は Wi-Fi をオンにせず、切り替えもスキャン
   もしません。Wi-Fi を再びオンにするまで、メニューは Wi-Fi がオフであることを示し
   ます。
2. **Failed join backoff**（接続失敗時のバックオフ）: 接続に失敗すると 30 秒待ち、
   失敗するたびに倍になり最大 5 分です。バックオフ中はスキャンを一時停止しますが、
   手動操作は引き続き機能します。
3. **Disconnected**（切断）: スキャン内で許可された最も強いネットワークにすぐ接続し
   ます。クールダウンは再接続を遅らせません。
4. **Connected**（接続済み）: 次のすべてを満たした場合にのみアップグレードします:
   - 許可された最も強いネットワークが別の SSID である。
   - 現在のネットワークより **同じスキャンスケール上で** 少なくとも
     `switch_threshold_dbm` 強い。どちらの値もスキャンから得て、各ネットワークの最
     も強い BSSID を使用します。インターフェースのライブ読み取りは別のスケールであ
     り、スキャン値と比較されることはありません。現在の SSID がスキャンにない場合
     （または RSSI が 0 のみの場合）、そのスキャンは切り替えも確認にも数えず、保留中
     の候補はすべてリセットされます。
   - 最後に成功した接続からのクールダウンが経過している。
   - `confirm_scans` 回連続のスキャンで許可された最も強いネットワークだった。

許可されたネットワークは、**ホワイトリスト**が空でない場合はそれ、そうでなければ
**保存済みシステムネットワーク**（macOS の保存済みネットワーク、Linux の
NetworkManager 接続、Windows の保存済み Wi-Fi プロファイル）です。RSSI 0 の項目、空
の名前、`<redacted>` 名は候補になりません。重複する SSID は最も強い BSSID にまとめ
られます。

接続中のネットワークの RSSI はどこでも同じ 1 つの値として表示されます: メニュー
バーのタイトル、ヒーローカード、Saved nearby のその行、スパークラインの履歴、
`whyfy --status`。最新スキャンにそのネットワークが含まれる場合はスキャン内の現在の
ネットワークの最も強い値を、そうでなければインターフェースのライブ読み取りを使い
ます。接続中の SSID またはこの情報源が変わるとスパークラインの履歴は再開始されるた
め、異なるスケールが混ざって描画されることはありません。

## 設定

任意のファイル:

| システム | パス |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json`（`XDG_CONFIG_HOME` が絶対パスの場合は `$XDG_CONFIG_HOME/whyfy/config.json`） |
| Windows | `%APPDATA%\Whyfy\config.json` |

Windows では Whyfy は `%APPDATA%\Whyfy` フォルダーを作成しません。
`config.example.json` をコピーする前に作成してください。Linux の tarball はサンプルを
`~/.local/share/whyfy/config.example.json` に、`.deb` は
`/usr/share/doc/whyfy/config.example.json` にインストールします。

ないキーは下のデフォルト値を使います。不明なキーは無視されます。無効な値は拒否されま
す: Whyfy は理由をログに記録し、メニューに "Config error: using defaults"（設定エ
ラー: デフォルトを使用）を 30 秒間表示し、デフォルト値で動作します。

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

| フィールド | デフォルト | 有効な値 | 意味 |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms`～`1h`、または秒数 | スキャン間隔 |
| `switch_threshold_dbm` | `10` | 整数 `1`–`60` | アップグレードを正当化する最小 RSSI ゲイン |
| `cooldown_period` | `"5m"` | `1s`～`24h`、または秒数 | 接続成功後、次のアップグレードまでの待機時間 |
| `whitelist` | `[]` | 最大 64 SSID、各 1–32 バイト | これらの SSID にのみ接続可能。空なら保存済みネットワークを使用 |
| `confirm_scans` | `3` | 整数 `1`–`20` | アップグレード前の連続したより強いスキャン回数 |
| `apple_provider` | `false` | 真偽値 | 古い設定との互換性のために受け付け、無視 |

時間は `"300ms"`、`"1m30s"`、`"1.5s"`、`"1h"` などの文字列を受け付けます。数値は
秒です。

ホワイトリストのエントリは、パスワードなしで接続するためにシステムの保存済みネット
ワークでもある必要があります: macOS の保存済みネットワーク、Linux の保存済み
NetworkManager 接続、Windows の保存済み Wi-Fi プロファイルです。ホワイトリストは
Whyfy が選べる範囲を狭めるだけです。

## CLI

CLI は自身で Wi-Fi に触れることはなく、実行中のアプリと通信します。

```sh
whyfy --status      # アプリからの現在のステータス
whyfy --scan        # アプリにスキャンを要求し、近くのネットワークを出力
whyfy --help
whyfy --version
```

`--scan` は `~/Library/Application Support/Whyfy/scan.request` に要求を書き込み、ア
プリの結果を最大 20 秒待ちます。アプリが実行中でない場合はその旨を表示します。
`--status` は `~/Library/Application Support/Whyfy/status.txt` を出力します。この
ファイルはアプリが Quit 時に削除します。

Linux ではこれらのファイルは `~/.local/state/whyfy/scan.request` と
`~/.local/state/whyfy/status.txt`（絶対パスの場合は `$XDG_STATE_HOME/whyfy`）です。
Windows では `%LOCALAPPDATA%\Whyfy\scan.request` と
`%LOCALAPPDATA%\Whyfy\status.txt` です。PowerShell では `whyfy.exe` のあるフォル
ダーから `.\whyfy.exe` を実行し、コマンドプロンプトでは `whyfy` を実行します。

`--enable-login` と `--disable-login` は `make install`/`uninstall` が使用します。
`~/Applications/Whyfy.app/Contents/MacOS/whyfy` 経由で実行してください。Linux では
XDG 自動起動エントリを有効または無効にします。Windows ではポップオーバーで Start at
login をオンまたはオフにします。

## アーキテクチャ

Blood（`.blood` ファイル）で書かれており、小さなネイティブブリッジを持ちます:
macOS API 用の Objective-C ファイル 2 つと、Linux および Windows API 用の C ファイル
です。

```text
.
├── main.blood              # エントリ: アプリを実行または CLI モードを振り分け
├── app.blood               # メインスレッドのイベントループ、ジョブ状態、ポップオーバー UI モデル
├── core.blood              # 純粋な切り替えポリシー（OS 呼び出しなし）
├── config.blood            # JSON 設定の解析、時間の解析、検証
├── platform.blood          # C ブリッジの型付きラッパー
├── paths.blood             # $HOME 以下のファイル位置（OS 別）
├── protocol.blood          # JSON スキャン結果（CLI）とポップオーバー UI モデル
├── cli.blood               # --status、--scan、ログイン項目ヘルパー
├── app_tests.blood         # 9 件のアプリ起動、更新、CLI 要求テスト
├── core_tests.blood        # 28 件の切り替え、RSSI スケール、ランキングルールテスト
├── config_tests.blood      # 16 件の設定と時間テスト
├── paths_tests.blood       # 20 件の OS 別パス解決テスト
├── runtime_tests.blood     # 20 件のランタイムループと起動テスト
├── version_tests.blood     # 1 件の VERSION 一貫性テスト
├── LICENSE                 # MIT ライセンス
├── native/whyfy.m          # CoreLocation、CoreWLAN、CoreWiFi 接続、ログ、ログイン項目
├── native/whyfy_ui.m       # カスタム AppKit ポップオーバー: 描画、ヒットテスト、ステータス項目
├── native/whyfy_mac_theme.h  # コントラストテストと共有する macOS ポップオーバーのパレット
├── native/whyfy_panel_toggle.h  # メニューバーパネルの切り替えとヒットテストのポリシー
├── native/linux/           # NetworkManager バックエンド、GTK ポップオーバー、StatusNotifierItem トレイ
├── native/windows/         # ネイティブ WLAN バックエンド、Win32 ポップオーバー、トレイアイコン
├── tests/
│   ├── macos-contrast/contrast_test.c  # macOS ポップオーバーのコントラスト回帰チェック
│   └── macos-toggle/toggle_test.c      # macOS メニューバーパネル切り替えポリシーのチェック
├── .github/
│   └── CODEOWNERS          # リポジトリの所有者
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # .deb と tarball のメタデータ、readme、インストール/アンインストール
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # LSUIElement アプリバンドルのメタデータ + 位置情報使用目的のテキスト
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # Blood マニフェスト、FFI シンボル、フレームワーク、ネイティブソース
```

Blood がすべての判断、ループ、UI 状態、CLI を処理します。Blood は毎フレーム、
`UiModel`（ヒーローテキスト、信号履歴、自動キャプション、並べ替えた行、通知）を
JSON にエンコードして `wf_ui_update` に渡します。ネイティブのポップオーバーはそのモ
デルを描画し、クリックをビットマスクとして返すだけです。切り替えロジックは持ちませ
ん。Linux の UI は GTK 3 で、Cairo/Pango 描画と GIO D-Bus 上の StatusNotifierItem
トレイを使用します。Windows の UI は Win32 で、Direct2D/DirectWrite 描画と通知領域の
アイコンを使用します。独自の `extern service` 宣言は C ABI と直接一致するため、プロ
ジェクトは Blood の `objc` パッケージ（ワークスペース専用で、執筆時点では外部パッ
ケージに対して拒否されます）に依存しません。

スキャンと接続はブリッジが作成した不透明ハンドルを使い、間で `ui_pump` が実行ループ
を生かしたまま Blood からポーリングされます。`monitor.decide` は純粋なままなので、切
り替えルールは実際の Wi-Fi なしでテストできます。

## テストした内容

- **macOS:** 実機でテスト。開発用 Mac でライブ動作を確認: 再ビルドをまたぐ位置情報
  の許可、実際の SSID/RSSI スキャン、切断後の自動再接続、2 つの保存済みネットワーク
  間の双方向の自動切り替え、実行中のアプリに対する CLI のステータス/スキャン。
- **Linux:** シミュレートされた Wi-Fi（`mac80211_hwsim` 無線と hostapd）と仮想画面
  （Xvfb）上の実際の NetworkManager でテスト。Linux は実際の Wi-Fi ハードウェアや実
  際のデスクトップセッションではテストされていません。リリースバイナリは Ubuntu
  22.04 と 24.04、Debian 12 と 13、Fedora 45 で確認され、パッケージは Ubuntu 24.04
  でインストール、アップグレード、削除されました。
- **Windows:** シミュレートされた Wi-Fi のみで、Wi-Fi アダプターのないビルドマシン
  上でテスト。Windows は実際の Wi-Fi PC ではテストされていません。

バグ報告は
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues)
で歓迎します。Whyfy のバージョン（`whyfy --version`）、オペレーティングシステムとデ
スクトップまたは Windows のバージョン、行った操作、起きたこと、関連するログ行を含め
てください。ログやスクリーンショットを投稿する前に、Wi-Fi ネットワーク名（SSID）、
BSSID、個人情報を削除または置き換えてください。

## 既知の制限

- **CoreWiFi はプライベートフレームワークです。** macOS 27.2 で検証されています。
  macOS のアップデートで変更または削除される可能性があります。Whyfy は使用前にすべ
  てのクラスとセレクターを確認し、`networksetup` にフォールバックします。どちらも接
  続できない場合、失敗はバックオフ付きでログに記録されます。プライベートパスの対象
  は、保存済みのシステムモードの個人（PSK）ネットワークのみです。
- **位置情報の許可は署名に結び付いています。** Ad-hoc 署名は再ビルドのたびに許可
  を失うため、アプリは `make cert` のローカル証明書で署名されます。証明書を削除する
  かバンドル ID を変更すると、位置情報へのアクセスを再承認する必要があります。
- **リリースビルドはまだ公証されていません。** この Mac には Apple Developer ID 証
  明書がないため、DMG/ZIP はローカル証明書を使用し、Homebrew cask がインストール後
  に隔離を解除します。Gatekeeper を通るダウンロードを入手するには、Developer ID
  Application の ID（`SIGN_ID`、`SIGN_FLAGS="--timestamp --options runtime"`）でビ
  ルドし、`NOTARIZE=1 NOTARY_PROFILE=... make package` で公証し、生成された DMG を
  同じリリースに公開してください。
- **Start at login** は `SMAppService` を使用します。macOS が "requires approval"
  （承認が必要）と表示した場合は、**System Settings → General → Login Items**（シス
  テム設定 → 一般 → ログイン項目）で Whyfy を承認してください。
- **ステータスファイルは古くなる可能性があります。** アプリが正常終了ではなく強制
  終了された場合、`--status` はアプリが再び実行されるまでその内容を出力します。
- **Linux での接続失敗は、`--scan` がタイムアウトするほど長くブロックすることがあ**
  **ります。** 接続失敗後に古いネットワークへ戻るには最大約 15 秒かかることがありま
  す。そのような接続中に `whyfy --scan` がタイムアウトした場合は、もう一度実行して
  ください。
- **実際の Linux と Windows の Wi-Fi ハードウェアは未テストです。** Linux はシミュ
  レートされた無線で、Windows はシミュレートされた Wi-Fi のみでテストされました。
- **テストはルールと設定を対象とし、実際の Wi-Fi は対象外です。** 開発用 Mac で確認
  したライブ動作: 再ビルドをまたぐ位置情報の許可、実際の SSID/RSSI スキャン、切断後
  の自動再接続、2 つの保存済みネットワーク間の双方向の自動切り替え、実行中のアプリ
  に対する CLI のステータス/スキャン。

## ライセンス

MIT。詳しくは [LICENSE](../../LICENSE) を参照してください。

## コントリビューション

大きな変更はまず issue を立ててください。変更を送るにはリポジトリを fork し、`main`
に対して pull request を作成します。すべてのチェックに合格し、オーナーが承認してから
マージされます。コード、ログ、スクリーンショットに実際のネットワーク名を入れないで
ください。翻訳は `docs/readme` にあり、英語版 README の変更に合わせて同じ pull
request ですべての翻訳を更新する必要はありません。
