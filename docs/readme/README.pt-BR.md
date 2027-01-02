[English](../../README.md) | [简体中文](README.zh-CN.md) | [Español](README.es.md) | [Français](README.fr.md) | Português (Brasil) | [Deutsch](README.de.md) | [日本語](README.ja.md)

> Esta é uma tradução do README em inglês. Se houver diferenças, o README em inglês é a referência. Correções são bem-vindas por pull request.

# Whyfy

Um aplicativo que alterna entre redes Wi-Fi, escrito em [Blood](https://github.com/anomalyco/blood) para
macOS, Linux e Windows. Ele fica na barra de menus no macOS e na bandeja do
sistema no Linux e no Windows, monitora sua conexão Wi-Fi atual e muda para uma
rede salva mais forte quando o sinal fica fraco. Ele se reconecta automaticamente
quando a conexão cai.

| Sistema | Como instalar | Status |
|---|---|---|
| macOS 15+ (Apple Silicon) | Homebrew cask, instalador curl ou DMG/ZIP do [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Estável |
| Linux x64 | `.deb` ou `.tar.gz` do [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Novo |
| Windows 10 e 11 (x64) | `.zip` do [GitHub Releases](https://github.com/inuoshios/whyfy/releases) | Experimental |

O Whyfy é um único aplicativo que pode iniciar ao fazer login; não há um daemon
separado para executar nem para monitorar.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="../../docs/popover-dark.png">
    <img src="../../docs/popover-light.png" width="436" alt="O popover do Whyfy, mostrando a rede atual e o sinal, a chave Auto switch e redes salvas próximas">
  </picture>
</p>

## Requisitos

### macOS

- macOS 15 ou mais recente em Apple Silicon (desenvolvido e testado no macOS
  27.2)
- Blood 0.0.27 ou mais recente e Xcode Command Line Tools
- Uma identidade local de assinatura de código para que o macOS preserve a
  permissão de Localização entre recompilações

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"
```

### Linux x64

- Linux x86-64 com glibc 2.35 ou mais recente e GLib 2.72 ou mais recente
- GTK 3 (3.24.33 ou mais recente), GIO, Cairo/Pango e libsystemd
- NetworkManager gerenciando o adaptador Wi-Fi
- Funciona em Ubuntu 22.04 e 24.04, Debian 12 e 13, e Fedora 45

### Windows 10 e 11 (x64)

- Windows 10 ou 11 em x64
- O Microsoft Visual C++ Redistributable (x64) gratuito, com link abaixo em
  [Instalar](#windows-10-e-11-x64)

## Instalar

### Instalar com um agente de IA

Para que um agente de programação com IA instale ou atualize o Whyfy, copie este prompt:

> Instale o Whyfy para mim neste computador. Siga as instruções em
> https://raw.githubusercontent.com/inuoshios/whyfy/main/INSTALL.md
> e informe a versão instalada, o que você verificou e o que ainda preciso fazer.

### macOS (Apple Silicon)

Com o Homebrew. Versões recentes do Homebrew pedem que você confie uma vez em um
tap de terceiros:

```sh
brew trust inuoshios/tap
brew install --cask inuoshios/tap/whyfy
```

Ou instale com curl. Isso baixa a versão mais recente do GitHub, verifica o
checksum SHA-256, instala o `Whyfy.app` em `/Applications` (ou `~/Applications`
se esse diretório não for gravável), remove a marca de quarentena, cria um link
para o CLI `whyfy` e abre o aplicativo:

```sh
curl -fsSL https://raw.githubusercontent.com/inuoshios/whyfy/main/scripts/install.sh | sh
```

O instalador também aceita `WHYFY_VERSION=1.1.1` para fixar uma versão e
`WHYFY_NO_OPEN=1` para pular a abertura do aplicativo.

Ou baixe o DMG ou ZIP do
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) e arraste o
`Whyfy.app` para Aplicativos. As builds são assinadas atualmente com um
certificado local em vez de notarizadas; o cask do Homebrew e o instalador curl
removem a marca de quarentena para você. Para download manual, clique com o botão
direito em `Whyfy.app` e escolha **Open** (Abrir) na primeira vez.

### Linux x64

Baixe a versão mais recente do
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) e verifique
primeiro com o arquivo `.sha256`. Use `whyfy_<version>_amd64.deb` no Ubuntu e
Debian, ou `whyfy-<version>-linux-x64.tar.gz` em qualquer distribuição suportada,
incluindo Fedora. O Whyfy usa o NetworkManager para ler e se conectar a redes, e
só se conecta a conexões já salvas no NetworkManager.

Do `.deb`:

```sh
sudo apt install ./whyfy_<version>_amd64.deb
```

Isso instala `/usr/bin/whyfy`, uma entrada de desktop e a documentação. Inicie o
Whyfy pelo menu de aplicativos ou execute:

```sh
/usr/bin/whyfy
```

Para atualizar para uma versão mais recente, feche o Whyfy, baixe o novo `.deb` e
execute `sudo apt install ./whyfy_<new-version>_amd64.deb`. Para removê-lo:

```sh
sudo apt remove whyfy
```

Remover o pacote mantém sua configuração e seus logs. Se a opção de iniciar ao
fazer login estiver ativada, desative-a antes de remover, ou exclua
`~/.config/autostart/whyfy.desktop`; a entrada é ignorada enquanto
`/usr/bin/whyfy` estiver ausente e volta a funcionar após reinstalar.

Do `.tar.gz`:

```sh
tar -xzf whyfy-<version>-linux-x64.tar.gz
cd whyfy-<version>-linux-x64
./install.sh
```

`install.sh` instala para o usuário atual em `~/.local` e não precisa de root.
Inicie o Whyfy pelo menu de aplicativos ou execute:

```sh
~/.local/bin/whyfy
```

Para atualizar, feche o Whyfy, extraia o novo arquivo e execute `./install.sh`
novamente. Para removê-lo, feche o Whyfy e execute `./uninstall.sh` do arquivo
extraído. `uninstall.sh` remove os arquivos instalados e a entrada de
inicialização automática, e mantém `~/.config/whyfy` e
`~/.local/state/whyfy`. Ambos os scripts se recusam a rodar como root.

Iniciar ao fazer login é alternado no popover, ou com:

```sh
whyfy --enable-login
whyfy --disable-login
```

Para o `.deb`, use `/usr/bin/whyfy --enable-login` e
`/usr/bin/whyfy --disable-login`; para o tarball, use `~/.local/bin/whyfy` se
esse diretório não estiver no seu `PATH`. A entrada de inicialização automática é
`~/.config/autostart/whyfy.desktop`.

A configuração é lida de `~/.config/whyfy/config.json` (ou
`$XDG_CONFIG_HOME/whyfy/config.json` quando `XDG_CONFIG_HOME` é um caminho
absoluto). Os logs são gravados em
`~/.local/state/whyfy/logs/whyfy.log` (ou
`$XDG_STATE_HOME/whyfy/logs/whyfy.log` quando `XDG_STATE_HOME` é um caminho
absoluto). A configuração de exemplo está em
`~/.local/share/whyfy/config.example.json` para o tarball e
`/usr/share/doc/whyfy/config.example.json` para o `.deb`:

```sh
mkdir -p ~/.config/whyfy
cp ~/.local/share/whyfy/config.example.json ~/.config/whyfy/config.json
```

Para o `.deb`, execute
`cp /usr/share/doc/whyfy/config.example.json ~/.config/whyfy/config.json` em vez
disso.

Notas sobre a bandeja e o ambiente de desktop:

- No GNOME, a bandeja precisa da extensão AppIndicator (o Ubuntu já a traz). Pelo
  comportamento publicado desses ambientes de desktop, um clique abre o menu da
  bandeja e um clique duplo abre o popover no GNOME; no KDE e em ambientes de
  desktop semelhantes, um clique abre o popover. Essas ações de clique são
  esperadas, não testadas em uma sessão de desktop real.
- No Wayland, o ambiente de desktop decide onde o popover aparece.
- Se uma senha salva estiver errada ou ausente, o ambiente de desktop pode pedi-la.
- O NetworkManager informa a intensidade do sinal como um valor de qualidade de 0
  a 100. O Whyfy mapeia isso para -100 a -40 dBm, então sinais mais fortes que
  cerca de -40 dBm são todos exibidos como -40.
- Se não houver nenhum host de bandeja disponível, o popover abre como uma
  janela normal.

### Windows 10 e 11 (x64)

Baixe `whyfy-<version>-windows-x64.zip` do
[GitHub Releases](https://github.com/inuoshios/whyfy/releases) e verifique primeiro
com o arquivo `.sha256`. O zip contém `whyfy.exe`, `readme.txt`,
`config.example.json` e `LICENSE`.

O Whyfy precisa do Microsoft Visual C++ Redistributable (x64) gratuito. Ele não
vem no zip, embora muitos PCs com Windows já o tenham. Se estiver faltando, o
Windows mostra um erro dizendo `VCRUNTIME140.dll was not found` e o `whyfy.exe`
não inicia. Instale-o pelo link oficial da Microsoft:

<https://aka.ms/vc14/vc_redist.x64.exe>

A build do Windows não tem assinatura de código. Ao iniciar o `whyfy.exe`, o
Microsoft Defender SmartScreen pode mostrar "Windows protected your PC" ou dizer
que impediu um aplicativo não reconhecido de iniciar. Clique em **More info**
(Mais informações) e depois em **Run anyway** (Executar assim mesmo). Seu
navegador também pode avisar que o arquivo não é baixado com frequência;
mantenha-o apenas se o tiver baixado do GitHub Releases deste projeto.

Descompacte a pasta inteira e execute `whyfy.exe`. Um ícone aparece na
área de notificação (pode ser preciso clicar na pequena seta perto do relógio).
Clique no ícone para abrir o popover, onde você pode ligar ou desligar o Auto
switch, escanear agora, reconectar, ligar ou desligar o Start at login, abrir o
arquivo de log ou sair. O Whyfy nunca liga nem desliga o Wi-Fi.

No Windows 11 24H2 e mais recente, o Windows pode pedir que você permita o acesso
à Localização antes que o Whyfy possa ler os nomes das redes Wi-Fi. Se o popover
mostrar um botão Location, clique nele e permita o acesso à Localização para o
Whyfy.

A configuração é opcional em `%APPDATA%\Whyfy\config.json`. O Whyfy não cria a
pasta `%APPDATA%\Whyfy`; crie-a antes de copiar o exemplo:

```powershell
New-Item -ItemType Directory -Force "$env:APPDATA\Whyfy"
Copy-Item .\config.example.json "$env:APPDATA\Whyfy\config.json"
```

Os logs e o estado em execução ficam em `%LOCALAPPDATA%\Whyfy`; o arquivo de log
é `%LOCALAPPDATA%\Whyfy\Logs\whyfy.log`. O botão Logs no popover o abre.

Para remover o Whyfy:

1. Abra o popover pelo ícone da bandeja e desligue o Start at login.
2. Clique em Quit no popover.
3. Exclua a pasta onde você descompactou o Whyfy.
4. Opcionalmente, exclua `%APPDATA%\Whyfy` e `%LOCALAPPDATA%\Whyfy`.

Não há instalador nem entrada de desinstalação nas Configurações do Windows. Se
você ligou o Start at login e excluiu o aplicativo sem desligá-lo antes, remova o
valor `Whyfy` em
`HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`.

## Wi-Fi indisponível

No Linux e no Windows, o Whyfy mostra **Wi-Fi unavailable** (Wi-Fi indisponível)
(com **No adapter or service** (Sem adaptador ou serviço) abaixo) quando não
encontra nenhum adaptador Wi-Fi utilizável ou o serviço de Wi-Fi não está em
execução: NetworkManager no Linux, WLAN AutoConfig no Windows. O Whyfy não
adivinha qual. Enquanto isso durar, o Whyfy não escaneia nem reconecta, o Auto
switch pausa, e `whyfy --scan` falha com
`Scan failed: Wi-Fi unavailable: no adapter found or the Wi-Fi service is not running`.
Verifique se um adaptador Wi-Fi está habilitado e se o serviço NetworkManager ou
WLAN AutoConfig está em execução; o Whyfy detecta o rádio novamente sozinho. Isso
é diferente de **Wi-Fi is off** (Wi-Fi está desligado), que significa que há um
rádio presente, mas desligado.

## Verificar downloads

Cada download tem um arquivo `.sha256` com o hash SHA-256 e o nome do arquivo. Verifique o download antes de executá-lo ou instalá-lo. Se o hash não
corresponder, exclua o download e baixe novamente.

No Linux, coloque o download e seu arquivo `.sha256` na mesma pasta e execute:

```sh
sha256sum -c whyfy_<version>_amd64.deb.sha256
sha256sum -c whyfy-<version>-linux-x64.tar.gz.sha256
```

No macOS:

```sh
shasum -a 256 -c Whyfy-<version>-macos-arm64.zip.sha256
shasum -a 256 -c Whyfy-<version>-macos-arm64.dmg.sha256
```

O instalador curl faz essa verificação para você.

No Windows, no PowerShell:

```powershell
Get-FileHash .\whyfy-<version>-windows-x64.zip -Algorithm SHA256
```

Ou no Prompt de Comando:

```text
certutil -hashfile whyfy-<version>-windows-x64.zip SHA256
```

O hash deve corresponder à primeira parte de
`whyfy-<version>-windows-x64.zip.sha256`, ignorando maiúsculas/minúsculas e
espaços.

## Compilar a partir do código-fonte

### macOS

```sh
make cert       # uma vez: cria a identidade de assinatura "Whyfy Local Dev"
make test       # 94 testes; um Mac executa 88 e pula 6 de Linux e Windows
make install    # compila, instala em ~/Applications, ativa o início ao fazer login e abre o aplicativo
make package    # compila dist/: DMG, ZIP, checksums e o cask do Homebrew gerado
```

`make install` coloca o aplicativo em `~/Applications/Whyfy.app`, o CLI em
`~/.local/bin/whyfy`, registra o Whyfy como item de login e o abre. Se o macOS
pedir acesso à Localização na primeira execução, clique em **Allow** (Permitir).
Se o macOS disser que o item de login precisa de aprovação, aprove-o em
**System Settings → General → Login Items** (Ajustes do Sistema → Geral → Itens
de Login).

Outros alvos:

| Alvo | O que faz |
|---|---|
| `make run` | Compila `build/Whyfy.app` e o inicia (para desenvolvimento) |
| `make check` | `blood check` e `blood lint` |
| `make logs` | Acompanha `~/Library/Logs/Whyfy/whyfy.log` |
| `make uninstall` | Desativa o início ao fazer login, fecha, remove o aplicativo e o CLI; mantém configuração e logs |
| `make package` | Compila os artefatos de release DMG/ZIP e o cask do Homebrew em `dist/` |
| `make clean` | Remove `build/` e o binário solto na raiz |

### Linux x64

Instale o Blood 0.0.27 ou mais recente, o Clang 16 ou mais recente e os cabeçalhos
de desenvolvimento do GTK 3 e do libsystemd. No Ubuntu e Debian:

```sh
sudo apt-get update
sudo apt-get install libgtk-3-dev libsystemd-dev
blood test
blood build whyfy.main --release --target linux-x64 -o build/whyfy
./build/whyfy --version
```

Os caminhos de inclusão em `package.blood` servem apenas para Debian e Ubuntu;
uma compilação no Fedora falha em `glibconfig.h`. Em outras distribuições, use o
`.tar.gz` da versão ou compile com `scripts/build-linux-release.sh`, que compila
em um contêiner Ubuntu 22.04 com Clang 18 (precisa de Docker), para que um único
binário rode no Ubuntu 22.04 e no Debian 12 além de distribuições mais recentes.
No Linux x86_64, `scripts/package-linux.sh build/whyfy` compila o `.tar.gz`, o
`.deb` e seus arquivos `.sha256` em `dist/linux/`.

### Windows x64

A CI compila em um runner Windows com Clang/LLVM, as ferramentas Visual Studio
C++ e o Windows SDK, usando a versão fixada do Blood 0.0.27. Instale o Blood 0.0.27 ou mais
recente e essas ferramentas e depois execute na raiz do repositório:

```powershell
blood test
blood build whyfy.main --release --target windows-x64 -o build/whyfy.exe
./build/whyfy.exe --version
```

Os testes C nativos do Windows rodam com:

```powershell
pwsh -File native/windows/tests/run_tests.ps1
```

`./scripts/package-windows.ps1 -Exe build/whyfy.exe -OutDir dist` empacota o
download como `dist/whyfy-<version>-windows-x64.zip` com seu arquivo `.sha256`.

## Barra de menus

Clique no item de status `∞` (com um pequeno símbolo de barras de sinal) para
abrir o popover do Whyfy. O título mostra `∞ −46` (RSSI atual), `∞ ?` (não
conectado ou bloqueado) ou `∞ off` (Wi-Fi desligado).

O popover segue a aparência clara ou escura do sistema. Ele é quase sólido, com
uma base na cor do tema sobre um leve efeito de vidro para que o texto continue
legível sobre qualquer janela:

- **Current network card** (cartão da rede atual): orbe de Wi-Fi com um ponto de
  estado, nome da rede, estado do sinal, segurança e modo PHY, RSSI grande e um
  minigráfico de sinal de 16 segundos. A cor muda de verde-azulado para âmbar
  quente quando o sinal está fraco.
- **Scan now / Reconnect tiles** (blocos Escanear agora / Reconectar): atualiza as
  redes próximas ou se conecta imediatamente à rede permitida mais forte (funciona
  mesmo com o Auto switch desligado).
- **Auto switch card** (cartão de troca automática): liga ou desliga a troca
  automática; a legenda mostra o que o Whyfy está fazendo (`watching saved
  networks` (monitorando redes salvas), `switching to Home 5G` (trocando para
  Home 5G), `stronger network found` (rede mais forte encontrada), `monitoring
  only` (apenas monitorando)).
- **Saved nearby list** (lista de redes salvas próximas): as três redes permitidas
  mais fortes da última varredura, com barras de sinal, RSSI e etiquetas de status
  (`Connected` (Conectado), `Best` (Melhor)). Durante uma melhoria, a linha de
  destino mostra quanto mais forte ela é e se está confirmando ou conectando.
- **Start at login pill** (botão Start at login em formato de pílula): alterna o item de login.
- **Logs button and Quit pill** (botão de logs e botão Quit em formato de pílula).
- **Permission card** (cartão de permissão): aparece no lugar do conteúdo ao vivo
  quando o acesso à Localização está ausente ou negado, com um botão
  **Open Location Settings…** (Abrir configurações de Localização…).

Avisos de curta duração (resultados de conexão, de varredura, erros de
configuração) aparecem como um pequeno aviso em formato de pílula acima do rodapé. Escanear e
conectar nunca bloqueiam o popover: uma conexão continua atualizando-o e uma
segunda conexão não pode começar antes que a primeira termine.

## Como a troca funciona

As regras ficam em `core.blood` e são independentes do sistema operacional. Cada
varredura gera uma observação; o monitor retorna "não fazer nada" ou "conectar-se a
este SSID".

1. **Wi-Fi is off** (Wi-Fi desligado): o Whyfy nunca liga o Wi-Fi, não troca nem
   faz varredura. O menu diz que o Wi-Fi está desligado até você ligá-lo
   novamente.
2. **Failed join backoff** (espera após falha de conexão): após uma conexão
   falha, espera 30 s, dobrando a cada falha até 5 minutos. As varreduras pausam
   durante a espera; ações manuais continuam funcionando.
3. **Disconnected** (desconectado): conecte-se imediatamente à rede permitida
   mais forte da varredura. O tempo de resfriamento não atrasa a reconexão.
4. **Connected** (conectado): passe para uma rede melhor apenas quando todas estas
   condições forem verdadeiras:
   - a rede permitida mais forte é um SSID diferente;
   - ela é pelo menos `switch_threshold_dbm` melhor que a rede atual **na mesma
     escala de varredura**: ambos os valores vêm da varredura, usando o BSSID
     mais forte de cada rede. A leitura ao vivo da interface está em outra escala
     e nunca é comparada com os valores da varredura. Se o SSID atual não estiver
     na varredura (ou tiver apenas RSSI 0), essa varredura não troca nem conta
     como confirmação, e qualquer candidato pendente é redefinido;
   - o tempo de resfriamento após a última conexão bem-sucedida já passou;
   - ela foi a rede permitida mais forte em `confirm_scans` varreduras
     consecutivas.

As redes permitidas são a **lista de permissões** quando não está vazia; caso
contrário, são as suas **redes salvas do sistema** (redes salvas do macOS,
conexões do NetworkManager no Linux ou perfis de Wi-Fi salvos no Windows).
Entradas com RSSI 0, nomes vazios e nomes `<redacted>` nunca são candidatos.
SSIDs duplicados são reduzidos ao seu BSSID mais forte.

O RSSI da rede conectada é mostrado como um único valor em todos os lugares:
título da barra de menus, cartão principal, sua linha na lista de redes salvas próximas, o histórico
do minigráfico e `whyfy --status`. Ele usa a leitura mais forte da rede atual na
última varredura quando essa varredura a contém, e recorre à leitura ao vivo da
interface caso contrário. O histórico do minigráfico reinicia quando o SSID
conectado ou essa fonte muda, então ele nunca desenha escalas misturadas.

## Configuração

Arquivo opcional:

| Sistema | Caminho |
|---|---|
| macOS | `~/.whyfy.json` |
| Linux | `~/.config/whyfy/config.json` (`$XDG_CONFIG_HOME/whyfy/config.json` quando `XDG_CONFIG_HOME` é um caminho absoluto) |
| Windows | `%APPDATA%\Whyfy\config.json` |

No Windows, o Whyfy não cria a pasta `%APPDATA%\Whyfy`; crie-a antes de copiar o
`config.example.json`. O tarball do Linux instala o exemplo em
`~/.local/share/whyfy/config.example.json` e o `.deb` em
`/usr/share/doc/whyfy/config.example.json`.

Chaves ausentes usam os padrões abaixo. Chaves desconhecidas são ignoradas.
Valores inválidos são rejeitados: o Whyfy registra o motivo no log, mostra
"Config error: using defaults" (Erro de configuração: usando padrões) no menu por
30 segundos e roda com os padrões.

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

| Campo | Padrão | Valores válidos | Significado |
|---|---|---|---|
| `scan_interval` | `"5s"` | `250ms` a `1h`, ou segundos como número | Tempo entre varreduras |
| `switch_threshold_dbm` | `10` | inteiro `1`–`60` | Ganho mínimo de RSSI para justificar uma melhoria |
| `cooldown_period` | `"5m"` | `1s` a `24h`, ou segundos como número | Espera após uma conexão bem-sucedida antes de outra melhoria |
| `whitelist` | `[]` | até 64 SSIDs, cada um com 1–32 bytes | Só é possível conectar-se a estes SSIDs; vazio significa usar as redes salvas |
| `confirm_scans` | `3` | inteiro `1`–`20` | Varreduras consecutivas mais fortes antes de uma melhoria |
| `apple_provider` | `false` | booleano | Aceito e ignorado para configurações antigas |

Durações aceitam strings como `"300ms"`, `"1m30s"`, `"1.5s"` e `"1h"`. Números
são segundos.

Uma entrada da lista de permissões também precisa ser uma rede salva no sistema
para que seja possível conectar-se sem senha: uma rede salva do macOS, uma conexão salva do
NetworkManager no Linux ou um perfil de Wi-Fi salvo no Windows. A lista de
permissões apenas restringe o que o Whyfy pode escolher.

## CLI

O CLI nunca mexe no Wi-Fi diretamente; ele conversa com o aplicativo em execução.

```sh
whyfy --status      # status atual do aplicativo
whyfy --scan        # pede ao aplicativo para varrer; imprime as redes próximas
whyfy --help
whyfy --version
```

`--scan` escreve uma solicitação em
`~/Library/Application Support/Whyfy/scan.request` e espera até 20 segundos pelo
resultado do aplicativo. Se o aplicativo não estiver em execução, ele avisa.
`--status` imprime `~/Library/Application Support/Whyfy/status.txt`, que o
aplicativo remove ao sair.

No Linux, esses arquivos são `~/.local/state/whyfy/scan.request` e
`~/.local/state/whyfy/status.txt` (`$XDG_STATE_HOME/whyfy` quando é um caminho
absoluto). No Windows, são `%LOCALAPPDATA%\Whyfy\scan.request` e
`%LOCALAPPDATA%\Whyfy\status.txt`. No PowerShell, execute `.\whyfy.exe` na pasta
que contém `whyfy.exe`; no Prompt de Comando, execute `whyfy`.

`--enable-login` e `--disable-login` são usados por
`make install`/`uninstall`; execute-os por
`~/Applications/Whyfy.app/Contents/MacOS/whyfy`. No Linux, eles ativam ou
desativam a entrada de inicialização automática XDG; no Windows, ligue ou
desligue o Start at login no popover.

## Arquitetura

Escrito em Blood (arquivos `.blood`) com pequenas pontes nativas: dois arquivos
Objective-C para as APIs do macOS e arquivos C para as APIs do Linux e do
Windows.

```text
.
├── main.blood              # entrada: roda o aplicativo ou despacha modos do CLI
├── app.blood               # loop de eventos da thread principal, estado das tarefas, modelo de UI do popover
├── core.blood              # política de troca pura (sem chamadas ao SO)
├── config.blood            # leitura de configuração JSON, leitura de durações, validação
├── platform.blood          # wrappers tipados sobre a ponte C
├── paths.blood             # localizações de arquivos em $HOME (por SO)
├── protocol.blood          # resultado de varredura JSON (CLI) e modelo de UI do popover
├── cli.blood               # --status, --scan, auxiliares do item de login
├── app_tests.blood         # 9 testes de inicialização do aplicativo, atualização e requisições do CLI
├── core_tests.blood        # 28 testes de troca, escala de RSSI e regras de classificação
├── config_tests.blood      # 16 testes de configuração e duração
├── paths_tests.blood       # 20 testes de resolução de caminhos por SO
├── runtime_tests.blood     # 20 testes de loop de execução e inicialização
├── version_tests.blood     # 1 teste de consistência do VERSION
├── LICENSE                 # licença MIT
├── native/whyfy.m          # CoreLocation, CoreWLAN, conexão via CoreWiFi, logs, item de login
├── native/whyfy_ui.m       # popover AppKit personalizado: desenho, detecção de cliques, item de status
├── native/whyfy_mac_theme.h  # paleta do popover do macOS compartilhada com o teste de contraste
├── native/whyfy_panel_toggle.h  # política de alternância e detecção de cliques do painel da barra de menus
├── native/linux/           # backend NetworkManager, popover GTK, bandeja StatusNotifierItem
├── native/windows/         # backend WLAN nativo, popover Win32, ícone de bandeja
├── tests/
│   ├── macos-contrast/contrast_test.c  # verificação de regressão de contraste do popover do macOS
│   └── macos-toggle/toggle_test.c      # verificação da política de alternância do painel da barra de menus do macOS
├── .github/
│   └── CODEOWNERS          # proprietário do repositório
├── packaging/
│   ├── homebrew/whyfy.rb
│   ├── linux/              # metadados do .deb e do tarball, arquivos readme, instalação/desinstalação
│   └── windows/readme.txt
├── install/
│   ├── app/Info.plist      # metadados do pacote do aplicativo LSUIElement + texto de uso de Localização
│   └── config.example.json
├── scripts/
│   ├── make-signing-cert.sh
│   ├── install.sh
│   ├── package-macos.sh
│   ├── build-linux-release.sh
│   ├── package-linux.sh
│   └── package-windows.ps1
├── Makefile
└── package.blood           # manifesto Blood, símbolos FFI, frameworks, código-fonte nativo
```

O Blood cuida de todas as decisões, do loop, do estado da UI e do CLI. A cada
ciclo, o Blood codifica um `UiModel` (texto principal, histórico de sinal,
legenda automática, linhas ordenadas, aviso) como JSON e o passa para
`wf_ui_update`; o popover nativo apenas desenha esse modelo e reporta cliques de
volta como uma máscara de bits. Ele não tem lógica de troca. A UI do Linux é
GTK 3 com desenho Cairo/Pango e uma bandeja StatusNotifierItem sobre GIO D-Bus;
a UI do Windows é Win32 com desenho Direct2D/DirectWrite e um ícone na área de
notificação. Nossas próprias declarações `extern service` correspondem
diretamente à ABI C, então o projeto não depende do pacote `objc` do Blood (que
é apenas do workspace e recusado para pacotes externos no momento em que isto foi
escrito).

Varreduras e conexões usam identificadores opacos criados pela ponte e
consultados pelo Blood, com `ui_pump` mantendo o loop de execução ativo enquanto
isso. `monitor.decide` permanece puro, e é por isso que as regras de troca são
testadas sem Wi-Fi real.

## O que foi testado

- **macOS:** em hardware real. O comportamento ao vivo foi verificado no Mac de
  desenvolvimento: permissão de Localização entre recompilações, varreduras
  reais de SSID/RSSI, reconexão automática após desconexão, troca automática
  entre duas redes salvas nos dois sentidos e status/varredura do CLI contra o
  aplicativo em execução.
- **Linux:** com Wi-Fi simulado (rádios `mac80211_hwsim` e hostapd) e o
  NetworkManager real em uma tela virtual (Xvfb). O Linux não foi testado em
  hardware Wi-Fi real nem em uma sessão de desktop real. O binário da
  versão foi verificado no Ubuntu 22.04 e 24.04, Debian 12 e 13 e Fedora 45, e os
  pacotes foram instalados, atualizados e removidos no Ubuntu 24.04.
- **Windows:** apenas com Wi-Fi simulado, em máquinas de build sem adaptador
  Wi-Fi. O Windows não foi testado em um PC com Wi-Fi real.

Relatos de bugs são bem-vindos em
[github.com/inuoshios/whyfy/issues](https://github.com/inuoshios/whyfy/issues).
Inclua a versão do Whyfy (`whyfy --version`), seu sistema operacional e versão do
ambiente de desktop ou do Windows, o que você fez, o que aconteceu e as linhas de
log relevantes. Remova ou substitua nomes de redes Wi-Fi (SSIDs), BSSIDs e
quaisquer dados pessoais antes de publicar logs ou capturas de tela.

## Limites conhecidos

- **CoreWiFi é um framework privado.** Foi verificado no macOS 27.2. Ele pode
  mudar ou desaparecer em qualquer atualização do macOS. O Whyfy verifica cada
  classe e seletor antes de usar e recorre ao `networksetup`; se nenhum dos dois
  conseguir conectar, a falha é registrada no log e uma espera progressiva (backoff) é aplicada. Apenas redes
  pessoais (PSK) salvas em modo de sistema são elegíveis para o caminho privado.
- **A permissão de Localização está atrelada à assinatura.** A assinatura ad-hoc
  perde a autorização a cada recompilação, por isso o aplicativo é assinado com o
  certificado local de `make cert`. Remover o certificado ou alterar o
  identificador do bundle significa aprovar o acesso à Localização novamente.
- **As builds de release ainda não são notarizadas.** Este Mac não tem
  certificado Apple Developer ID, então o DMG/ZIP usa o certificado local e o
  cask do Homebrew remove a quarentena após a instalação. Para obter downloads
  limpos pelo Gatekeeper, compile com uma identidade Developer ID Application
  (`SIGN_ID`, `SIGN_FLAGS="--timestamp --options runtime"`), notarize com
  `NOTARIZE=1 NOTARY_PROFILE=... make package` e publique o DMG resultante no
  mesmo release.
- **Start at login** usa `SMAppService`. Se o macOS informar "requires approval"
  (requer aprovação), aprove o Whyfy em
  **System Settings → General → Login Items** (Ajustes do Sistema → Geral →
  Itens de Login).
- **O arquivo de status pode ficar desatualizado** se o aplicativo for encerrado
  à força em vez de fechado; `--status` imprime o que estiver lá até o aplicativo
  rodar de novo.
- **Uma conexão Linux com falha pode bloquear tempo suficiente para o `--scan`
  expirar.** Voltar à rede antiga após uma conexão falha pode levar até cerca de
  15 s. Se `whyfy --scan` expirar durante essa conexão, execute-o novamente.
- **O hardware Wi-Fi real do Linux e do Windows não foi testado.** O Linux foi
  testado com rádios simulados e o Windows apenas com Wi-Fi simulado.
- **Os testes cobrem as regras e a configuração, não o Wi-Fi ao vivo.**
  Comportamento ao vivo verificado no Mac de desenvolvimento: permissão de
  Localização entre recompilações, varreduras reais de SSID/RSSI, reconexão
  automática após desconexão, troca automática entre duas redes salvas nos dois
  sentidos e status/varredura do CLI contra o aplicativo em execução.

## Licença

MIT. Veja [LICENSE](../../LICENSE).

## Contribuindo

Para mudanças maiores, abra uma issue primeiro. Para enviar uma mudança, faça um
fork do repositório e abra um pull request contra `main`. Todas as verificações
devem passar, e o proprietário aprova antes de fazer o merge. Não coloque nomes reais de
rede no código, nos logs ou em capturas de tela. As traduções ficam em
`docs/readme`; uma mudança no README em inglês não exige atualizar todas as traduções
no mesmo pull request.
