[English](../../README.md) | [简体中文](README.zh-CN.md) | [Español](README.es.md) | [Français](README.fr.md) | [Português (Brasil)](README.pt-BR.md) | Deutsch | [日本語](README.ja.md)

> Dies ist eine Übersetzung der englischen README. Bei Abweichungen ist die englische README maßgeblich. Korrekturen sind über einen Pull Request willkommen.

# Whyfy

Ein Wi-Fi-Umschalter, geschrieben in [Blood](https://github.com/anomalyco/blood)
für macOS, Linux und Windows. Er lebt in der Menüleiste unter macOS und im
System-Tray unter Linux und Windows, überwacht Ihre aktuelle Wi-Fi-Verbindung und
wechselt zu einem stärkeren gespeicherten Netzwerk, wenn der Empfang schwach
wird. Er verbindet sich automatisch neu, wenn die Verbindung abbricht.

| System | Installation | Status |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew-Cask, curl-Installationsskript oder DMG/ZIP von [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Stabil |
| Linux x64 | `.deb` oder `.tar.gz` von [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Neu |
| Windows 10 und 11 (x64) | `.zip` von [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Experimentell |

Whyfy ist eine einzige App, die beim Anmelden starten kann; es gibt keinen
separaten Daemon, der gestartet oder im Auge behalten werden muss.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="Das Whyfy-Popover mit dem aktuellen Netzwerk und seinem Signal, dem Auto-switch-Schalter und gespeicherten Netzwerken in der Nähe">
  </picture>
</p>

## Voraussetzungen

### macOS

- macOS 15 oder neuer auf Apple Silicon (entwickelt und getestet unter macOS
  27.2)
- Blood 0.0.27 oder neuer und die Xcode Command Line Tools
- Eine lokale Code-Signaturidentität, damit macOS die Standortberechtigung über
  Neubuilds hinweg behält

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- x86-64-Linux mit glibc 2.35 oder neuer und GLib 2.72 oder neuer
- GTK 3 (3.24.33 oder neuer), GIO, Cairo/Pango und libsystemd
- NetworkManager, der den Wi-Fi-Adapter verwaltet
- Läuft unter Ubuntu 22.04 und 24.04, Debian 12 und 13 sowie Fedora 45

### Windows 10 und 11 (x64)

- Windows 10 oder 11 auf x64
- Die kostenlose Microsoft Visual C++ Redistributable (x64), unten unter
  [Installieren](#windows-10-und-11-x64) verlinkt

## Installation

### Mit einem KI-Agenten installieren

Damit ein KI-Programmieragent Whyfy installiert oder aktualisiert, kopieren Sie diesen Prompt:

> Installieren Sie Whyfy für mich auf diesem Computer. Folgen Sie den Anweisungen unter
> https://raw.githubusercontent.com/inuoshios/whyfy/main/INSTALL.md
> und melden Sie die installierte Version, was Sie überprüft haben und was ich noch tun muss.

### macOS (Apple Silicon)

Mit Homebrew. Neuere Homebrew-Versionen verlangen einmalig, dass Sie einem
Drittanbieter-Tap vertrauen:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

Oder mit curl installieren. Dies lädt die neueste GitHub-Version herunter, prüft
ihre SHA-256-Prüfsumme, installiert `Whyfy.app` nach `/Applications` (oder
`~/Applications`, falls dieses Verzeichnis nicht beschreibbar ist), entfernt das
Quarantäne-Flag, verlinkt das `whyfy`-CLI und öffnet die App:

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

Das Installationsskript akzeptiert außerdem `WHYFY_VERSION=1.1.1`, um eine
Version festzupinnen, und `WHYFY_NO_OPEN=1`, um das Öffnen der App zu
überspringen.

Oder laden Sie das DMG oder ZIP von
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) herunter und ziehen
Sie `Whyfy.app` in den Programme-Ordner. Die Builds sind derzeit mit einem lokalen
Zertifikat statt notariell signiert; der Homebrew-Cask und das
curl-Installationsskript entfernen das Quarantäne-Flag für Sie. Bei manuellem
Download klicken Sie beim ersten Mal mit der rechten Maustaste auf `Whyfy.app` und
wählen **Open** (Öffnen).

### Linux x64

Laden Sie die neueste Version von
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) herunter und prüfen
Sie sie zuerst anhand ihrer `.sha256`-Datei. Verwenden Sie
`whyfy_<version>_amd64.deb` unter Ubuntu und Debian oder
`whyfy-<version>-linux-x64.tar.gz` auf jeder unterstützten Distribution,
einschließlich Fedora. Whyfy verwendet NetworkManager, um Netzwerke zu lesen und sich mit ihnen zu
verbinden, und stellt nur Verbindungen her, die bereits in NetworkManager
gespeichert sind.

Aus dem `.deb`:

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

Das installiert `/usr/bin/whyfy`, einen Desktop-Eintrag und die Dokumentation.
Starten Sie Whyfy über das Anwendungsmenü oder führen Sie aus:

```sh
/usr/bin/whyfy
```

Zum Aktualisieren auf eine neuere Version beenden Sie Whyfy, laden das neue `.deb`
herunter und führen `sudo apt install ./whyfy_<new-version>_amd64.deb` aus. Zum
Entfernen:

```sh
sudo apt remove whyfy
```

Das Entfernen des Pakets behält Ihre Konfiguration und Protokolle. Wenn das
Starten bei der Anmeldung aktiviert war, deaktivieren Sie es vor dem Entfernen,
oder löschen Sie `~/.config/autostart/whyfy.desktop`; der Eintrag wird
übersprungen, solange `/usr/bin/whyfy` fehlt, und funktioniert nach einer
Neuinstallation wieder.

Aus dem `.tar.gz`:

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` installiert für den aktuellen Benutzer unter `~/.local` und
benötigt kein root. Starten Sie Whyfy über das Anwendungsmenü oder führen Sie aus:

```sh
~/.local/bin/whyfy
```

Zum Aktualisieren beenden Sie Whyfy, entpacken das neue Archiv und führen
`./install.sh` erneut aus. Zum Entfernen beenden Sie Whyfy und führen
`./uninstall.sh` aus dem entpackten Archiv aus. `uninstall.sh` entfernt die
installierten Dateien und den Autostart-Eintrag und behält `~/.config/whyfy` und
`~/.local/state/whyfy`. Beide Skripte verweigern die Ausführung als root.

Starten bei der Anmeldung wird im Popover oder über folgende Befehle umgeschaltet:

```sh
whyfy --enable-login
whyfy --disable-login
```

Für das `.deb` verwenden Sie `/usr/bin/whyfy --enable-login` und
`/usr/bin/whyfy --disable-login`; für den Tarball verwenden Sie
`~/.local/bin/whyfy`, falls dieses Verzeichnis nicht in Ihrem `PATH` ist. Der
Autostart-Eintrag ist `~/.config/autostart/whyfy.desktop`.

Die Konfiguration wird aus `~/.config/whyfy/config.json` gelesen (oder
`$XDG_CONFIG_HOME/whyfy/config.json`, wenn `XDG_CONFIG_HOME` ein absoluter Pfad
ist). Protokolle werden nach `~/.local/state/whyfy/logs/whyfy.log` geschrieben
(oder `$XDG_STATE_HOME/whyfy/logs/whyfy.log`, wenn `XDG_STATE_HOME` ein absoluter
Pfad ist). Die Beispielkonfiguration liegt beim Tarball unter
`~/.local/share/whyfy/config.example.json` und beim `.deb` unter
`/usr/share/doc/whyfy/config.example.json`:

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

Für das `.deb` führen Sie stattdessen
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json` aus.

Hinweise zu Tray und Desktop:

- Unter GNOME benötigt das Tray die AppIndicator-Erweiterung (Ubuntu hat sie).
  Nach dem veröffentlichten Verhalten dieser Desktops öffnet ein Klick unter
  GNOME das Tray-Menü und ein Doppelklick das Popover; unter KDE und ähnlichen
  Desktops öffnet ein Klick das Popover. Diese Klickaktionen werden erwartet,
  wurden aber nicht in einer echten Desktop-Sitzung getestet.
- Unter Wayland entscheidet der Desktop, wo das Popover erscheint.
- Wenn ein gespeichertes Passwort falsch oder fehlt, kann der Desktop danach
  fragen.
- NetworkManager meldet die Signalstärke als Qualitätswert von 0–100. Whyfy ordnet
  diesen -100 bis -40 dBm zu, sodass Signale stärker als etwa -40 dBm alle als
  -40 angezeigt werden.
- Wenn kein Tray-Host verfügbar ist, öffnet sich das Popover stattdessen als
  normales Fenster.

### Windows 10 und 11 (x64)

Laden Sie `whyfy-<version>-windows-x64.zip` von
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) herunter und prüfen
Sie es zuerst anhand seiner `.sha256`-Datei. Das Zip enthält `whyfy.exe`,
`readme.txt`, `config.example.json` und `LICENSE`.

Whyfy benötigt die kostenlose Microsoft Visual C++ Redistributable (x64). Sie ist
nicht im Zip enthalten, aber viele Windows-PCs haben sie bereits. Fehlt sie, zeigt
Windows eine Fehlermeldung mit `VCRUNTIME140.dll was not found`, und `whyfy.exe`
startet nicht. Installieren Sie sie über den offiziellen Link von Microsoft:

<https://aka.ms/vc14/vc_redist.x64.exe>

Der Windows-Build ist nicht code-signiert. Beim Start von `whyfy.exe` zeigt
Microsoft Defender SmartScreen möglicherweise „Windows protected your PC“ oder
meldet, dass es den Start einer nicht erkannten App verhindert hat. Klicken Sie
auf **More info** (Weitere Informationen) und dann auf **Run anyway** (Trotzdem
ausführen). Ihr Browser warnt möglicherweise auch, dass die Datei nicht häufig
heruntergeladen wird; behalten Sie sie nur, wenn Sie sie von den GitHub Releases
dieses Projekts heruntergeladen haben.

Entpacken Sie den gesamten Ordner und führen Sie `whyfy.exe` aus. Ein Tray-Symbol
erscheint im Benachrichtigungsbereich (möglicherweise müssen Sie auf den kleinen
Pfeil neben der Uhr klicken). Klicken Sie auf das Symbol, um das Popover zu
öffnen, in dem Sie Auto switch ein- oder ausschalten, jetzt scannen, neu
verbinden, Start at login ein- oder ausschalten, die Protokolldatei öffnen oder
beenden können. Whyfy schaltet Wi-Fi niemals ein oder aus.

Unter Windows 11 24H2 und neuer fragt Windows möglicherweise nach Standortzugriff,
bevor Whyfy Wi-Fi-Netzwerknamen lesen kann. Wenn das Popover eine Schaltfläche
Location anzeigt, klicken Sie darauf und erlauben Sie Whyfy den Standortzugriff.

Die Konfiguration ist optional unter `%APPDATA%\Whyfy\config.json`. Whyfy erstellt
den Ordner `%APPDATA%\Whyfy` nicht; erstellen Sie ihn, bevor Sie das Beispiel
kopieren:

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

Protokolle und Laufzeitzustand werden unter `%LOCALAPPDATA%\Whyfy` gespeichert;
die Protokolldatei ist `%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`. Die Schaltfläche
Logs im Popover öffnet sie.

So entfernen Sie Whyfy:

1. Öffnen Sie das Popover über das Tray-Symbol und schalten Sie Start at login
   aus.
2. Klicken Sie im Popover auf Quit.
3. Löschen Sie den Ordner, in den Sie Whyfy entpackt haben.
4. Optional können Sie `%APPDATA%\Whyfy` und `%LOCALAPPDATA%\Whyfy` löschen.

Es gibt kein Installationsprogramm und keinen Eintrag zum Deinstallieren in den
Windows-Einstellungen. Wenn Sie Start at login eingeschaltet und die App gelöscht
haben, ohne diese Option vorher auszuschalten, entfernen Sie den Wert `Whyfy` unter
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## Wi-Fi nicht verfügbar

Unter Linux und Windows zeigt Whyfy **Wi-Fi unavailable** (Wi-Fi nicht verfügbar)
(mit **No adapter or service** (Kein Adapter oder Dienst) darunter) an, wenn es
keinen nutzbaren Wi-Fi-Adapter findet oder der Wi-Fi-Dienst nicht läuft:
NetworkManager unter Linux, WLAN AutoConfig unter Windows. Whyfy rät nicht,
welcher der Fall ist. Solange dies andauert, scannt Whyfy nicht und baut keine neue Verbindung auf,
Auto switch pausiert und `whyfy --scan` schlägt mit
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`
fehl. Prüfen Sie, ob ein Wi-Fi-Adapter aktiviert ist und ob der Dienst
NetworkManager oder WLAN AutoConfig läuft; Whyfy erkennt das Funkmodul von selbst
wieder. Dies unterscheidet sich von **Wi-Fi is off** (Wi-Fi ist aus), was bedeutet,
dass ein Funkmodul vorhanden, aber ausgeschaltet ist.

## Downloads überprüfen

Zu jeder Download-Datei gehört eine `.sha256`-Datei mit dem SHA-256-Hash und dem
Dateinamen. Überprüfen Sie den Download, bevor Sie ihn ausführen oder
installieren. Wenn der Hash nicht übereinstimmt, löschen Sie den Download und
laden Sie ihn erneut herunter.

Unter Linux legen Sie den Download und seine `.sha256`-Datei im selben Ordner ab
und führen aus:

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

Unter macOS:

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

Das curl-Installationsskript führt diese Prüfung für Sie aus.

Unter Windows in PowerShell:

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

Oder in der Eingabeaufforderung:

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

Der Hash muss mit dem ersten Teil von
`whyfy-<version>-windows-x64.zip.sha256` übereinstimmen, unabhängig von
Groß-/Kleinschreibung und Leerzeichen.

## Aus dem Quellcode bauen

### macOS

```sh
make cert       # einmalig: erstellt die Signaturidentität "Whyfy Local Dev"
make test       # 94 Tests; ein Mac führt 88 aus und überspringt 6 für Linux und Windows
make install    # baut, installiert nach ~/Applications, aktiviert Starten bei der Anmeldung und startet die App
make package    # baut dist/: DMG, ZIP, Prüfsummen und den gerenderten Homebrew-Cask
```

`make install` legt die App unter `~/Applications/Whyfy.app` ab, das CLI unter
`~/.local/bin/whyfy`, registriert Whyfy als Anmeldeobjekt und öffnet sie. Wenn
macOS beim ersten Start nach Standortzugriff fragt, klicken Sie auf **Allow**
(Erlauben). Wenn macOS meldet, dass das Anmeldeobjekt genehmigt werden muss,
genehmigen Sie es unter **System Settings → General → Login Items**
(Systemeinstellungen → Allgemein → Anmeldeobjekte).

Andere Ziele:

| Ziel | Was es tut |
|---|---|
| `make run` | Baut `build/Whyfy.app` und startet es (für die Entwicklung) |
| `make check` | `blood check` und `blood lint` |
| `make logs` | Verfolgt `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | Deaktiviert Starten bei der Anmeldung, beendet die App, entfernt App und CLI; behält Konfiguration und Protokolle |
| `make package` | Baut die Release-Artefakte DMG/ZIP und den Homebrew-Cask unter `dist/` |
| `make clean` | Entfernt `build/` und die verwaiste Binärdatei im Wurzelverzeichnis |

### Linux x64

Installieren Sie Blood 0.0.27 oder neuer, Clang 16 oder neuer sowie die
Entwicklungs-Header von GTK 3 und libsystemd. Unter Ubuntu und Debian:

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

Die Include-Pfade in `package.blood` passen nur zu Debian und Ubuntu; ein Build
unter Fedora scheitert an `glibconfig.h`. Verwenden Sie auf anderen Distributionen
das Release-`.tar.gz` oder bauen Sie mit `scripts/build-linux-release.sh`, das in
einem Ubuntu-22.04-Container mit Clang 18 baut (benötigt Docker), sodass eine
Binärdatei auf Ubuntu 22.04 und Debian 12 sowie auf neueren Distributionen läuft.
Auf Linux x86_64 baut `scripts/package-linux.sh build/whyfy` das `.tar.gz`, das
`.deb` und deren `.sha256`-Dateien unter `dist/linux/`.

### Windows x64

Die CI baut auf einem Windows-Runner mit Clang/LLVM, den Visual-Studio-C++-Tools
und dem Windows SDK und verwendet die festgelegte Blood-Version 0.0.27. Installieren Sie
Blood 0.0.27 oder neuer und diese Tools und führen Sie dann im
Repository-Wurzelverzeichnis aus:

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Die nativen C-Tests für Windows laufen mit:

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` packt den
Download als `dist/whyfy-<version>-windows-x64.zip` samt `.sha256`-Datei.

## Menüleiste

Klicken Sie auf das Statusobjekt `∞` (mit einem kleinen Signal-Balken-Symbol), um
das Whyfy-Popover zu öffnen. Der Titel zeigt `∞ −46` (aktueller RSSI), `∞ ?`
(nicht verbunden oder blockiert) oder `∞ off` (Wi-Fi ist aus).

Das Popover folgt dem hellen oder dunklen Erscheinungsbild des Systems. Es ist
fast blickdicht, mit einer thematisch gefärbten Basis über einem leichten
Glashinweis, damit Text über jedem Fenster lesbar bleibt:

- **Current network card** (Karte „Aktuelles Netzwerk“): Wi-Fi-Kugel mit einem
  Statuspunkt, Netzwerkname, Signalzustand, Sicherheit und PHY-Modus, großer
  RSSI-Wert und ein 16-Sekunden-Signal-Sparkline. Die Farbe wechselt bei schwachem
  Signal von Petrol zu warmem Bernstein.
- **Scan now / Reconnect tiles** (Kacheln „Jetzt scannen“ / „Neu verbinden“):
  aktualisiert Netzwerke in der Nähe oder verbindet sofort mit dem stärksten
  erlaubten Netzwerk (funktioniert auch bei ausgeschaltetem Auto switch).
- **Auto switch card** (Karte „Automatischer Wechsel“): schaltet den automatischen
  Wechsel ein oder aus; die Beschriftung zeigt, was Whyfy gerade tut (`watching
  saved networks` (gespeicherte Netzwerke werden überwacht), `switching to Home
  5G` (Wechsel zu Home 5G), `stronger network found` (stärkeres Netzwerk
  gefunden), `monitoring only` (nur Überwachung)).
- **Saved nearby list** (Liste „Gespeicherte Netzwerke in der Nähe“): die drei
  stärksten erlaubten Netzwerke des letzten Scans, mit Signalbalken, RSSI und
  Status-Plaketten (`Connected` (Verbunden), `Best` (Bestes)). Während eines Upgrades
  zeigt die Zielzeile, wie viel stärker es ist und ob es bestätigt wird oder der
  Verbindungsaufbau läuft.
- **Start at login pill** (Plakette „Start at login“): schaltet das Anmeldeobjekt um.
- **Logs button and Quit pill** (Logs-Schaltfläche und Quit-Plakette).
- **Permission card** (Berechtigungskarte): erscheint anstelle des Live-Inhalts,
  wenn der Standortzugriff fehlt oder verweigert wurde, mit einer Schaltfläche
  **Open Location Settings…** (Standorteinstellungen öffnen…).

Kurzlebige Hinweise (Verbindungsergebnisse, Scan-Ergebnisse, Konfigurationsfehler)
erscheinen als kleine Plakette über der Fußzeile. Scannen und Verbinden blockieren
das Popover nie: Ein laufender Verbindungsaufbau aktualisiert es weiter, und ein
zweiter Verbindungsaufbau kann erst starten, wenn der erste abgeschlossen ist.

## So funktioniert der Wechsel

Die Regeln liegen in `core.blood` und sind unabhängig vom Betriebssystem. Jeder
Scan liefert eine Beobachtung; der Monitor gibt entweder „nichts tun“ oder
„mit dieser SSID verbinden“ zurück.

1. **Wi-Fi is off** (Wi-Fi ist aus): Whyfy schaltet Wi-Fi nie ein, wechselt nicht
   und scannt nicht. Das Menü meldet, dass Wi-Fi aus ist, bis Sie es wieder
   einschalten.
2. **Failed join backoff** (Backoff nach fehlgeschlagenem Verbindungsaufbau): Nach
   einem fehlgeschlagenen Verbindungsaufbau wartet Whyfy 30 s und verdoppelt die
   Wartezeit mit jedem Fehlschlag bis auf 5 Minuten. Während des Backoffs pausieren
   Scans; manuelle Aktionen funktionieren weiterhin.
3. **Disconnected** (getrennt): Sofort mit dem stärksten erlaubten Netzwerk im Scan
   verbinden. Die Abkühlzeit verzögert keine Wiederverbindung.
4. **Connected** (verbunden): Nur wechseln, wenn all dies zutrifft:
   - das stärkste erlaubte Netzwerk ist eine andere SSID;
   - es ist mindestens `switch_threshold_dbm` besser als das aktuelle Netzwerk
     **auf derselben Scan-Skala**: Beide Werte stammen aus dem Scan und verwenden
     die stärkste BSSID jedes Netzwerks. Der Live-Wert der Schnittstelle liegt auf
     einer anderen Skala und wird nie mit Scan-Werten verglichen. Wenn die
     aktuelle SSID im Scan fehlt (oder nur RSSI 0 hat), wechselt dieser Scan weder
     noch zählt er als Bestätigung, und jeder ausstehende Kandidat wird
     zurückgesetzt;
   - die Abkühlzeit nach der letzten erfolgreichen Verbindung ist abgelaufen;
   - es war in `confirm_scans` aufeinanderfolgenden Scans das stärkste erlaubte
     Netzwerk.

Erlaubte Netzwerke sind die **Whitelist**, wenn sie nicht leer ist, sonst Ihre
**gespeicherten Systemnetzwerke** (gespeicherte macOS-Netzwerke,
NetworkManager-Verbindungen unter Linux oder gespeicherte Wi-Fi-Profile unter
Windows). Einträge mit RSSI 0, leere Namen und `<redacted>`-Namen sind nie
Kandidaten. Doppelte SSIDs werden auf ihre stärkste BSSID zusammengefasst.

Der RSSI des verbundenen Netzwerks wird überall als ein Wert angezeigt:
Menüleistentitel, Hauptkarte, seine Zeile in der Liste „Gespeicherte Netzwerke in
der Nähe“, die
Sparkline-Historie und `whyfy --status`. Er verwendet den stärksten Wert des
aktuellen Netzwerks aus dem letzten Scan, wenn dieser Scan es enthält, und fällt
sonst auf den Live-Wert der Schnittstelle zurück. Die Sparkline-Historie startet
neu, wenn sich die verbundene SSID oder diese Quelle ändert, sodass sie nie
gemischte Skalen darstellt.

## Konfiguration

Optionale Datei:

| System | Pfad |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json` (`$XDG_CONFIG_HOME/whyfy/config.json`, wenn `XDG_CONFIG_HOME` ein absoluter Pfad ist) |
| Windows | `%APPDATA%\Whyfy\config.json` |

Unter Windows erstellt Whyfy den Ordner `%APPDATA%\Whyfy` nicht; erstellen Sie
ihn, bevor Sie `config.example.json` kopieren. Der Linux-Tarball installiert das
Beispiel unter `~/.local/share/whyfy/config.example.json` und das `.deb` unter
`/usr/share/doc/whyfy/config.example.json`.

Fehlende Schlüssel verwenden die Standardwerte unten. Unbekannte Schlüssel werden
ignoriert. Ungültige Werte werden abgelehnt: Whyfy protokolliert den Grund, zeigt
30 Sekunden lang "Config error: using defaults" (Konfigurationsfehler:
Standardwerte werden verwendet) im Menü an und läuft mit den Standardwerten.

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

| Feld | Standard | Gültige Werte | Bedeutung |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` bis `1h` oder Sekunden als Zahl | Zeit zwischen Scans |
| `switch_threshold_dbm` | `10` | Ganzzahl `1`–`60` | Minimale RSSI-Zunahme, die ein Upgrade rechtfertigt |
| `cooldown_period` | `"5m"` | `1s` bis `24h` oder Sekunden als Zahl | Wartezeit nach einer erfolgreichen Verbindung vor einem weiteren Upgrade |
| `whitelist` | `[]` | bis zu 64 SSIDs mit jeweils 1–32 Bytes | Nur mit diesen SSIDs darf eine Verbindung hergestellt werden; leer bedeutet, gespeicherte Netzwerke zu verwenden |
| `confirm_scans` | `3` | Ganzzahl `1`–`20` | Aufeinanderfolgende stärkere Scans vor einem Upgrade |
| `apple_provider` | `false` | boolescher Wert | Für alte Konfigurationen akzeptiert und ignoriert |

Zeitangaben akzeptieren Zeichenketten wie `"300ms"`, `"1m30s"`, `"1.5s"` und
`"1h"`. Zahlen sind Sekunden.

Ein Whitelist-Eintrag muss außerdem ein gespeichertes Netzwerk im System sein, um
sich ohne Passwort damit verbinden zu können: ein gespeichertes macOS-Netzwerk,
eine gespeicherte NetworkManager-Verbindung unter Linux oder ein gespeichertes
Wi-Fi-Profil unter Windows. Die Whitelist schränkt nur ein, was Whyfy auswählen
darf.

## CLI

Das CLI berührt Wi-Fi nie selbst; es spricht mit der laufenden App.

```sh
whyfy --status      # aktueller Status von der App
whyfy --scan        # fordert die App zum Scannen auf; gibt Netzwerke in der Nähe aus
whyfy --help
whyfy --version
```

`--scan` schreibt eine Anfrage nach
`~/Library/Application Support/Whyfy/scan.request` und wartet bis zu 20 Sekunden
auf das Ergebnis der App. Wenn die App nicht läuft, sagt es das. `--status` gibt
`~/Library/Application Support/Whyfy/status.txt` aus, das die App beim Beenden
(Quit) löscht.

Unter Linux sind diese Dateien `~/.local/state/whyfy/scan.request` und
`~/.local/state/whyfy/status.txt` (`$XDG_STATE_HOME/whyfy`, wenn es ein absoluter
Pfad ist). Unter Windows sind es `%LOCALAPPDATA%\Whyfy\scan.request` und
`%LOCALAPPDATA%\Whyfy\status.txt`. In PowerShell führen Sie `.\whyfy.exe` aus dem
Ordner mit `whyfy.exe` aus; in der Eingabeaufforderung führen Sie `whyfy` aus.

`--enable-login` und `--disable-login` werden von `make install`/`uninstall`
verwendet; führen Sie sie über `~/Applications/Whyfy.app/Contents/MacOS/whyfy`
aus. Unter Linux aktivieren oder deaktivieren sie den XDG-Autostart-Eintrag;
unter Windows schalten Sie Start at login im Popover ein oder aus.

## Architektur

Geschrieben in Blood (`.blood`-Dateien) mit kleinen nativen Brücken: zwei
Objective-C-Dateien für macOS-APIs und C-Dateien für Linux- und Windows-APIs.

```text
.
├── main.blood              # Einstieg: startet die App oder verteilt CLI-Modi
├── app.blood               # Event-Loop des Hauptthreads, Job-Zustand, Popover-UI-Modell
├── core.blood              # reine Wechselrichtlinie (keine OS-Aufrufe)
├── config.blood            # JSON-Konfigurationsparser, Dauerparser, Validierung
├── platform.blood          # typisierte Wrapper über die C-Brücke
├── paths.blood             # Dateipfade unter $HOME (je OS)
├── protocol.blood          # JSON-Scan-Ergebnis (CLI) und Popover-UI-Modell
├── cli.blood               # --status, --scan, Helfer für das Anmeldeobjekt
├── app_tests.blood         # 9 Tests für App-Start, Aktualisierung und CLI-Anfragen
├── core_tests.blood        # 28 Tests für Wechsel, RSSI-Skala und Rangfolgeregeln
├── config_tests.blood      # 16 Tests für Konfiguration und Dauer
├── paths_tests.blood       # 20 Tests für Pfadauflösung je OS
├── runtime_tests.blood     # 20 Tests für Laufzeitschleife und Start
├── version_tests.blood     # 1 Test auf VERSION-Konsistenz
├── LICENSE                 # MIT-Lizenz
├── native/whyfy.m          # CoreLocation, CoreWLAN, CoreWiFi-Verbindung, Protokolle, Anmeldeobjekt
├── native/whyfy_ui.m       # benutzerdefiniertes AppKit-Popover: Zeichnen, Hit-Testing, Statusobjekt
├── native/whyfy_mac_theme.h  # macOS-Popover-Palette, geteilt mit dem Kontrasttest
├── native/whyfy_panel_toggle.h  # Richtlinie für Menüleisten-Panel-Umschaltung und Hit-Testing
├── native/linux/           # NetworkManager-Backend, GTK-Popover, StatusNotifierItem-Tray
├── native/windows/         # natives WLAN-Backend, Win32-Popover, Tray-Symbol
├── tests/
│   ├── macos-contrast/contrast_test.c  # Regressionsprüfung des Popover-Kontrasts unter macOS
│   └── macos-toggle/toggle_test.c      # Prüfung der Umschaltrichtlinie des Menüleisten-Panels unter macOS
├── .github/
│   └── CODEOWNERS          # Repository-Eigentümer
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # .deb- und Tarball-Metadaten, Readme-Dateien, Installation/Deinstallation
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # LSUIElement-App-Bundle-Metadaten + Standort-Nutzungstext
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # Blood-Manifest, FFI-Symbole, Frameworks, nativer Quellcode
```

Blood übernimmt jede Entscheidung, die Schleife, den UI-Zustand und das CLI. In
jedem Frame kodiert Blood ein `UiModel` (Haupttext, Signalverlauf, automatische
Beschriftung, sortierte Zeilen, Hinweis) als JSON und übergibt es an
`wf_ui_update`; das native Popover zeichnet nur dieses Modell und meldet Klicks
als Bitmaske zurück. Es enthält keine Wechsel-Logik. Die Linux-UI ist GTK 3 mit
Cairo/Pango-Zeichnung und einem StatusNotifierItem-Tray über GIO D-Bus; die
Windows-UI ist Win32 mit Direct2D/DirectWrite-Zeichnung und einem
Symbol im Benachrichtigungsbereich. Unsere eigenen `extern service`-Deklarationen
passen direkt zur C-ABI, daher hängt das Projekt nicht vom `objc`-Paket von Blood
ab (das nur für den Workspace gilt und zum Zeitpunkt des Schreibens für externe
Pakete abgelehnt wird).

Scans und Verbindungsaufbauten verwenden undurchsichtige Handles, die von der Brücke erstellt
und von Blood abgefragt werden, während `ui_pump` dazwischen die Ereignisschleife
am Leben hält. `monitor.decide` bleibt rein, weshalb die Wechselregeln ohne
echtes Wi-Fi getestet werden.

## Was getestet wurde

- **macOS:** auf echter Hardware. Das Live-Verhalten wurde auf dem Entwicklungs-Mac
  verifiziert: Standortberechtigung über Neubuilds hinweg, echte SSID/RSSI-Scans,
  automatische Wiederverbindung nach Trennung, automatischer Wechsel zwischen zwei
  gespeicherten Netzwerken in beide Richtungen und CLI-Status/Scan gegen die
  laufende App.
- **Linux:** mit simuliertem Wi-Fi (`mac80211_hwsim`-Funkgeräte und hostapd) und
  dem echten NetworkManager auf einem virtuellen Bildschirm (Xvfb). Linux wurde
  nicht auf echter Wi-Fi-Hardware oder in einer echten Desktop-Sitzung getestet.
  Die Release-Binärdatei wurde auf Ubuntu 22.04 und 24.04, Debian 12 und 13 sowie
  Fedora 45 geprüft, und die Pakete wurden auf Ubuntu 24.04 installiert,
  aktualisiert und entfernt.
- **Windows:** nur mit simuliertem Wi-Fi, auf Build-Maschinen ohne Wi-Fi-Adapter.
  Windows wurde nicht auf einem echten Wi-Fi-PC getestet.

Fehlerberichte sind willkommen unter
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues).
Bitte geben Sie die Whyfy-Version (`whyfy --version`), Ihr Betriebssystem und Ihre
Desktop- oder Windows-Version, was Sie getan haben, was passiert ist und die
relevanten Protokollzeilen an. Entfernen oder ersetzen Sie Wi-Fi-Netzwerknamen
(SSIDs), BSSIDs und alle persönlichen Angaben, bevor Sie Protokolle oder
Screenshots veröffentlichen.

## Bekannte Einschränkungen

- **CoreWiFi ist ein privates Framework.** Es wurde unter macOS 27.2 verifiziert.
  Es kann sich in jedem macOS-Update ändern oder verschwinden. Whyfy prüft jede
  Klasse und jeden Selektor vor der Verwendung und fällt auf `networksetup`
  zurück; wenn keines von beiden eine Verbindung herstellen kann, wird der Fehler mit Backoff
  protokolliert. Nur gespeicherte persönliche Netzwerke (PSK) im Systemmodus sind
  für den privaten Pfad zulässig.
- **Die Standortberechtigung ist an die Signatur gebunden.** Ad-hoc-Signierung
  verliert die Freigabe bei jedem Neubuild, weshalb die App mit dem lokalen
  Zertifikat aus `make cert` signiert wird. Das Entfernen des Zertifikats oder
  eine Änderung der Bundle-ID bedeutet, dass Sie den Standortzugriff erneut
  genehmigen müssen.
- **Release-Builds sind noch nicht notariell beglaubigt.** Dieser Mac hat kein
  Apple-Developer-ID-Zertifikat, daher verwenden DMG/ZIP das lokale Zertifikat und
  der Homebrew-Cask entfernt die Quarantäne nach der Installation. Für Downloads, die Gatekeeper ohne Warnung akzeptiert, bauen Sie mit einer
  Developer-ID-Application-Identität
  (`SIGN_ID`, `SIGN_FLAGS="--timestamp --options runtime"`), notarisieren Sie mit
  `NOTARIZE=1 NOTARY_PROFILE=... make package` und veröffentlichen Sie das
  resultierende DMG im selben Release.
- **Start at login** verwendet `SMAppService`. Wenn macOS "requires approval"
  (Genehmigung erforderlich) meldet, genehmigen Sie Whyfy unter
  **System Settings → General → Login Items** (Systemeinstellungen → Allgemein →
  Anmeldeobjekte).
- **Die Statusdatei kann veraltet sein**, wenn die App gewaltsam beendet statt
  ordnungsgemäß geschlossen wird; `--status` gibt aus, was darin steht, bis die App
  wieder läuft.
- **Ein fehlgeschlagener Linux-Verbindungsaufbau kann so lange blockieren, dass
  `--scan` in ein Timeout läuft.** Die Rückkehr zum alten Netzwerk nach einem
  fehlgeschlagenen Verbindungsaufbau kann bis zu etwa 15 s dauern. Wenn
  `whyfy --scan` während eines solchen Verbindungsaufbaus in ein Timeout läuft,
  führen Sie es erneut aus.
- **Echte Linux- und Windows-Wi-Fi-Hardware ist ungetestet.** Linux wurde mit
  simulierten Funkgeräten und Windows nur mit simuliertem Wi-Fi getestet.
- **Tests decken die Regeln und die Konfiguration ab, nicht Live-Wi-Fi.**
  Live-Verhalten auf dem Entwicklungs-Mac verifiziert: Standortberechtigung über
  Neubuilds hinweg, echte SSID/RSSI-Scans, automatische Wiederverbindung nach
  Trennung, automatischer Wechsel zwischen zwei gespeicherten Netzwerken in beide
  Richtungen und CLI-Status/Scan gegen die laufende App.

## Lizenz

MIT. Siehe [LICENSE](../../LICENSE).

## Mitwirken

Öffnen Sie für größere Änderungen zuerst ein Issue. Um eine Änderung einzureichen,
forken Sie das Repository und öffnen Sie einen Pull Request gegen `main`. Alle
Prüfungen müssen bestehen, und der Eigentümer genehmigt vor dem Merge. Tragen Sie
keine echten Netzwerknamen in Code, Protokolle oder Screenshots ein. Übersetzungen
liegen in `docs/readme`; eine Änderung an der englischen README erfordert nicht, dass alle
davon im selben Pull Request aktualisiert werden.
