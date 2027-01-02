[English](../../README.md) | [简体中文](README.zh-CN.md) | [Español](README.es.md) | Français | [Português (Brasil)](README.pt-BR.md) | [Deutsch](README.de.md) | [日本語](README.ja.md)

> Ceci est une traduction du README en anglais. En cas de divergence, le README en anglais fait référence. Les corrections sont bienvenues via une pull request.

# Whyfy

Un commutateur Wi-Fi écrit en [Blood](https://github.com/anomalyco/blood) pour
macOS, Linux et Windows. Il réside dans la barre de menus sur macOS et dans la
zone de notification système sur Linux et Windows, surveille votre connexion
Wi-Fi actuelle et bascule vers un réseau enregistré plus fort lorsque la
réception faiblit. Il se reconnecte automatiquement lorsque la connexion est
perdue.

| Système | Comment installer | État |
|---|---|---|
| macOS 15+ (Apple Silicon) | cask Homebrew, installateur curl ou DMG/ZIP depuis [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Stable |
| Linux x64 | `.deb` ou `.tar.gz` depuis [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Nouveau |
| Windows 10 et 11 (x64) | `.zip` depuis [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Expérimental |

Whyfy est une seule application qui peut démarrer à l'ouverture de session ; il
n'y a pas de démon séparé à lancer ni à surveiller.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="La fenêtre contextuelle Whyfy, montrant le réseau actuel et son signal, l'interrupteur Auto switch et les réseaux enregistrés à proximité">
  </picture>
</p>

## Prérequis

### macOS

- macOS 15 ou version ultérieure sur Apple Silicon (développé et testé sur
  macOS 27.2)
- Blood 0.0.27 ou version ultérieure et Xcode Command Line Tools
- Une identité de signature de code locale pour que macOS conserve
  l'autorisation de localisation entre les reconstructions

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- Linux x86-64 avec glibc 2.35 ou version ultérieure et GLib 2.72 ou version
  ultérieure
- GTK 3 (3.24.33 ou version ultérieure), GIO, Cairo/Pango et libsystemd
- NetworkManager gérant l'adaptateur Wi-Fi
- Fonctionne sur Ubuntu 22.04 et 24.04, Debian 12 et 13, et Fedora 45

### Windows 10 et 11 (x64)

- Windows 10 ou 11 en x64
- Le Microsoft Visual C++ Redistributable (x64) gratuit, lié ci-dessous dans
  [Installer](#windows-10-et-11-x64)

## Installer

### Installer avec un agent d'IA

Pour qu'un agent de programmation IA installe ou mette à jour Whyfy, copiez ce prompt :

> Installez Whyfy pour moi sur cet ordinateur. Suivez les instructions à l'adresse
> https://raw.githubusercontent.com/inuoshios/whyfy/main/INSTALL.md
> et indiquez la version installée, ce que vous avez vérifié et ce que je dois encore faire.

### macOS (Apple Silicon)

Avec Homebrew. Les versions récentes de Homebrew vous demandent de faire
confiance une fois à un tap tiers :

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

Ou installez avec curl. Cela télécharge la dernière version GitHub, vérifie sa
somme de contrôle SHA-256, installe `Whyfy.app` dans `/Applications` (ou
`~/Applications` si ce dossier n'est pas accessible en écriture), supprime
l'attribut de mise en quarantaine, crée un lien vers le CLI `whyfy` et ouvre
l'application :

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

L'installateur accepte aussi `WHYFY_VERSION=1.1.1` pour épingler une version et
`WHYFY_NO_OPEN=1` pour éviter d'ouvrir l'application.

Ou téléchargez le DMG ou le ZIP depuis
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) et faites glisser
`Whyfy.app` vers Applications. Les compilations sont actuellement signées avec
un certificat local plutôt que notariées ; le cask Homebrew et l'installateur
curl suppriment l'attribut de mise en quarantaine pour vous. Pour un
téléchargement manuel, faites un clic droit sur `Whyfy.app` et choisissez
**Open** (Ouvrir) la première fois.

### Linux x64

Téléchargez la dernière version depuis
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) et vérifiez-la
d'abord avec son fichier `.sha256`. Utilisez `whyfy_<version>_amd64.deb` sur
Ubuntu et Debian, ou `whyfy-<version>-linux-x64.tar.gz` sur toute distribution
prise en charge, y compris Fedora. Whyfy utilise NetworkManager pour lire les
réseaux et s'y connecter, et ne se connecte qu'aux connexions déjà enregistrées
dans NetworkManager.

Depuis le `.deb` :

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

Cela installe `/usr/bin/whyfy`, une entrée de bureau et la documentation.
Démarrez Whyfy depuis le menu des applications, ou exécutez :

```sh
/usr/bin/whyfy
```

Pour passer à une version plus récente, quittez Whyfy, téléchargez le nouveau
`.deb` et exécutez `sudo apt install ./whyfy_<new-version>_amd64.deb`. Pour le
supprimer :

```sh
sudo apt remove whyfy
```

La suppression du paquet conserve votre configuration et vos journaux. Si le
démarrage à l'ouverture de session était activé, désactivez-le avant de
supprimer, ou supprimez `~/.config/autostart/whyfy.desktop` ; l'entrée est
ignorée tant que `/usr/bin/whyfy` est absent et fonctionne à nouveau après une
réinstallation.

Depuis le `.tar.gz` :

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` installe pour l'utilisateur actuel sous `~/.local` et n'a pas
besoin de root. Démarrez Whyfy depuis le menu des applications, ou exécutez :

```sh
~/.local/bin/whyfy
```

Pour mettre à jour, quittez Whyfy, extrayez la nouvelle archive et exécutez
`./install.sh` à nouveau. Pour le supprimer, quittez Whyfy et exécutez
`./uninstall.sh` depuis l'archive extraite. `uninstall.sh` supprime les fichiers
installés et l'entrée de démarrage automatique, et conserve `~/.config/whyfy` et
`~/.local/state/whyfy`. Les deux scripts refusent de s'exécuter en tant que root.

Le démarrage à l'ouverture de session s'active ou se désactive dans la fenêtre
contextuelle, ou avec :

```sh
whyfy --enable-login
whyfy --disable-login
```

Pour le `.deb`, utilisez `/usr/bin/whyfy --enable-login` et
`/usr/bin/whyfy --disable-login` ; pour l'archive tar, utilisez
`~/.local/bin/whyfy` si ce dossier n'est pas dans votre `PATH`. L'entrée de
démarrage automatique est `~/.config/autostart/whyfy.desktop`.

La configuration est lue depuis `~/.config/whyfy/config.json` (ou
`$XDG_CONFIG_HOME/whyfy/config.json` lorsque `XDG_CONFIG_HOME` est un chemin
absolu). Les journaux sont écrits dans
`~/.local/state/whyfy/logs/whyfy.log` (ou
`$XDG_STATE_HOME/whyfy/logs/whyfy.log` lorsque `XDG_STATE_HOME` est un chemin
absolu). La configuration d'exemple se trouve dans
`~/.local/share/whyfy/config.example.json` pour l'archive tar et
`/usr/share/doc/whyfy/config.example.json` pour le `.deb` :

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

Pour le `.deb`, exécutez plutôt
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json`.

Notes sur la zone de notification et le bureau :

- Sous GNOME, la zone de notification nécessite l'extension AppIndicator (Ubuntu
  l'inclut). D'après le comportement publié de ces bureaux, un clic ouvre le menu
  de la zone de notification et un double-clic ouvre la fenêtre contextuelle sous
  GNOME ; sous KDE et bureaux similaires, un clic ouvre la fenêtre contextuelle.
  Ces actions au clic sont attendues, mais n'ont pas été testées dans une
  véritable session de bureau.
- Sous Wayland, le bureau décide où apparaît la fenêtre contextuelle.
- Si un mot de passe enregistré est incorrect ou manquant, le bureau peut le
  demander.
- NetworkManager rapporte la force du signal sous forme de valeur de qualité de
  0 à 100. Whyfy la convertit en -100 à -40 dBm, de sorte que les signaux plus
  forts qu'environ -40 dBm s'affichent tous comme -40.
- Si aucun hôte de zone de notification n'est disponible, la fenêtre contextuelle
  s'ouvre à la place comme une fenêtre normale.

### Windows 10 et 11 (x64)

Téléchargez `whyfy-<version>-windows-x64.zip` depuis
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) et vérifiez-le
d'abord avec son fichier `.sha256`. Le zip contient `whyfy.exe`, `readme.txt`,
`config.example.json` et `LICENSE`.

Whyfy a besoin du Microsoft Visual C++ Redistributable (x64) gratuit. Il n'est
pas inclus dans le zip, mais beaucoup de PC Windows l'ont déjà. S'il manque,
Windows affiche une erreur indiquant `VCRUNTIME140.dll was not found` et
`whyfy.exe` ne démarre pas. Installez-le depuis le lien officiel de Microsoft :

<https://aka.ms/vc14/vc_redist.x64.exe>

La version Windows n'est pas signée. Lorsque vous démarrez
`whyfy.exe`, Microsoft Defender SmartScreen peut afficher « Windows protected
your PC » ou indiquer qu'il a empêché le démarrage d'une application non
reconnue. Cliquez sur **More info** (Plus d'informations), puis sur
**Run anyway** (Exécuter quand même). Votre navigateur peut aussi avertir que le
fichier n'est pas fréquemment téléchargé ; ne le conservez que si vous l'avez
téléchargé depuis les GitHub Releases de ce projet.

Décompressez tout le dossier et exécutez `whyfy.exe`. Une icône apparaît dans la
zone de notification système (vous devrez peut-être cliquer sur la petite flèche
près de l'horloge). Cliquez sur l'icône pour ouvrir la fenêtre contextuelle, où
vous pouvez activer ou désactiver Auto switch, lancer une analyse, vous
reconnecter, activer ou désactiver Start at login, ouvrir le fichier journal ou
quitter. Whyfy n'active ni ne désactive jamais le Wi-Fi.

Sur Windows 11 24H2 et versions ultérieures, Windows peut vous demander
d'autoriser l'accès à la localisation avant que Whyfy puisse lire les noms des
réseaux Wi-Fi. Si la fenêtre contextuelle affiche un bouton Location, cliquez
dessus et autorisez l'accès à la localisation pour Whyfy.

La configuration est facultative dans `%APPDATA%\Whyfy\config.json`. Whyfy ne
crée pas le dossier `%APPDATA%\Whyfy` ; créez-le avant de copier l'exemple :

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

Les journaux et l'état d'exécution sont conservés dans
`%LOCALAPPDATA%\Whyfy` ; le fichier journal est
`%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`. Le bouton Logs de la fenêtre contextuelle
l'ouvre.

Pour supprimer Whyfy :

1. Ouvrez la fenêtre contextuelle depuis l'icône de la zone de notification et
   désactivez Start at login.
2. Cliquez sur Quit dans la fenêtre contextuelle.
3. Supprimez le dossier où vous avez décompressé Whyfy.
4. Facultativement, supprimez `%APPDATA%\Whyfy` et `%LOCALAPPDATA%\Whyfy`.

Il n'y a ni installateur ni entrée de désinstallation dans les Paramètres
Windows. Si vous avez activé Start at login et supprimé l'application sans
l'avoir désactivé auparavant, supprimez la valeur `Whyfy` sous
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## Wi-Fi indisponible

Sous Linux et Windows, Whyfy affiche **Wi-Fi unavailable** (Wi-Fi indisponible)
(avec **No adapter or service** (Aucun adaptateur ni service) en dessous)
lorsqu'il ne trouve aucun adaptateur Wi-Fi utilisable ou que le service Wi-Fi ne
fonctionne pas : NetworkManager sous Linux, WLAN AutoConfig sous Windows. Whyfy
ne devine pas lequel. Tant que cela dure, Whyfy n'analyse ni ne se reconnecte,
Auto switch est en pause et `whyfy --scan` échoue avec
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`.
Vérifiez qu'un adaptateur Wi-Fi est activé et que le service NetworkManager ou
WLAN AutoConfig fonctionne ; Whyfy détecte à nouveau la radio tout seul. C'est
différent de **Wi-Fi is off** (Wi-Fi désactivé), qui signifie qu'une radio est
présente mais éteinte.

## Vérifier les téléchargements

Chaque téléchargement est accompagné d'un fichier `.sha256` contenant le hachage
SHA-256 et le nom du fichier. Vérifiez le téléchargement avant de
l'exécuter ou de l'installer. Si le hachage ne correspond pas, supprimez le
téléchargement et récupérez-le à nouveau.

Sous Linux, placez le téléchargement et son fichier `.sha256` dans le même
dossier et exécutez :

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

Sous macOS :

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

L'installateur curl effectue cette vérification pour vous.

Sous Windows, dans PowerShell :

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

Ou dans l'invite de commandes :

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

Le hachage doit correspondre à la première partie de
`whyfy-<version>-windows-x64.zip.sha256`, en ignorant les majuscules/minuscules
et les espaces.

## Compiler depuis les sources

### macOS

```sh
make cert       # une fois : crée l'identité de signature "Whyfy Local Dev"
make test       # 94 tests ; un Mac en exécute 88 et en ignore 6 pour Linux et Windows
make install    # compile, installe dans ~/Applications, active le démarrage à l'ouverture de session et lance l'app
make package    # construit dist/ : DMG, ZIP, sommes de contrôle et le cask Homebrew généré
```

`make install` place l'application dans `~/Applications/Whyfy.app`, le CLI dans
`~/.local/bin/whyfy`, enregistre Whyfy comme élément d'ouverture de session et
l'ouvre. Si macOS demande l'accès à la localisation au premier lancement,
cliquez sur **Allow** (Autoriser). Si macOS indique que l'élément d'ouverture de
session nécessite une approbation, approuvez-le dans
**System Settings → General → Login Items** (Réglages Système → Général →
Éléments d'ouverture).

Autres cibles :

| Cible | Ce qu'elle fait |
|---|---|
| `make run` | Compile `build/Whyfy.app` et le lance (pour le développement) |
| `make check` | `blood check` et `blood lint` |
| `make logs` | Suit `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | Désactive le démarrage à l'ouverture de session, quitte, supprime l'app et le CLI ; conserve la configuration et les journaux |
| `make package` | Construit les artefacts de version DMG/ZIP et le cask Homebrew sous `dist/` |
| `make clean` | Supprime `build/` et le binaire isolé à la racine |

### Linux x64

Installez Blood 0.0.27 ou version ultérieure, Clang 16 ou version ultérieure, et
les en-têtes de développement GTK 3 et libsystemd. Sur Ubuntu et Debian :

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

Les chemins d'inclusion dans `package.blood` ne conviennent qu'à Debian et
Ubuntu ; une compilation sous Fedora échoue sur `glibconfig.h`. Sur d'autres
distributions, utilisez le `.tar.gz` de version ou compilez avec
`scripts/build-linux-release.sh`, qui compile dans un conteneur Ubuntu 22.04 avec
Clang 18 (nécessite Docker), afin qu'un seul binaire fonctionne sur Ubuntu 22.04
et Debian 12 ainsi que sur les distributions plus récentes. Sous Linux x86_64,
`scripts/package-linux.sh build/whyfy` construit le `.tar.gz`, le `.deb` et leurs
fichiers `.sha256` sous `dist/linux/`.

### Windows x64

La CI compile sur un runner Windows avec Clang/LLVM, les outils Visual Studio
C++ et le Windows SDK, en utilisant la version épinglée de Blood 0.0.27. Installez Blood 0.0.27
ou version ultérieure et ces outils, puis exécutez depuis la racine du dépôt :

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Les tests C natifs Windows s'exécutent avec :

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` empaquette le
téléchargement sous la forme `dist/whyfy-<version>-windows-x64.zip` avec son
fichier `.sha256`.

## Barre de menus

Cliquez sur l'élément de barre d'état `∞` (avec un petit glyphe de barres de
signal) pour ouvrir la fenêtre contextuelle Whyfy. Le titre affiche `∞ −46` (RSSI
actuel), `∞ ?` (non connecté ou bloqué) ou `∞ off` (Wi-Fi désactivé).

La fenêtre contextuelle suit l'apparence claire ou sombre du système. Elle est
presque opaque, avec une base colorée selon le thème par-dessus un léger effet de
verre pour que le texte reste lisible sur n'importe quelle fenêtre :

- **Current network card** (carte Réseau actuel) : orbe Wi-Fi avec un point
  d'état, nom du réseau, état du signal, sécurité et mode PHY, grand RSSI et une
  mini-courbe du signal sur 16 secondes. La couleur passe du vert d'eau à l'ambre
  chaud lorsque le signal est faible.
- **Scan now / Reconnect tiles** (tuiles Analyser maintenant / Se reconnecter) :
  actualise les réseaux à proximité, ou se connecte immédiatement au réseau
  autorisé le plus fort (fonctionne même avec Auto switch désactivé).
- **Auto switch card** (carte Bascule automatique) : active ou désactive la
  bascule automatique ; sa légende montre ce que fait Whyfy (`watching saved
  networks` (surveillance des réseaux enregistrés), `switching to Home 5G`
  (bascule vers Home 5G), `stronger network found` (réseau plus fort trouvé),
  `monitoring only` (surveillance uniquement)).
- **Saved nearby list** (liste Réseaux enregistrés à proximité) : les trois
  réseaux autorisés les plus forts de la dernière analyse, avec barres de signal,
  RSSI et pastilles d'état (`Connected` (Connecté), `Best` (Meilleur)). Pendant
  une amélioration, la ligne cible indique de combien le signal est plus fort et
  si elle confirme ou se connecte.
- **Start at login pill** (pastille Start at login) : active ou désactive
  l'élément d'ouverture de session.
- **Logs button and Quit pill** (bouton Journaux et pastille Quitter).
- **Permission card** (carte Autorisation) : apparaît à la place du contenu en
  direct lorsque l'accès à la localisation est manquant ou refusé, avec un bouton
  **Open Location Settings…** (Ouvrir les réglages de localisation…).

Les avis de courte durée (résultats de connexion, résultats d'analyse, erreurs
de configuration) apparaissent sous forme de petite pastille au-dessus du pied de
page. L'analyse et la connexion ne bloquent jamais la fenêtre contextuelle : une
connexion continue de l'actualiser et une deuxième connexion ne peut pas démarrer
avant la fin de la première.

## Fonctionnement de la bascule

Les règles se trouvent dans `core.blood` et sont indépendantes du système
d'exploitation. Chaque analyse produit une observation ; le moniteur renvoie soit
« ne rien faire », soit « se connecter à ce SSID ».

1. **Wi-Fi is off** (Wi-Fi désactivé) : Whyfy n'active jamais le Wi-Fi, ne bascule
   pas et n'analyse pas. Le menu indique que le Wi-Fi est désactivé jusqu'à ce que
   vous le réactiviez.
2. **Failed join backoff** (attente après échec de connexion) : après un échec de
   connexion, il attend 30 s, en doublant à chaque échec jusqu'à 5 minutes. Les
   analyses sont suspendues pendant l'attente ; les actions manuelles fonctionnent
   toujours.
3. **Disconnected** (déconnecté) : connectez-vous immédiatement au réseau autorisé
   le plus fort de l'analyse. Le temps de refroidissement ne retarde pas la
   reconnexion.
4. **Connected** (connecté) : ne passe à un autre réseau que si toutes ces
   conditions sont réunies :
   - le réseau autorisé le plus fort est un SSID différent ;
   - il est au moins `switch_threshold_dbm` meilleur que le réseau actuel **sur
     la même échelle d'analyse** : les deux valeurs proviennent de l'analyse, en
     utilisant le BSSID le plus fort de chaque réseau. La lecture en direct de
     l'interface est sur une autre échelle et n'est jamais comparée aux valeurs
     d'analyse. Si le SSID actuel est absent de l'analyse (ou n'a qu'un RSSI de
     0), cette analyse ne bascule pas et ne compte pas comme confirmation, et
     tout candidat en attente est réinitialisé ;
   - le temps de refroidissement après la dernière connexion réussie est écoulé ;
   - il a été le réseau autorisé le plus fort sur `confirm_scans` analyses
     consécutives.

Les réseaux autorisés sont la **liste blanche** lorsqu'elle n'est pas vide, sinon
vos **réseaux système enregistrés** (réseaux enregistrés de macOS, connexions
NetworkManager sous Linux ou profils Wi-Fi enregistrés sous Windows). Les entrées
avec un RSSI de 0, les noms vides et les noms `<redacted>` ne sont jamais
candidats. Les SSID en double sont fusionnés sur leur BSSID le plus fort.

Le RSSI du réseau connecté s'affiche comme une seule valeur partout : titre de la
barre de menus, carte principale, sa ligne dans la liste « Réseaux enregistrés à
proximité », l'historique de la
mini-courbe et `whyfy --status`. Il utilise la lecture la plus forte du réseau
actuel dans la dernière analyse lorsque celle-ci le contient, et revient sinon à
la lecture en direct de l'interface. L'historique de la mini-courbe redémarre
lorsque le SSID connecté ou cette source change, afin de ne jamais afficher
des échelles mélangées.

## Configuration

Fichier facultatif :

| Système | Chemin |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json` (`$XDG_CONFIG_HOME/whyfy/config.json` lorsque `XDG_CONFIG_HOME` est un chemin absolu) |
| Windows | `%APPDATA%\Whyfy\config.json` |

Sous Windows, Whyfy ne crée pas le dossier `%APPDATA%\Whyfy` ; créez-le avant de
copier `config.example.json`. L'archive tar Linux installe l'exemple dans
`~/.local/share/whyfy/config.example.json` et le `.deb` dans
`/usr/share/doc/whyfy/config.example.json`.

Les clés absentes utilisent les valeurs par défaut ci-dessous. Les clés inconnues
sont ignorées. Les valeurs invalides sont rejetées : Whyfy journalise la raison,
affiche "Config error: using defaults" (Erreur de configuration : utilisation des
valeurs par défaut) dans le menu pendant 30 secondes et s'exécute avec les valeurs
par défaut.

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

| Champ | Valeur par défaut | Valeurs valides | Signification |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` à `1h`, ou des secondes sous forme de nombre | Temps entre les analyses |
| `switch_threshold_dbm` | `10` | entier `1`–`60` | Gain RSSI minimal justifiant une amélioration |
| `cooldown_period` | `"5m"` | `1s` à `24h`, ou des secondes sous forme de nombre | Attente après une connexion réussie avant une autre amélioration |
| `whitelist` | `[]` | jusqu'à 64 SSID, chacun de 1 à 32 octets | On ne peut se connecter qu'à ces SSID ; vide signifie utiliser les réseaux enregistrés |
| `confirm_scans` | `3` | entier `1`–`20` | Analyses consécutives plus fortes avant une amélioration |
| `apple_provider` | `false` | booléen | Accepté et ignoré pour les anciennes configurations |

Les durées acceptent des chaînes comme `"300ms"`, `"1m30s"`, `"1.5s"` et
`"1h"`. Les nombres sont des secondes.

Une entrée de la liste blanche doit aussi être un réseau enregistré dans le
système pour pouvoir s'y connecter sans mot de passe : un réseau enregistré macOS,
une connexion NetworkManager enregistrée sous Linux ou un profil Wi-Fi enregistré
sous Windows. La liste blanche ne fait que restreindre ce que Whyfy est autorisé à
choisir.

## CLI

Le CLI ne touche jamais au Wi-Fi lui-même ; il parle à l'application en cours
d'exécution.

```sh
whyfy --status      # état actuel fourni par l'application
whyfy --scan        # demande à l'application d'analyser ; affiche les réseaux à proximité
whyfy --help
whyfy --version
```

`--scan` écrit une demande dans
`~/Library/Application Support/Whyfy/scan.request` et attend jusqu'à 20 secondes
le résultat de l'application. Si l'application ne fonctionne pas, il le dit.
`--status` imprime `~/Library/Application Support/Whyfy/status.txt`, que
l'application supprime à la fermeture.

Sous Linux, ces fichiers sont `~/.local/state/whyfy/scan.request` et
`~/.local/state/whyfy/status.txt` (`$XDG_STATE_HOME/whyfy` lorsqu'il s'agit d'un
chemin absolu). Sous Windows, ce sont `%LOCALAPPDATA%\Whyfy\scan.request` et
`%LOCALAPPDATA%\Whyfy\status.txt`. Dans PowerShell, exécutez `.\whyfy.exe` depuis
le dossier contenant `whyfy.exe` ; dans l'invite de commandes, exécutez `whyfy`.

`--enable-login` et `--disable-login` sont utilisés par `make install`/`uninstall`
; exécutez-les via `~/Applications/Whyfy.app/Contents/MacOS/whyfy`. Sous Linux,
ils activent ou désactivent l'entrée de démarrage automatique XDG ; sous Windows,
activez ou désactivez Start at login dans la fenêtre contextuelle.

## Architecture

Écrit en Blood (fichiers `.blood`) avec de petits ponts natifs : deux fichiers
Objective-C pour les API macOS et des fichiers C pour les API Linux et Windows.

```text
.
├── main.blood              # entrée : lance l'app ou distribue les modes du CLI
├── app.blood               # boucle d'événements du thread principal, état des tâches, modèle d'UI de la fenêtre contextuelle
├── core.blood              # politique de bascule pure (aucun appel à l'OS)
├── config.blood            # analyse de la configuration JSON, analyse des durées, validation
├── platform.blood          # enveloppes typées autour du pont C
├── paths.blood             # emplacements de fichiers sous $HOME (par OS)
├── protocol.blood          # résultat d'analyse JSON (CLI) et modèle d'UI de la fenêtre contextuelle
├── cli.blood               # --status, --scan, assistants d'élément d'ouverture de session
├── app_tests.blood         # 9 tests de démarrage de l'app, d'actualisation et de requêtes CLI
├── core_tests.blood        # 28 tests de bascule, d'échelle RSSI et de règles de classement
├── config_tests.blood      # 16 tests de configuration et de durée
├── paths_tests.blood       # 20 tests de résolution de chemins par OS
├── runtime_tests.blood     # 20 tests de boucle d'exécution et de démarrage
├── version_tests.blood     # 1 test de cohérence de VERSION
├── LICENSE                 # licence MIT
├── native/whyfy.m          # CoreLocation, CoreWLAN, connexion CoreWiFi, journaux, élément d'ouverture de session
├── native/whyfy_ui.m       # fenêtre contextuelle AppKit personnalisée : dessin, détection des clics, élément de barre d'état
├── native/whyfy_mac_theme.h  # palette de la fenêtre contextuelle macOS partagée avec le test de contraste
├── native/whyfy_panel_toggle.h  # politique de bascule et de détection des clics du panneau de la barre de menus
├── native/linux/           # backend NetworkManager, fenêtre contextuelle GTK, tray StatusNotifierItem
├── native/windows/         # backend WLAN natif, fenêtre contextuelle Win32, icône de zone de notification
├── tests/
│   ├── macos-contrast/contrast_test.c  # contrôle de régression du contraste de la fenêtre contextuelle macOS
│   └── macos-toggle/toggle_test.c      # contrôle de la politique de bascule du panneau de la barre de menus macOS
├── .github/
│   └── CODEOWNERS          # propriétaire du dépôt
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # métadonnées .deb et archive tar, fichiers readme, installation/désinstallation
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # métadonnées du paquet d'application LSUIElement + texte d'utilisation de la localisation
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # manifeste Blood, symboles FFI, frameworks, source natif
```

Blood gère chaque décision, la boucle, l'état de l'UI et le CLI. À chaque cycle,
Blood encode un `UiModel` (texte principal, historique du signal, légende
automatique, lignes classées, avis) en JSON et le transmet à `wf_ui_update` ; la
fenêtre contextuelle native dessine uniquement ce modèle et renvoie les clics sous
forme de masque de bits. Elle n'a aucune logique de bascule. L'UI Linux est GTK 3
avec dessin Cairo/Pango et une zone de notification StatusNotifierItem via GIO
D-Bus ; l'UI Windows est Win32 avec dessin Direct2D/DirectWrite et une icône dans
la zone de notification. Nos propres déclarations `extern service` correspondent
directement à l'ABI C, le projet ne dépend donc pas du paquet `objc` de Blood
(réservé à l'espace de travail et refusé pour les paquets externes au moment de la
rédaction).

Les analyses et les connexions utilisent des handles opaques créés par le pont et
interrogés depuis Blood, `ui_pump` maintenant la boucle d'exécution en vie
entre-temps. `monitor.decide` reste pur, c'est pourquoi les règles de bascule sont
testées sans vrai Wi-Fi.

## Ce qui a été testé

- **macOS :** sur du matériel réel. Le comportement en direct a été vérifié sur le
  Mac de développement : autorisation de localisation entre les reconstructions,
  vraies analyses SSID/RSSI, reconnexion automatique après déconnexion, bascule
  automatique entre deux réseaux enregistrés dans les deux sens, et état/analyse
  du CLI face à l'application en cours d'exécution.
- **Linux :** avec du Wi-Fi simulé (radios `mac80211_hwsim` et hostapd) et le vrai
  NetworkManager sur un écran virtuel (Xvfb). Linux n'a pas été testé sur du vrai
  matériel Wi-Fi ni dans une véritable session de bureau. Le binaire de release a
  été vérifié sur Ubuntu 22.04 et 24.04, Debian 12 et 13 et Fedora 45, et les
  paquets ont été installés, mis à jour et supprimés sur Ubuntu 24.04.
- **Windows :** uniquement avec du Wi-Fi simulé, sur des machines de compilation
  sans adaptateur Wi-Fi. Windows n'a pas été testé sur un vrai PC Wi-Fi.

Les rapports de bogues sont les bienvenus sur
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues).
Veuillez indiquer la version de Whyfy (`whyfy --version`), votre système
d'exploitation et la version du bureau ou de Windows, ce que vous avez fait, ce
qui s'est passé et les lignes de journal pertinentes. Supprimez ou remplacez les
noms de réseaux Wi-Fi (SSID), les BSSID et toute donnée personnelle avant de
publier des journaux ou des captures d'écran.

## Limites connues

- **CoreWiFi est un framework privé.** Il a été vérifié sur macOS 27.2. Il peut
  changer ou disparaître dans n'importe quelle mise à jour de macOS. Whyfy vérifie
  chaque classe et sélecteur avant utilisation et se rabat sur `networksetup` ; si
  aucun des deux ne peut se connecter, l'échec est journalisé et une temporisation est appliquée.
  Seuls les réseaux personnels (PSK) enregistrés en mode système sont éligibles au
  chemin privé.
- **L'autorisation de localisation est liée à la signature.** La signature ad hoc
  perd l'autorisation à chaque reconstruction, c'est pourquoi l'application est
  signée avec le certificat local de `make cert`. Supprimer le certificat ou
  modifier l'identifiant de bundle oblige à approuver à nouveau l'accès à la
  localisation.
- **Les compilations de release ne sont pas encore notariées.** Ce Mac n'a pas de
  certificat Apple Developer ID ; le DMG/ZIP utilise donc le certificat local et
  le cask Homebrew supprime la quarantaine après installation. Pour obtenir des
  téléchargements acceptés par Gatekeeper, compilez avec une identité Developer ID
  Application (`SIGN_ID`, `SIGN_FLAGS="--timestamp --options runtime"`), notarisez
  avec `NOTARIZE=1 NOTARY_PROFILE=... make package` et publiez le DMG obtenu dans
  la même publication.
- **Start at login** utilise `SMAppService`. Si macOS signale "requires approval"
  (nécessite une approbation), approuvez Whyfy dans
  **System Settings → General → Login Items** (Réglages Système → Général →
  Éléments d'ouverture).
- **Le fichier d'état peut être obsolète** si l'application est tuée plutôt que
  fermée ; `--status` affiche ce qu'il contient jusqu'à ce que l'application tourne
  à nouveau.
- **Une connexion Linux ratée peut bloquer assez longtemps pour que `--scan`
  expire.** Revenir à l'ancien réseau après une connexion ratée peut prendre
  jusqu'à environ 15 s. Si `whyfy --scan` expire pendant une telle connexion,
  relancez-le.
- **Le matériel Wi-Fi réel Linux et Windows n'est pas testé.** Linux a été testé
  avec des radios simulées et Windows uniquement avec du Wi-Fi simulé.
- **Les tests couvrent les règles et la configuration, pas le Wi-Fi en direct.**
  Comportement en direct vérifié sur le Mac de développement : autorisation de
  localisation entre les reconstructions, vraies analyses SSID/RSSI, reconnexion
  automatique après déconnexion, bascule automatique entre deux réseaux enregistrés
  dans les deux sens, et état/analyse du CLI face à l'application en cours
  d'exécution.

## Licence

MIT. Voir [LICENSE](../../LICENSE).

## Contribuer

Pour les changements importants, ouvrez d'abord une issue. Pour proposer une
modification, forkez le dépôt et ouvrez une pull request contre `main`. Toutes les
vérifications doivent passer et le propriétaire approuve avant la fusion. Ne
mettez pas de vrais noms de réseau dans le code, les journaux ou les captures
d'écran. Les traductions se trouvent dans `docs/readme` ; une modification du
README en anglais ne nécessite pas de mettre à jour toutes les traductions dans
la même pull request.
