<p align="center">
  <img src="assets/brand/logo-full.png" width="380" alt="EXP VITA — File Explorer">
</p>

<p align="center"><b>Gerenciador de arquivos para PS Vita com transferência por Wi-Fi arrastando arquivos para uma página web, downloads por link, instalador de VPK e Auto Organizar.</b></p>

---

## O que ele faz

A tela inicial tem duas áreas, como no PS5 (L/R troca): **Jogos** — a Biblioteca e os últimos jogos abertos, com ✕ Jogar e △ Detalhes — e **Loja e ferramentas**.

| Tela | O que faz |
|---|---|
| **Jogos** | Launcher com abas (L/R): **Recentes · Favoritos · suas coleções · PS Vita · PSP · PS1 · Ports · Retrô · Homebrew**. PS Vita e homebrews instalados; **PSP e PS1** do Adrenaline (ISO/CSO/ZSO/DAX em `ux0:pspemu/ISO`, EBOOT.PBP em `ux0:pspemu/PSP/GAME`, também no `uma0:`); **Ports** são os homebrews que os catálogos chamam de port; **Retrô** são os sistemas do RetroArch com ROMs nas pastas do RetroFlow (`ux0:data/RetroFlow/ROMS/<sistema>`), □ escolhe o sistema. ✕ abre o jogo; PSP/PS1 abrem direto pelo lançador do RetroFlow (RETROLNCR) ou, sem ele, pelo Adrenaline. START → **Baixar capas** (as que faltam, do [hexflow-covers](https://github.com/jimbob4000/hexflow-covers)) e **Nova coleção**. |
| **Detalhes do jogo** (△) | **Sobre**: jogar, mostrar em Arquivos, baixar a capa e, para ports e homebrews, **o que ele precisa** conferido no seu Vita (plugins ativos no config do taiHEN, `libshacccg.suprx`, pastas de dados). **Desempenho**: resolução, FPS e MSAA do [VitaGrafix](https://github.com/Electry/VitaGrafix) (para jogos da lista dele) e clock de CPU/GPU/BUS/XBAR do [PSVshell](https://github.com/Electry/PSVshell), por jogo — o EXP VITA só edita os ajustes deles; os plugins você instala. **Saves**: cópias dos saves (Vita e PSP) em `ux0:data/EXPVITA/saves` e restauração; atalho para o [Apollo Save Tool](https://github.com/bucanero/apollo-vita). **Coleções**: Favoritos e coleções suas. |
| **Loja** | Homebrews e ports de Vita e PSP de três catálogos juntos, sem repetidos: [VitaHomebrewDB](https://github.com/DrDecki/VitaHomebrewDB), [NeoVitaDB](https://github.com/robin994/NeoVitaDB-Catalog) e [PS Vita Alive Store](https://github.com/VegettoSan/PSVitaAlive). Abas (Todos, Jogos, Ports, Utilitários, Emuladores, PSP), busca (△) e ordem (□: mais baixados, mais novos, A–Z, menores). Cada app mostra de que catálogo veio e **do que precisa**. ✕ baixa (a versão mais nova; o GitHub do autor antes do espelho no archive.org) e instala: VPKs pelo instalador do EXP VITA; homebrews de PSP em `ux0:pspemu/PSP/GAME`. Só homebrews: nada de jogos comerciais (PKGj e PKGi ficam de fora). |
| **Descompactar** | Em Arquivos, △ num ZIP/7z/RAR: **Extrair aqui** ou **Extrair jogos de PSP (ISO/CSO)**, que tira só as imagens de jogo direto para `ux0:pspemu/ISO` e oferece apagar o compactado. Aceita arquivos em partes (`.part1.rar`, `.r00`, `.7z.001`). Dica: ISOs convertidos para **CSO** no PC ficam menores, chegam mais rápido e o Adrenaline abre sem descompactar. |
| **Arquivos** | Navega por todas as partições (ux0, ur0, uma0, imc0…). Copiar, recortar, colar, renomear, apagar, nova pasta, marcar vários (□), propriedades, extrair ZIP/7z/RAR, **compactar em ZIP**, **buscar** (na pasta e subpastas) e instalar VPK. ✕ abre **imagens** (zoom, girar, L/R entre as fotos da pasta), **texto** e, para o resto, o **visualizador hexadecimal** (lê por partes, serve para arquivos enormes); △ → Ver como texto / em hexadecimal. ✕ num **MP3, FLAC, WAV ou OGG** toca a pasta inteira no **player**, que continua tocando enquanto você usa o resto do app (a nota no topo volta ao player). Partições do sistema (vs0, os0…) ficam só leitura. |
| **Receber** | Mostra o endereço (só o IP, quando o Vita aceita a porta 80) e um QR code. No navegador do PC ou celular: arraste arquivos para a página, navegue no cartão, baixe, mova, apague, edite texto, e mande instalar VPKs. **Aparelho novo pede liberação no Vita** (Liberar / Não liberar); os liberados ficam lembrados (Ajustes → Confirmar aparelhos novos, para desligar ou esquecer). □ liga o **FTP** na porta 1337 (FileZilla, WinSCP, gerenciadores do celular; caminhos como no VitaShell, `/ux0:/...`), com a mesma liberação de aparelhos. |
| **Downloads** | Digite um link no teclado do Vita (□) ou cole na página. Fila, download em até 4 conexões com retomada e **histórico** salvo. A fila **continua depois de fechar e reabrir** o EXP VITA, do ponto em que parou. |
| **Instalar VPK** | Lista os VPKs em `ux0:`, `ux0:/vpk` e `ux0:/download` (e nas outras partições), com nome, Title ID e versão. Instala pelo mesmo método do VitaShell e avisa antes de apps com acesso estendido. |
| **Auto Organizar** | Encontra VPKs, compactados e mídia soltos na raiz do `ux0:` (nunca arquivos de texto/configuração), pastas vazias **só dentro de `ux0:/download` e `ux0:/vpk`** (nunca na raiz nem em `ux0:data`), e **apps sem os dados**: lê o `eboot.bin` de cada app instalado, descobre que pasta `ux0:data/...` ele usa e avisa se ela falta ou está vazia. Para **homebrews**, ✕ na linha (ou △ → Buscar dados no GitHub) procura o pacote de dados no catálogo [NeoVitaDB](https://github.com/robin994/NeoVitaDB-Catalog) (sucessor do VitaDB) e baixa do GitHub do próprio autor, depois de você confirmar. **Ports nunca**: os arquivos deles são do jogo original, e só você pode fornecer. Nada muda sem você confirmar, tudo fica registrado em `ux0:data/EXPVITA/organize_log.txt` e △ → **Desfazer a última organização** põe de volta. △ → **Atualizar LiveArea** devolve as bolhas de apps que estão em `ux0:app` mas sumiram da tela inicial (depois de "Reconstruir banco de dados", por exemplo), como o Refresh LiveArea do VitaShell; apps que já aparecem não são mexidos. |
| **Ajustes** | Idioma, arquivos ocultos, ordenação, aviso de instalação, **papel de parede** (em Arquivos, △ numa imagem PNG/JPG/BMP → Usar como papel de parede) e **Abrir ao ligar o Vita**. |

### Atualizações

Em **Sobre**, ✕ procura atualização (e o EXP VITA olha sozinho uma vez por dia). Quando sai versão nova em [Releases](https://github.com/lordMagmoon/EXPVITA/releases), ✕ **Atualizar**: o EXP VITA baixa e prepara a versão nova, fecha, e o **EXP VITA Updater** (um app pequeno que vem dentro dele e é instalado na primeira vez) instala e abre o EXP VITA de novo. Um app não consegue se reinstalar enquanto está aberto — por isso o atualizador separado, como no VitaOS.

### Toque

A tela da frente funciona em todo o app: um toque num item faz o mesmo que levar o foco até ele e apertar ✕ (em Jogos, o primeiro toque escolhe o jogo e o segundo abre, para não fechar o app sem querer). Os atalhos da barra de baixo (○ Voltar, △ Opções…) também respondem ao toque, e arrastar o dedo rola listas e grades.

### Abrir ao ligar o Vita (launcher)

Em Ajustes → **Abrir ao ligar o Vita**, o EXP VITA instala o plugin dele (`expvita_ps.suprx`, adaptado do plugin do [VitaOS](https://github.com/hotdog-face/VitaOS)). A partir do reinício:

- o Vita liga no EXP VITA (uns 15 s depois da tela inicial do sistema);
- um jogo aberto pelo EXP VITA **volta para o EXP VITA quando termina**.

Cuidados na instalação: é um plugin de usuário (`*main`), nunca de kernel; o EXP VITA edita o `config.txt` que o taiHEN realmente lê (`ux0:tai` antes de `ur0:tai`), acrescenta só uma linha, guarda o original como `config.txt.before-expvita` e nunca deixa o Vita sem config durante a troca. Desligar tira a linha de volta.

**Se o Vita ligar com problema:** segure **L** ao ligar — isso pula todos os plugins naquela inicialização. O registro do que o plugin fez fica em `ux0:data/EXPVITA/boot.log`.

Interface no estilo PS4/PS5, em português ou inglês conforme o idioma do Vita.

## Instalação

1. Baixe o `EXPVITA.vpk` em [Releases](https://github.com/lordMagmoon/EXPVITA/releases), ou na aba **Actions** → último build → artefato *EXPVITA-vpk*.
2. Instale com o VitaShell. Ele avisa que o app pede acesso estendido: o EXP VITA precisa disso para instalar VPKs e acessar as outras partições, como o próprio VitaShell.
3. Em **Configurações → HENkaku Settings**, deixe **"Enable Unsafe Homebrew"** ligado (necessário para instalar VPKs).

## Controles

| Botão | Ação |
|---|---|
| ✕ | Abrir / confirmar / jogar |
| ○ | Voltar |
| △ | Opções · Detalhes do jogo (Jogos) · Buscar (Loja) |
| □ | Marcar (Arquivos) · Adicionar link (Downloads) · Sistema (Retrô) · Ordem (Loja) · Jogar (detalhes) |
| L / R | Trocar área ou aba · página acima/abaixo |
| START | Fechar (na tela inicial) · Opções (Jogos) |

Em consoles japoneses, ✕ e ○ seguem a configuração do sistema.

## Compilando

### VPK (precisa do [VitaSDK](https://vitasdk.org))

```sh
cmake -B build-vita && cmake --build build-vita
# resultado: build-vita/EXPVITA.vpk
```

Ou só faça push: o GitHub Actions compila o VPK na imagem oficial do VitaSDK. Uma tag `v0.2.0` cria uma Release com o VPK.

### Versão PC (mesmo código, para testar sem o console)

```sh
sudo apt install libcurl4-openssl-dev libarchive-dev libzstd-dev libsdl2-dev libsdl2-ttf-dev
make -f Makefile.host
./build/expvita_host --window --root /tmp/console     # interface numa janela
tests/core_test.sh && tests/smoke.sh                   # testes
```

`/tmp/console/ux0`, `/tmp/console/ur0`… fazem o papel das partições. Na janela: setas, Z = ✕, X = ○, A = □, S = △, Q/W = L/R, Enter = START.

## Organização do código

| Pasta | O que é |
|---|---|
| `source/core`, `source/net` | Código portátil do 3dsDL: página web, servidor HTTP, operações de arquivo, motor de download, ZIP/7z/RAR |
| `source/app` | Serviço (servidor + fila + histórico), instalador de VPK, Auto Organizar |
| `source/ui` | Interface (SDL2): telas, menu, diálogos |
| `source/platform` | O que muda entre Vita e PC (`platform_vita.cpp` / `platform_host.cpp`) |
| `host`, `tests` | Versão PC, testes automatizados e roteiro de capturas de tela |
| `assets` | Logo, LiveArea, ícones, fonte, certificados |

## Próximas fases

- [x] PSP e PS1 pelo Adrenaline
- [x] Visualizadores: imagem, texto, hexadecimal
- [x] Compactar em ZIP, FTP, atualizar LiveArea, busca
- [x] Player de áudio
- [x] Confirmar no Vita antes de liberar um novo aparelho na página web
- [x] Toque na tela
- [ ] Montar USB e descriptografar PFS — exigem plugins de kernel do VitaShell (a área em que um erro impede o Vita de ligar); fica para quando houver como testar num Vita
- [ ] QR pela câmera — precisa de testes no Vita de verdade

## Créditos e licença

GPLv3. Veja `NOTICE` para o que veio de onde.

- [3dsDL](https://github.com/ankushKun/3dsDL) de **ankushKun**: página web, servidor e motor de download.
- [VitaShell](https://github.com/TheOfficialFloW/VitaShell) de **TheFloW**: método de instalação de VPK e o `head.bin`.
- [VitaSDK](https://vitasdk.org), SDL2, libcurl, libarchive, fonte [Inter](https://rsms.me/inter/) (OFL), ícones [Lucide](https://lucide.dev) (ISC), [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) (MIT).
