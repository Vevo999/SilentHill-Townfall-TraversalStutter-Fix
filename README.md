<p align="center">
  <img src="assets/cover.jpg" alt="SILENT HILL: Townfall - Traversal Stutter Fix" width="100%">
</p>

<h1 align="center">SILENT HILL: Townfall - Traversal Stutter Fix</h1>

<p align="center">
  <a href="https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/raw/main/download/SilentHill-Townfall-Traversal-Stutter-Fix-1.16.zip"><img src="https://img.shields.io/badge/⬇_DOWNLOAD-v1.16-c8261e?style=for-the-badge" alt="Download v1.16"></a>
  <img src="https://img.shields.io/badge/Unreal%20Engine-5.6-222?style=for-the-badge" alt="Unreal Engine 5.6">
  <img src="https://img.shields.io/badge/Windows-Steam-555?style=for-the-badge" alt="Windows, Steam">
</p>

<p align="center">
  <b><a href="#english">English</a></b> &nbsp;•&nbsp; <b><a href="#português">Português (Brasil)</a></b>
</p>

<p align="center">
  ⚡ Use it with <b><a href="https://github.com/BlueHeisenberg/SCSKiller">SCSKiller</a></b> for the shaders<br>
  ⚡ Use junto com o <b><a href="https://github.com/BlueHeisenberg/SCSKiller">SCSKiller</a></b> para as shaders
</p>

---

# English

A small DLL mod for **SILENT HILL: Townfall** (PC, Steam) that reduces the stutter you feel when walking into new areas and evens out the frame pacing, **without an FPS cap**. It also turns off motion blur, chromatic aberration and film grain. No game file is modified.

## Download

### ⬇️ [Download version 1.16 (zip)](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/raw/main/download/SilentHill-Townfall-Traversal-Stutter-Fix-1.16.zip)

Version 1.16 adapts to each PC: it picks its settings from your CPU, RAM, video memory, FPS and display. It has been played on one PC so far (8-thread CPU, 62 GB RAM, RTX 5090, 4K). The adaptation to other PCs was tested by simulating 8 configurations outside the game, so reports from other machines are welcome.

Previous version: [1.15 (zip)](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/raw/main/download/SilentHill-Townfall-Traversal-Stutter-Fix-1.15.zip), with fixed settings, tuned on that same PC.

## What it does

| Problem | What the mod does |
|---|---|
| Hitches when crossing into a new area (traversal stutter) | Areas, objects and garbage collection are processed in smaller slices per frame |
| Background loading competing with the image | One more engine thread reserved for building frames; fewer cores used for shader compilation while you play |
| Uneven frame pacing: one heavy frame in every five | The virtual texture work behind it is split into parallel tasks, and the start of the other frames is adjusted |
| Movement that looks uneven even at high FPS | Evens out the time step used to move the world and the mouse turn |
| Remaining spikes in area crossings | A small time reserve (about 1.5 ms, 2 ms at most), used only during crossings, hides part of them |
| 20-30 ms hitch when a cutscene starts | The game thread no longer waits for the audio thread |
| 24-32 ms hitch on camera cuts with DLSS | DLSS is reused instead of being created again |
| Game reading the same data from disk again and again | Larger read cache, sized from your RAM |
| Motion blur, chromatic aberration, film grain | Turned off (easy to undo in the ini) |

## Results

Measured while playing on the test PC (8-thread CPU, RTX 5090, 4K, 240 Hz VRR), with no FPS cap:

| | 1.16 (86 s) | 1.15 (222 s) |
|---|---|---|
| Average FPS | 104 | 106 |
| 1% low | 79 FPS | 81 FPS |
| Frames more than 1 ms off pace | 2.9% | 2.6% |
| Spikes above 5 ms, per minute | 2.8 | 2.2 |
| Worst frame | 19.6 ms | 19.3 ms |

On this PC the two versions perform the same: the differences are within the normal variation between parts of the game. What 1.16 adds is adapting to other PCs.

There is no measurement of the game without the mod, and your results will depend on your PC. No mod can promise zero stutter.

## Shaders: use it with SCSKiller

This mod handles area loading and frame pacing. **Shader compilation stutter is a separate problem, and [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller) is the tool I use for it.** SCSKiller is a free, open-source app by **BlueHeisenberg** that compiles a game's shaders into the graphics driver's cache before you play.

1. Get it from the [official releases page](https://github.com/BlueHeisenberg/SCSKiller/releases/latest) ([website](https://scskiller.com)).
2. Install this mod first, since changed settings can change which shaders the game needs.
3. In SCSKiller, turn on **Record** for Townfall, play for a few minutes and close the game.
4. Click **Compile**. Repeat after a driver update or when you reach new areas.

The two work side by side: SCSKiller uses `d3d12.dll` and this mod uses `dsound.dll`. SCSKiller is an independent project under GPL-3.0. None of its files or code are included here.

## Install

1. Close the game and extract the zip.
2. Steam → right-click the game → **Manage** → **Browse local files**.
3. Copy the **`Townfall`** folder from the zip into the game folder and merge. `dsound.dll` and `TownfallStutterFix.ini` must end up in `Townfall\Binaries\Win64`, next to `Townfall-Win64-Shipping.exe`.
4. Start the game. To check that it loaded, look for `TownfallStutterFix.log` in the same folder.

If another mod already uses `dsound.dll`, only one of the two can be installed.

**Linux / Steam Deck:** not tested. If you want to try, use the launch option `WINEDLLOVERRIDES="dsound=n,b" %command%`.

## Keys and settings

| Key | Function |
|---|---|
| F7 | Hide spikes during area crossings (on by default) |
| F8 | Manual FPS limit: none → 90 → 80 (no limit by default) |
| F9 | Frame pacing and even movement (on by default) |

For F7 and F9, two beeps mean on and one means off. For F8, one beep means no limit.

Everything else is in `TownfallStutterFix.ini` (a short guide in English at the top, the other comments in Portuguese). To bring motion blur, chromatic aberration or film grain back, put `;` in front of their lines and empty the `Keep=` line.

## Uninstall

1. Delete `dsound.dll` and every `TownfallStutterFix.*` file from `Townfall\Binaries\Win64`.
2. In `%LOCALAPPDATA%\Townfall\Saved\Config\Windows\Engine.ini`, delete the block from `; TownfallStutterFix begin` to `; TownfallStutterFix end`.

## Known limits

- It only recognizes the Steam executable, `Townfall-Win64-Shipping.exe`. With any other, it does nothing. A game update can also stop it from applying settings; the log says so.
- Above roughly 114 FPS, the test monitor (240 Hz, variable refresh rate) showed frames unevenly even though the game delivered them on pace. This is not fixed. If you notice it, try F8.
- If the game closes early twice in a row, the mod starts in a safe mode. Delete `TownfallStutterFix.guard` to turn everything back on.

## Report a problem

Open an [issue](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/issues) with `TownfallStutterFix.log`, your CPU, graphics card, RAM and monitor refresh rate. Read the log before posting it.

## Source code and credits

The full source is in [`src/`](src), one C++17 file per version. Build it with mingw-w64 by running `sh build.sh` inside the version's folder.

- **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)** by BlueHeisenberg: recommended for shader compilation.
- Built on what I learned from my earlier fixes, mainly [Hellraiser: Revival](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix) and [RoboCop: Rogue City](https://github.com/Vevo999/RoboCop-Rogue-City-Traversal-Stutter-Fix).
- Developed with the help of Claude (Anthropic).

[MIT license](LICENSE).

---

# Português

Um mod em DLL para **SILENT HILL: Townfall** (PC, Steam) que reduz os engasgos ao entrar em áreas novas e deixa o ritmo dos quadros mais regular, **sem teto de FPS**. Também desliga motion blur, aberração cromática e granulação. Nenhum arquivo do jogo é modificado.

## Baixar

### ⬇️ [Baixar a versão 1.16 (zip)](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/raw/main/download/SilentHill-Townfall-Traversal-Stutter-Fix-1.16.zip)

A versão 1.16 se adapta a cada PC: ela escolhe os ajustes pelo seu processador, RAM, memória de vídeo, FPS e tela. Até agora ela foi jogada em um PC (processador de 8 threads, 62 GB de RAM, RTX 5090, 4K). A adaptação a outros PCs foi testada simulando 8 configurações fora do jogo, então relatos de outras máquinas são bem-vindos.

Versão anterior: [1.15 (zip)](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/raw/main/download/SilentHill-Townfall-Traversal-Stutter-Fix-1.15.zip), com ajustes fixos, afinados nesse mesmo PC.

## O que faz

| Problema | O que o mod faz |
|---|---|
| Engasgos ao passar para uma área nova (traversal stutter) | Áreas, objetos e coleta de lixo são processados em fatias menores por quadro |
| Carregamento em segundo plano disputando com a imagem | Mais uma thread do motor reservada para montar os quadros; menos núcleos compilando shaders durante o jogo |
| Ritmo irregular: um quadro pesado a cada cinco | O trabalho de texturas virtuais que causa isso é dividido em tarefas paralelas, e o início dos outros quadros é ajustado |
| Movimento que parece irregular mesmo com FPS alto | Iguala o passo de tempo que move o mundo e o giro do mouse |
| Picos que sobram nas travessias | Uma pequena folga de tempo (cerca de 1,5 ms, no máximo 2 ms), usada só nas travessias, esconde parte deles |
| Engasgo de 20 a 30 ms no começo de uma cena | A thread do jogo não espera mais a thread de áudio |
| Engasgo de 24 a 32 ms nos cortes de câmera com DLSS | O DLSS é reaproveitado em vez de ser criado de novo |
| Jogo lendo os mesmos dados do disco várias vezes | Cache de leitura maior, conforme a sua RAM |
| Motion blur, aberração cromática e granulação | Desligados (fácil de desfazer no ini) |

## Resultados

Medido jogando no PC de teste (processador de 8 threads, RTX 5090, 4K, 240 Hz VRR), sem teto de FPS:

| | 1.16 (86 s) | 1.15 (222 s) |
|---|---|---|
| FPS médio | 104 | 106 |
| 1% low | 79 FPS | 81 FPS |
| Quadros mais de 1 ms fora do ritmo | 2,9% | 2,6% |
| Picos acima de 5 ms, por minuto | 2,8 | 2,2 |
| Pior quadro | 19,6 ms | 19,3 ms |

Nesse PC as duas versões têm o mesmo desempenho: as diferenças cabem na variação normal entre trechos do jogo. O que a 1.16 traz é a adaptação a outros PCs.

Não existe medição do jogo sem o mod, e o resultado depende do seu PC. Nenhum mod pode prometer zero engasgos.

## Shaders: use junto com o SCSKiller

Este mod cuida do carregamento das áreas e do ritmo dos quadros. **O engasgo de compilação de shaders é outro problema, e para ele eu uso o [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller).** O SCSKiller é um app gratuito e de código aberto, feito por **BlueHeisenberg**, que compila as shaders do jogo no cache do driver de vídeo antes de você jogar.

1. Baixe na [página oficial de releases](https://github.com/BlueHeisenberg/SCSKiller/releases/latest) ([site](https://scskiller.com)).
2. Instale este mod primeiro, porque mudar ajustes pode mudar as shaders que o jogo usa.
3. No SCSKiller, ligue a gravação (**Record**) para o Townfall, jogue alguns minutos e feche o jogo.
4. Clique em **Compilar** (**Compile**). Repita depois de atualizar o driver ou quando chegar a áreas novas.

Os dois funcionam lado a lado: o SCSKiller usa `d3d12.dll` e este mod usa `dsound.dll`. O SCSKiller é um projeto independente, com licença GPL-3.0. Nenhum arquivo ou código dele está incluído aqui.

## Instalar

1. Feche o jogo e extraia o zip.
2. Steam → botão direito no jogo → **Gerenciar** → **Ver arquivos locais**.
3. Copie a pasta **`Townfall`** do zip para a pasta do jogo e escolha mesclar. `dsound.dll` e `TownfallStutterFix.ini` devem ficar em `Townfall\Binaries\Win64`, ao lado do `Townfall-Win64-Shipping.exe`.
4. Abra o jogo. Para conferir se carregou, procure o `TownfallStutterFix.log` na mesma pasta.

Se outro mod já usa `dsound.dll`, só um dos dois pode ficar instalado.

**Linux / Steam Deck:** não testado. Se quiser tentar, use a opção de inicialização `WINEDLLOVERRIDES="dsound=n,b" %command%`.

## Teclas e ajustes

| Tecla | Função |
|---|---|
| F7 | Esconder picos nas travessias (ligado de fábrica) |
| F8 | Limite manual de FPS: livre → 90 → 80 (livre de fábrica) |
| F9 | Ritmo dos quadros e movimento regular (ligado de fábrica) |

Em F7 e F9, dois bipes significam ligado e um, desligado. Em F8, um bipe significa sem limite.

O resto fica no `TownfallStutterFix.ini`. Para trazer de volta o motion blur, a aberração cromática ou a granulação, coloque `;` na frente das linhas deles e esvazie a linha `Keep=`.

## Desinstalar

1. Apague `dsound.dll` e todos os arquivos `TownfallStutterFix.*` de `Townfall\Binaries\Win64`.
2. Em `%LOCALAPPDATA%\Townfall\Saved\Config\Windows\Engine.ini`, apague o bloco de `; TownfallStutterFix begin` até `; TownfallStutterFix end`.

## Limites conhecidos

- Só reconhece o executável da Steam, `Townfall-Win64-Shipping.exe`. Com qualquer outro, não faz nada. Uma atualização do jogo também pode impedir os ajustes; o log avisa.
- Acima de uns 114 FPS, o monitor de teste (240 Hz, taxa variável) mostrou os quadros de forma irregular, mesmo com o jogo entregando no ritmo. Isso não está corrigido. Se você notar, tente o F8.
- Se o jogo fechar cedo duas vezes seguidas, o mod abre em modo seguro. Apague `TownfallStutterFix.guard` para ligar tudo de novo.

## Relatar um problema

Abra uma [issue](https://github.com/Vevo999/SilentHill-Townfall-TraversalStutter-Fix/issues) com o `TownfallStutterFix.log`, seu processador, placa de vídeo, RAM e a taxa de atualização do monitor. Leia o log antes de publicar.

## Código-fonte e créditos

O código completo está em [`src/`](src), um arquivo C++17 por versão. Para compilar, use o mingw-w64 e rode `sh build.sh` dentro da pasta da versão.

- **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)**, de BlueHeisenberg: recomendado para a compilação de shaders.
- Feito com o que aprendi nos meus fixes anteriores, principalmente [Hellraiser: Revival](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix) e [RoboCop: Rogue City](https://github.com/Vevo999/RoboCop-Rogue-City-Traversal-Stutter-Fix).
- Desenvolvido com a ajuda do Claude (Anthropic).

[Licença MIT](LICENSE).

---

<p align="center"><sub>Unofficial fan-made mod, not affiliated with KONAMI or the game's developers. SILENT HILL and the cover art belong to their owners (© KONAMI). / Mod não oficial feito por fã, sem ligação com a KONAMI ou os desenvolvedores do jogo. SILENT HILL e a arte da capa pertencem aos seus donos (© KONAMI).</sub></p>
