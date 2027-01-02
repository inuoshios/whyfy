[English](../../README.md) | [简体中文](README.zh-CN.md) | Español | [Français](README.fr.md) | [Português (Brasil)](README.pt-BR.md) | [Deutsch](README.de.md) | [日本語](README.ja.md)

> Esta es una traducción del README en inglés. Si hay diferencias, el README en inglés es la referencia. Se agradecen las correcciones mediante pull request.

# Whyfy

Un conmutador de Wi-Fi escrito en [Blood](https://github.com/anomalyco/blood) para
macOS, Linux y Windows. Vive en la barra de menús en macOS y en la bandeja del
sistema en Linux y Windows, vigila tu conexión Wi-Fi actual y cambia a una red
guardada más fuerte cuando la recepción se debilita. Se vuelve a conectar
automáticamente cuando la conexión se cae.

| Sistema | Cómo instalar | Estado |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew cask, instalador curl o DMG/ZIP desde [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Estable |
| Linux x64 | `.deb` o `.tar.gz` desde [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Nuevo |
| Windows 10 y 11 (x64) | `.zip` desde [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Experimental |

Whyfy es una sola aplicación que puede iniciarse al iniciar sesión; no hay ningún
daemon aparte que ejecutar ni del que estar pendiente.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="El panel emergente de Whyfy, que muestra la red actual y su señal, el interruptor Auto switch y redes guardadas cercanas">
  </picture>
</p>

## Requisitos

### macOS

- macOS 15 o posterior en Apple Silicon (desarrollado y probado en macOS 27.2)
- Blood 0.0.27 o posterior y Xcode Command Line Tools
- Una identidad de firma de código local para que macOS conserve el permiso de
  ubicación entre recompilaciones

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- Linux x86-64 con glibc 2.35 o posterior y GLib 2.72 o posterior
- GTK 3 (3.24.33 o posterior), GIO, Cairo/Pango y libsystemd
- NetworkManager gestionando el adaptador Wi-Fi
- Funciona en Ubuntu 22.04 y 24.04, Debian 12 y 13, y Fedora 45

### Windows 10 y 11 (x64)

- Windows 10 u 11 en x64
- Microsoft Visual C++ Redistributable (x64) gratuito, enlazado abajo en
  [Instalar](#windows-10-y-11-x64)

## Instalar

### Instalar con un agente de IA

Para que un agente de programación con IA instale o actualice Whyfy, copia este mensaje:

> Instala Whyfy para mí en este equipo. Sigue las instrucciones en
> https://raw.githubusercontent.com/inuoshios/whyfy/main/INSTALL.md
> y, al terminar, informa de la versión instalada, lo que verificaste y lo que todavía tengo que hacer.

### macOS (Apple Silicon)

Con Homebrew. Las versiones recientes de Homebrew te piden confiar una vez en un
tap de terceros:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

O instala con curl. Descarga la última versión de GitHub, verifica su suma de
comprobación SHA-256, instala `Whyfy.app` en `/Applications` (o
`~/Applications` si no se puede escribir ahí), elimina la marca de cuarentena,
enlaza el CLI `whyfy` y abre la aplicación:

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

El instalador también acepta `WHYFY_VERSION=1.1.1` para fijar una versión y
`WHYFY_NO_OPEN=1` para omitir la apertura de la aplicación.

O descarga el DMG o el ZIP de
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) y arrastra
`Whyfy.app` a Aplicaciones. Las compilaciones están firmadas actualmente con un
certificado local en lugar de notarizarse; el cask de Homebrew y el instalador
curl eliminan la marca de cuarentena por ti. Si lo descargas manualmente, haz
clic derecho en `Whyfy.app` y elige **Open** (Abrir) la primera vez.

### Linux x64

Descarga la última versión de
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) y compruébala
primero con su archivo `.sha256`. Usa `whyfy_<version>_amd64.deb` en Ubuntu y
Debian, o `whyfy-<version>-linux-x64.tar.gz` en cualquier distribución
compatible, incluida Fedora. Whyfy usa NetworkManager para leer y conectarse a redes,
y solo se conecta a conexiones ya guardadas en NetworkManager.

Desde el `.deb`:

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

Eso instala `/usr/bin/whyfy`, una entrada de escritorio y la documentación.
Inicia Whyfy desde el menú de aplicaciones o ejecuta:

```sh
/usr/bin/whyfy
```

Para actualizar a una versión más reciente, cierra Whyfy, descarga el nuevo
`.deb` y ejecuta `sudo apt install ./whyfy_<new-version>_amd64.deb`. Para
quitarlo:

```sh
sudo apt remove whyfy
```

Al eliminar el paquete se conservan tu configuración y tus registros. Si el
inicio al iniciar sesión estaba activado, desactívalo antes de eliminarlo o
borra `~/.config/autostart/whyfy.desktop`; la entrada se omite mientras falte
`/usr/bin/whyfy` y vuelve a funcionar tras reinstalar.

Desde el `.tar.gz`:

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` instala para el usuario actual en `~/.local` y no necesita root.
Inicia Whyfy desde el menú de aplicaciones o ejecuta:

```sh
~/.local/bin/whyfy
```

Para actualizar, cierra Whyfy, extrae el nuevo archivo y ejecuta `./install.sh`
de nuevo. Para quitarlo, cierra Whyfy y ejecuta `./uninstall.sh` desde el
archivo extraído. `uninstall.sh` elimina los archivos instalados y la entrada de
inicio automático, y conserva `~/.config/whyfy` y `~/.local/state/whyfy`. Ambos
scripts se niegan a ejecutarse como root.

El inicio al iniciar sesión se activa o desactiva en el panel emergente, o con:

```sh
whyfy --enable-login
whyfy --disable-login
```

Para el `.deb`, usa `/usr/bin/whyfy --enable-login` y
`/usr/bin/whyfy --disable-login`; para el tarball, usa `~/.local/bin/whyfy` si
ese directorio no está en tu `PATH`. La entrada de inicio automático es
`~/.config/autostart/whyfy.desktop`.

La configuración se lee de `~/.config/whyfy/config.json` (o
`$XDG_CONFIG_HOME/whyfy/config.json` cuando `XDG_CONFIG_HOME` es una ruta
absoluta). Los registros se escriben en
`~/.local/state/whyfy/logs/whyfy.log` (o
`$XDG_STATE_HOME/whyfy/logs/whyfy.log` cuando `XDG_STATE_HOME` es una ruta
absoluta). La configuración de ejemplo está en
`~/.local/share/whyfy/config.example.json` para el tarball y
`/usr/share/doc/whyfy/config.example.json` para el `.deb`:

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

Para el `.deb`, ejecuta
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json` en su
lugar.

Notas sobre la bandeja y el escritorio:

- En GNOME, la bandeja necesita la extensión AppIndicator (Ubuntu la trae).
  Según el comportamiento publicado de estos escritorios, un clic abre el menú
  de la bandeja y un doble clic abre el panel emergente en GNOME; en KDE y
  escritorios similares, un clic abre el panel emergente. Estas acciones de clic
  son lo esperado, no se probaron en una sesión de escritorio real.
- En Wayland, el escritorio decide dónde aparece el panel emergente.
- Si una contraseña guardada es incorrecta o falta, el escritorio puede pedirla.
- NetworkManager informa de la intensidad de la señal como un valor de calidad
  de 0 a 100. Whyfy lo asigna de -100 a -40 dBm, así que las señales más fuertes
  que unos -40 dBm se muestran todas como -40.
- Si no hay ningún host de bandeja disponible, el panel emergente se abre
  como una ventana normal.

### Windows 10 y 11 (x64)

Descarga `whyfy-<version>-windows-x64.zip` de
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) y compruébalo
primero con su archivo `.sha256`. El zip contiene `whyfy.exe`, `readme.txt`,
`config.example.json` y `LICENSE`.

Whyfy necesita Microsoft Visual C++ Redistributable (x64) gratuito. No está
incluido en el zip, aunque muchos PC con Windows ya lo tienen. Si falta, Windows
muestra un error que dice `VCRUNTIME140.dll was not found` y `whyfy.exe` no se
inicia. Instálalo desde el enlace oficial de Microsoft:

<https://aka.ms/vc14/vc_redist.x64.exe>

La compilación de Windows no está firmada con código. Al iniciar `whyfy.exe`,
Microsoft Defender SmartScreen puede mostrar "Windows protected your PC" o decir
que impidió que se iniciara una aplicación no reconocida. Haz clic en
**More info** (Más información) y luego en **Run anyway** (Ejecutar de todas
formas). Tu navegador también puede advertir de que el archivo no se descarga
con frecuencia; consérvalo solo si lo descargaste desde GitHub Releases de este
proyecto.

Descomprime toda la carpeta y ejecuta `whyfy.exe`. Aparece un icono de bandeja
en el área de notificación (puede que tengas que hacer clic en la pequeña flecha
junto al reloj). Haz clic en el icono para abrir el panel emergente, donde puedes
activar o desactivar Auto switch, escanear ahora, reconectar, activar o
desactivar Start at login, abrir el archivo de registro o salir. Whyfy nunca
activa ni desactiva el Wi-Fi.

En Windows 11 24H2 y posteriores, es posible que Windows te pida permitir el
acceso a la ubicación antes de que Whyfy pueda leer los nombres de las redes
Wi-Fi. Si el panel emergente muestra un botón Location, haz clic en él y permite
el acceso a la ubicación para Whyfy.

La configuración es opcional en `%APPDATA%\Whyfy\config.json`. Whyfy no crea la
carpeta `%APPDATA%\Whyfy`; créala antes de copiar el ejemplo:

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

Los registros y el estado en ejecución se guardan en `%LOCALAPPDATA%\Whyfy`; el
archivo de registro es `%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`. El botón Logs del
panel emergente lo abre.

Para quitar Whyfy:

1. Abre el panel emergente desde el icono de la bandeja y desactiva Start at
   login.
2. Haz clic en Quit en el panel emergente.
3. Borra la carpeta donde descomprimiste Whyfy.
4. Opcionalmente, borra `%APPDATA%\Whyfy` y `%LOCALAPPDATA%\Whyfy`.

No hay instalador ni entrada de desinstalación en Configuración de Windows. Si
activaste Start at login y borraste la aplicación sin desactivarla antes,
elimina el valor `Whyfy` en
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## Wi-Fi no disponible

En Linux y Windows, Whyfy muestra **Wi-Fi unavailable** (Wi-Fi no disponible)
(con **No adapter or service** (Sin adaptador ni servicio) debajo) cuando no
encuentra ningún adaptador Wi-Fi utilizable o el servicio Wi-Fi no se está
ejecutando: NetworkManager en Linux, WLAN AutoConfig en Windows. Whyfy no
adivina cuál es. Mientras dura esta situación, Whyfy no escanea ni se reconecta,
Auto switch se pausa y `whyfy --scan` falla con
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`.
Comprueba que un adaptador Wi-Fi esté habilitado y que el servicio NetworkManager
o WLAN AutoConfig se esté ejecutando; Whyfy vuelve a detectar la radio por su
cuenta. Esto es distinto de **Wi-Fi is off** (Wi-Fi desactivado), que significa
que hay una radio presente pero está apagada.

## Verificar las descargas

Cada descarga tiene un archivo `.sha256` con el hash SHA-256 y el nombre del
archivo. Comprueba la descarga antes de ejecutarla o instalarla. Si el
hash no coincide, borra la descarga y vuelve a obtenerla.

En Linux, pon la descarga y su archivo `.sha256` en la misma carpeta y ejecuta:

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

En macOS:

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

El instalador curl ejecuta esta comprobación por ti.

En Windows, en PowerShell:

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

O en Command Prompt:

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

El hash debe coincidir con la primera parte de
`whyfy-<version>-windows-x64.zip.sha256`, ignorando mayúsculas/minúsculas y
espacios.

## Compilar desde el código fuente

### macOS

```sh
make cert       # una sola vez: crea la identidad de firma "Whyfy Local Dev"
make test       # 94 pruebas; un Mac ejecuta 88 y omite 6 de Linux y Windows
make install    # compila, instala en ~/Applications, activa el inicio al iniciar sesión y la abre
make package    # compila dist/: DMG, ZIP, sumas de comprobación y el cask de Homebrew generado
```

`make install` coloca la aplicación en `~/Applications/Whyfy.app`, el CLI en
`~/.local/bin/whyfy`, registra Whyfy como elemento de inicio y la abre. Si macOS
pide acceso a la ubicación en el primer inicio, haz clic en **Allow** (Permitir).
Si macOS dice que el elemento de inicio necesita aprobación, apruébalo en
**System Settings → General → Login Items** (Ajustes del Sistema → General →
Elementos de inicio).

Otros objetivos:

| Objetivo | Qué hace |
|---|---|
| `make run` | Compila `build/Whyfy.app` y lo lanza (para desarrollo) |
| `make check` | `blood check` y `blood lint` |
| `make logs` | Sigue `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | Desactiva el inicio al iniciar sesión, cierra la app, elimina la app y el CLI; conserva la configuración y los registros |
| `make package` | Compila los artefactos de publicación DMG/ZIP y el cask de Homebrew en `dist/` |
| `make clean` | Elimina `build/` y el binario suelto en la raíz |

### Linux x64

Instala Blood 0.0.27 o posterior, Clang 16 o posterior, y las cabeceras de
desarrollo de GTK 3 y libsystemd. En Ubuntu y Debian:

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

Las rutas de inclusión en `package.blood` solo sirven para Debian y Ubuntu; una
compilación en Fedora falla en `glibconfig.h`. En otras distribuciones, usa el
`.tar.gz` de la versión o compila con `scripts/build-linux-release.sh`, que
compila en un contenedor Ubuntu 22.04 con Clang 18 (necesita Docker), de modo que
un solo binario funciona en Ubuntu 22.04 y Debian 12 además de distribuciones más
recientes. En Linux x86_64, `scripts/package-linux.sh build/whyfy` compila el
`.tar.gz`, el `.deb` y sus archivos `.sha256` en `dist/linux/`.

### Windows x64

La CI compila en un runner de Windows con Clang/LLVM, las herramientas de Visual
Studio C++ y el Windows SDK, usando Blood 0.0.27 fijado. Instala Blood 0.0.27 o
posterior y esas herramientas, y luego ejecuta desde la raíz del repositorio:

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Las pruebas nativas de C para Windows se ejecutan con:

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` empaqueta la
descarga como `dist/whyfy-<version>-windows-x64.zip` con su archivo `.sha256`.

## Barra de menús

Haz clic en el elemento de estado `∞` (con un pequeño glifo de barras de señal)
para abrir el panel emergente de Whyfy. El título muestra `∞ −46` (RSSI actual),
`∞ ?` (sin conexión o bloqueado) o `∞ off` (Wi-Fi desactivado).

El panel emergente sigue el aspecto claro u oscuro del sistema. Es casi sólido,
con una base del color del tema sobre un ligero toque de cristal para que el texto
siga siendo legible sobre cualquier ventana:

- **Current network card** (tarjeta de red actual): orbe de Wi-Fi con un punto de
  estado, nombre de la red, estado de la señal, seguridad y modo PHY, RSSI grande
  y una minigráfica de la señal de 16 segundos. El color pasa del verde azulado al
  ámbar cálido cuando la señal es débil.
- **Scan now / Reconnect tiles** (botones Escanear ahora / Reconectar): actualiza
  las redes cercanas o se conecta inmediatamente a la red permitida más fuerte
  (funciona incluso con Auto switch desactivado).
- **Auto switch card** (tarjeta de cambio automático): activa o desactiva el
  cambio automático; su texto muestra qué está haciendo Whyfy (`watching saved
  networks` (vigilando redes guardadas), `switching to Home 5G` (cambiando a
  Home 5G), `stronger network found` (se encontró una red más fuerte),
  `monitoring only` (solo supervisión)).
- **Saved nearby list** (lista de redes guardadas cercanas): las tres redes
  permitidas más fuertes del último escaneo, con barras de señal, RSSI y
  etiquetas de estado (`Connected` (Conectado), `Best` (Mejor)). Durante una
  mejora, la fila objetivo muestra cuánto más fuerte es y si está confirmando o
  conectándose.
- **Start at login pill** (botón tipo píldora Start at login): activa o desactiva
  el elemento de inicio.
- **Logs button and Quit pill** (botón de registros y botón tipo píldora Quit).
- **Permission card** (tarjeta de permiso): aparece en lugar del contenido en vivo
  cuando falta el acceso a la ubicación o se ha denegado, con un botón
  **Open Location Settings…** (Abrir ajustes de ubicación…).

Los avisos breves (resultados de conexión, resultados de escaneo, errores de
configuración) aparecen como un pequeño aviso en forma de píldora sobre el pie.
Escanear y conectarse nunca bloquean el panel emergente: una conexión lo sigue
actualizando y no puede iniciarse una segunda conexión hasta que termine la primera.

## Cómo funciona el cambio de red

Las reglas viven en `core.blood` y son independientes del sistema operativo. Cada
escaneo produce una observación; el monitor devuelve "no hacer nada" o
"conectarse a este SSID".

1. **Wi-Fi is off** (Wi-Fi desactivado): Whyfy nunca activa el Wi-Fi, ni cambia de
   red, ni escanea. El menú indica que el Wi-Fi está desactivado hasta que lo
   vuelvas a activar.
2. **Failed join backoff** (espera tras un fallo de conexión): tras una conexión fallida
   espera 30 s, duplicándose con cada fallo hasta 5 minutos. Los escaneos se
   pausan durante la espera; las acciones manuales siguen funcionando.
3. **Disconnected** (sin conexión): conéctate inmediatamente a la red permitida
   más fuerte del escaneo. El tiempo de enfriamiento no retrasa la reconexión.
4. **Connected** (conectado): solo cambia a una red mejor cuando se cumple todo esto:
   - la red permitida más fuerte es un SSID distinto;
   - es al menos `switch_threshold_dbm` mejor que la red actual **en la misma
     escala de escaneo**: ambos valores proceden del escaneo, usando el
     BSSID más fuerte de cada red. La lectura en vivo de la interfaz está en otra
     escala y nunca se compara con los valores de escaneo. Si el SSID actual
     falta en el escaneo (o solo tiene RSSI 0), ese escaneo ni cambia de
     red ni cuenta como confirmación, y se reinicia cualquier candidato pendiente;
   - ha pasado el tiempo de enfriamiento tras la última conexión correcta;
   - fue la red permitida más fuerte en `confirm_scans` escaneos consecutivos.

Las redes permitidas son la **lista blanca** cuando no está vacía; si no, tus
**redes guardadas del sistema** (redes guardadas de macOS, conexiones de
NetworkManager en Linux o perfiles Wi-Fi guardados en Windows). Las entradas con
RSSI 0, los nombres vacíos y los nombres `<redacted>` nunca son candidatos. Los
SSID duplicados se reducen a su BSSID más fuerte.

El RSSI de la red conectada se muestra como un solo valor en todas partes: título
de la barra de menús, tarjeta principal, su fila en la lista de redes guardadas cercanas, el historial de
la minigráfica y `whyfy --status`. Usa la lectura más fuerte de la red actual en
el último escaneo cuando ese escaneo la contiene, y si no, recurre a la
lectura en vivo de la interfaz. El historial de la minigráfica se reinicia cuando
cambian el SSID conectado o esa fuente, así que nunca dibuja escalas mezcladas.

## Configuración

Archivo opcional:

| Sistema | Ruta |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json` (`$XDG_CONFIG_HOME/whyfy/config.json` cuando `XDG_CONFIG_HOME` es una ruta absoluta) |
| Windows | `%APPDATA%\Whyfy\config.json` |

En Windows, Whyfy no crea la carpeta `%APPDATA%\Whyfy`; créala antes de copiar
`config.example.json`. El tarball de Linux instala el ejemplo en
`~/.local/share/whyfy/config.example.json` y el `.deb` en
`/usr/share/doc/whyfy/config.example.json`.

Las claves ausentes usan los valores predeterminados de abajo. Las claves
desconocidas se ignoran. Los valores no válidos se rechazan: Whyfy registra el
motivo, muestra "Config error: using defaults" (Error de configuración: usando
valores predeterminados) en el menú durante 30 segundos y se ejecuta con los
valores predeterminados.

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

| Campo | Valor predeterminado | Valores válidos | Significado |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` a `1h`, o segundos como número | Tiempo entre escaneos |
| `switch_threshold_dbm` | `10` | entero `1`–`60` | Ganancia mínima de RSSI para justificar una mejora |
| `cooldown_period` | `"5m"` | `1s` a `24h`, o segundos como número | Espera tras una conexión correcta antes de otra mejora |
| `whitelist` | `[]` | hasta 64 SSID, cada uno de 1–32 bytes | Solo se permite conectarse a estos SSID; vacío significa usar las redes guardadas |
| `confirm_scans` | `3` | entero `1`–`20` | Escaneos consecutivos más fuertes antes de una mejora |
| `apple_provider` | `false` | booleano | Aceptado e ignorado para configuraciones antiguas |

Las duraciones aceptan cadenas como `"300ms"`, `"1m30s"`, `"1.5s"` y `"1h"`.
Los números son segundos.

Una entrada de la lista blanca también debe ser una red guardada en el sistema
para poder conectarse sin contraseña: una red guardada de macOS, una conexión
guardada de NetworkManager en Linux o un perfil Wi-Fi guardado en Windows. La
lista blanca solo limita lo que Whyfy puede elegir.

## CLI

El CLI nunca toca el Wi-Fi por sí mismo; habla con la aplicación en ejecución.

```sh
whyfy --status      # estado actual de la aplicación
whyfy --scan        # pide a la aplicación que escanee; imprime las redes cercanas
whyfy --help
whyfy --version
```

`--scan` escribe una solicitud en
`~/Library/Application Support/Whyfy/scan.request` y espera hasta 20 segundos por
el resultado de la aplicación. Si la aplicación no se está ejecutando, lo indica.
`--status` imprime `~/Library/Application Support/Whyfy/status.txt`, que la
aplicación elimina al salir.

En Linux esos archivos son `~/.local/state/whyfy/scan.request` y
`~/.local/state/whyfy/status.txt` (`$XDG_STATE_HOME/whyfy` cuando es una ruta
absoluta). En Windows son `%LOCALAPPDATA%\Whyfy\scan.request` y
`%LOCALAPPDATA%\Whyfy\status.txt`. En PowerShell, ejecuta `.\whyfy.exe` desde la
carpeta que contiene `whyfy.exe`; en Command Prompt, ejecuta `whyfy`.

`--enable-login` y `--disable-login` los usan `make install`/`uninstall`;
ejecútalos a través de `~/Applications/Whyfy.app/Contents/MacOS/whyfy`. En Linux
activan o desactivan la entrada de inicio automático XDG; en Windows,
actívalo o desactívalo en el panel emergente.

## Arquitectura

Escrito en Blood (archivos `.blood`) con pequeñas capas nativas: dos archivos
Objective-C para las API de macOS y archivos C para las API de Linux y Windows.

```text
.
├── main.blood              # entrada: ejecuta la app o despacha modos del CLI
├── app.blood               # bucle de eventos del hilo principal, estado de trabajos, modelo de UI del panel
├── core.blood              # política de cambio pura (sin llamadas al SO)
├── config.blood            # análisis de configuración JSON, análisis de duraciones, validación
├── platform.blood          # envoltorios tipados sobre la capa C
├── paths.blood             # ubicaciones de archivos bajo $HOME (por SO)
├── protocol.blood          # resultado de escaneo JSON (CLI) y modelo de UI del panel
├── cli.blood               # --status, --scan, ayudantes del elemento de inicio
├── app_tests.blood         # 9 pruebas de inicio de la app, actualización y peticiones del CLI
├── core_tests.blood        # 28 pruebas de cambio, escala RSSI y reglas de clasificación
├── config_tests.blood      # 16 pruebas de configuración y duración
├── paths_tests.blood       # 20 pruebas de resolución de rutas por SO
├── runtime_tests.blood     # 20 pruebas del bucle de ejecución y arranque
├── version_tests.blood     # 1 prueba de consistencia de VERSION
├── LICENSE                 # licencia MIT
├── native/whyfy.m          # CoreLocation, CoreWLAN, conexión con CoreWiFi, registros, elemento de inicio
├── native/whyfy_ui.m       # panel AppKit personalizado: dibujo, hit testing, elemento de estado
├── native/whyfy_mac_theme.h  # paleta del panel de macOS compartida con la prueba de contraste
├── native/whyfy_panel_toggle.h  # política de alternancia y hit testing del panel de la barra de menús
├── native/linux/           # backend de NetworkManager, panel GTK, bandeja StatusNotifierItem
├── native/windows/         # backend WLAN nativo, panel Win32, icono de bandeja
├── tests/
│   ├── macos-contrast/contrast_test.c  # prueba de regresión de contraste del panel de macOS
│   └── macos-toggle/toggle_test.c      # prueba de política de alternancia del panel de la barra de menús de macOS
├── .github/
│   └── CODEOWNERS          # propietario del repositorio
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # metadatos .deb y tarball, archivos readme, instalación/desinstalación
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # metadatos del paquete LSUIElement + texto de uso de ubicación
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # manifiesto de Blood, símbolos FFI, frameworks, código nativo
```

Blood gestiona cada decisión, el bucle, el estado de la UI y el CLI. En cada
ciclo, Blood codifica un `UiModel` (texto principal, historial de señal,
leyenda automática, filas ordenadas, aviso) como JSON y lo pasa a
`wf_ui_update`; el panel emergente nativo solo dibuja ese modelo y devuelve los
clics como una máscara de bits. No tiene lógica de cambio de red. La UI de Linux
es GTK 3 con dibujo Cairo/Pango y una bandeja StatusNotifierItem sobre GIO
D-Bus; la UI de Windows es Win32 con dibujo Direct2D/DirectWrite y un icono en el
área de notificación. Nuestras propias declaraciones `extern service` coinciden
directamente con la ABI de C, así que el proyecto no depende del paquete `objc`
de Blood (que es solo para el espacio de trabajo y se rechaza para paquetes
externos en el momento de escribir esto).

Los escaneos y conexiones usan manejadores opacos creados por la capa nativa y
consultados desde Blood mientras `ui_pump` mantiene vivo el bucle de ejecución
entre medias. `monitor.decide` permanece puro, y por eso las reglas de cambio se
prueban sin Wi-Fi real.

## Qué se probó

- **macOS:** en hardware real. Se verificó el comportamiento en vivo en el Mac de
  desarrollo: permiso de ubicación entre recompilaciones, escaneos reales de
  SSID/RSSI, reconexión automática tras la desconexión, cambio automático entre
  dos redes guardadas en ambas direcciones y estado/escaneo del CLI frente a
  la aplicación en ejecución.
- **Linux:** con Wi-Fi simulado (radios `mac80211_hwsim` y hostapd) y el
  NetworkManager real en una pantalla virtual (Xvfb). Linux no se probó en
  hardware Wi-Fi real ni en una sesión de escritorio real. El binario de
  publicación se comprobó en Ubuntu 22.04 y 24.04, Debian 12 y 13 y Fedora 45, y
  los paquetes se instalaron, actualizaron y eliminaron en Ubuntu 24.04.
- **Windows:** solo con Wi-Fi simulado, en máquinas de compilación sin adaptador
  Wi-Fi. Windows no se probó en un PC con Wi-Fi real.

Se agradecen los informes de errores en
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues).
Incluye la versión de Whyfy (`whyfy --version`), tu sistema operativo y versión de
escritorio o de Windows, qué hiciste, qué ocurrió y las líneas de registro
relevantes. Elimina o sustituye los nombres de red Wi-Fi (SSID), los BSSID y
cualquier dato personal antes de publicar registros o capturas de pantalla.

## Límites conocidos

- **CoreWiFi es un framework privado.** Se verificó en macOS 27.2. Puede cambiar o
  desaparecer en cualquier actualización de macOS. Whyfy comprueba cada clase y
  selector antes de usarlos y recurre a `networksetup`; si ninguno de los dos
  puede conectarse, el fallo se registra y se aplica una espera progresiva (backoff). Solo las redes personales (PSK)
  guardadas en modo sistema son elegibles para la ruta privada.
- **El permiso de ubicación está ligado a la firma.** La firma ad-hoc pierde el
  permiso en cada recompilación, por eso la aplicación se firma con el
  certificado local de `make cert`. Eliminar el certificado o cambiar el
  identificador del paquete implica volver a aprobar el acceso a la ubicación.
- **Las compilaciones de publicación aún no están notarizadas.** Este Mac no tiene
  certificado Apple Developer ID, así que el DMG/ZIP usa el certificado local y
  el cask de Homebrew elimina la cuarentena después de instalar. Para obtener
  descargas aceptadas por Gatekeeper, compila con una identidad Developer ID
  Application (`SIGN_ID`, `SIGN_FLAGS="--timestamp --options runtime"`), notariza
  con `NOTARIZE=1 NOTARY_PROFILE=... make package` y publica el DMG resultante en
  la misma versión.
- **Start at login** usa `SMAppService`. Si macOS indica "requires approval"
  (requiere aprobación), aprueba Whyfy en
  **System Settings → General → Login Items** (Ajustes del Sistema → General →
  Elementos de inicio).
- **El archivo de estado puede quedar obsoleto** si se fuerza el cierre de la aplicación en lugar de cerrarla; `--status` imprime lo que haya hasta que la aplicación vuelva
  a ejecutarse.
- **Una conexión fallida en Linux puede bloquear lo suficiente para que `--scan`
  agote el tiempo de espera.** Volver a la red anterior tras una conexión fallida
  puede tardar hasta unos 15 s. Si `whyfy --scan` agota el tiempo durante una
  conexión así, ejecútalo de nuevo.
- **El hardware Wi-Fi real de Linux y Windows no está probado.** Linux se probó
  con radios simuladas y Windows solo con Wi-Fi simulado.
- **Las pruebas cubren las reglas y la configuración, no el Wi-Fi en vivo.**
  Comportamiento en vivo verificado en el Mac de desarrollo: permiso de ubicación
  entre recompilaciones, escaneos reales de SSID/RSSI, reconexión automática
  tras la desconexión, cambio automático entre dos redes guardadas en ambas
  direcciones y estado/escaneo del CLI frente a la aplicación en ejecución.

## Licencia

MIT. Consulta [LICENSE](../../LICENSE).

## Contribuir

Para cambios grandes, abre primero un issue. Para enviar un cambio, haz un fork
del repositorio y abre un pull request contra `main`. Todas las comprobaciones
deben pasar y el propietario aprueba antes de fusionar. No pongas nombres de red
reales en el código, los registros ni las capturas de pantalla. Las traducciones
están en `docs/readme`; un cambio en el README en inglés no necesita actualizar
todas ellas en la misma pull request.
