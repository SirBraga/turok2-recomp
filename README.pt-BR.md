# Turok 2: Recompiled

[English](README.md)

[![release](https://img.shields.io/badge/release-Beta4-orange)](https://github.com/SirBraga/turok2-recomp/releases/tag/Beta4)
[![plataforma](https://img.shields.io/badge/plataforma-Windows%20x64-0078D6)](https://github.com/SirBraga/turok2-recomp/releases)
[![renderizador](https://img.shields.io/badge/renderizador-Vulkan%20%2F%20OpenGL-lightgrey)](#visual)

**Turok 2: Seeds of Evil** (Nintendo 64, USA 1.0) rodando de forma nativa no Windows, com a sua própria ROM: campanha completa, multiplayer local com bots, mouse e teclado, widescreen e altas taxas de quadros.

**[Baixar a Beta4 para Windows](https://github.com/SirBraga/turok2-recomp/releases/download/Beta4/Turok2-PC-offline.zip)** · [Notas da versão](https://github.com/SirBraga/turok2-recomp/releases/tag/Beta4) · [Relatar um bug](https://github.com/SirBraga/turok2-recomp/issues)

> **Esta é uma versão beta.** Bugs podem acontecer, então guarde uma cópia dos seus saves.

---

## Como jogar

1. Baixe o `Turok2-PC-offline.zip` e extraia em uma pasta nova.
2. Abra o `Turok2Launcher.exe`.
3. Clique em **Importar ROM...** e escolha a sua ROM do Turok 2 USA (`.z64`, `.v64` ou `.n64`), ou arraste o arquivo para a janela. Isso só é feito uma vez.
4. Escolha as opções e clique em **JOGAR**.

Saves, configurações e logs ficam em `%APPDATA%\turok2`, então o seu progresso continua ao trocar de versão.

### ROM necessária

A ROM **não** está incluída e nunca estará. Extraia de um cartucho que seja seu.

| Campo | Valor |
| --- | --- |
| Jogo | Turok 2: Seeds of Evil |
| Região | USA 1.0 |
| ID do cartucho | `NT2E` |
| Tamanho | 32 MB |
| SHA1 | `fb0400f21e3f043939ab56500c7b12a3231006f1` |

---

## O que tem na Beta4

- **Pular qualquer cutscene:** segure o botão esquerdo do mouse por 2 segundos. Um anel de progresso aparece no canto inferior direito.
- **Visual remasterizado:** perfis e ajustes em tempo real no menu F10.
- **Altas taxas de quadros:** original, 60 Hz, 120 Hz ou a taxa do seu monitor. O próprio jogo atualiza nessa taxa, sem interpolação de quadros.
- **Widescreen:** 4:3, 16:9, 16:10, 21:9, 32:9 ou automático pelo tamanho da janela.
- **Multiplayer local:** de 1 a 4 jogadores em tela dividida, mais até 8 bots com quatro níveis de dificuldade.
- **Português do Brasil e inglês:** as legendas agora ficam na tela até o fim da fala.
- **Mira com o mouse:** leitura direta, sem aceleração nem suavização.

O multiplayer online e em LAN está em desenvolvimento e vem **desativado nesta versão**.

### Visual

Aperte **F10** no jogo para mudar o visual:

| Perfil | O que faz |
| --- | --- |
| **Original N64** | Mantém o visual original |
| **Remaster** (padrão) | Bloom, suavização de serrilhado, nitidez, contraste, maior distância de visão, luzes e partículas mais fortes |
| **Cinematográfico** | Uma versão mais estilizada dos mesmos efeitos |
| **Personalizado** | Os seus próprios valores |

O Vulkan é o renderizador padrão e precisa de um driver com Vulkan 1.3. Sem ele, o jogo usa OpenGL, mas os efeitos de pós-processamento exigem Vulkan.

---

## Controles padrão

| Ação | Teclado e mouse | Controle |
| --- | --- | --- |
| Andar | W A S D | Analógico esquerdo |
| Olhar | Mouse ou setas | Analógico direito |
| Atirar | Clique esquerdo ou Ctrl | Gatilho direito |
| Mira / munição alternativa | Clique direito | |
| Pular | Espaço | Gatilho esquerdo ou botão superior direito |
| Rodas de armas | Segurar Q / E | Segurar A / B (Xbox) |
| Arma anterior / próxima | Roda do mouse para cima / baixo | |
| Escolher uma arma | 1 a 9, 0 | |
| Mapa | Tab | Botão superior esquerdo ou Back |
| Pausar | Esc ou Enter | Start |
| Pular cutscene | Segurar o clique esquerdo por 2 segundos | |
| Mostrar os controles | F1 | |
| Soltar / capturar o mouse | F2 | |
| Configurações | F10 | |
| Tela cheia | F11 | |

Você pode mudar os botões no launcher.

---

## Como relatar um bug

[Abra uma issue](https://github.com/SirBraga/turok2-recomp/issues) com a versão, a fase, o que você estava fazendo e se o problema se repete. Se o jogo fechou sozinho, anexe os arquivos de `%APPDATA%\turok2\logs`. Não anexe a ROM nem o `turok2.o2r`: os dois contêm dados do jogo.

---

## Duas versões, um repositório

| | Port nativo | Recompilação |
| --- | --- | --- |
| **Versões** | Beta4 | Beta, Beta2 e Beta3 |
| **Executável** | `Turok2Launcher.exe` | `Turok2Recompiled.exe` |
| **Como funciona** | C descompilado e compilado para PC, com libultraship | Código MIPS traduzido para C com N64Recomp, com RT64 |
| **Código-fonte** | Não está neste repositório | Este repositório |

O código daqui e as builds do GitHub Actions são da **recompilação**. Compilar este repositório não gera a Beta4. Os arquivos "Source code" que o GitHub anexa à Beta4 também são da recompilação.

### Compilar a recompilação

Você precisa do Visual Studio 2022 ou mais recente com Desktop C++, e do CMake.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1
```

O resultado vai para `dist\Turok2Recompiled\`. O GitHub Actions também gera o artefato `Turok2Recompiled-windows-x64`.

```text
projects/turok2-decomp/   port do jogo, funções recompiladas, patches, launcher
tools/N64Recomp/          recompilador estático
tools/N64ModernRuntime/   runtime
tools/rt64/               renderizador
tools/RecompFrontend/     menus e entrada
scripts/build-windows.ps1 pacote local de Windows
```

---

## Próximos passos

- [ ] Multiplayer online e em LAN
- [ ] Mais correções de bugs na campanha
- [ ] Pacotes de texturas HD e suporte a mods
- [ ] Estudar Turok 3 e Armorines, que são da mesma família de motor

---

## Uma nota do autor

Sou um fã enorme de **Turok 2**. É o jogo de N64 que eu nunca larguei de verdade: o Hub, Port of Adia, os totens de energia, a War Blade, o jeito que a trilha explode quando você cai num mundo novo. Eu queria isso no PC com a sua ROM, janela nativa, mouse de verdade, widescreen e uma taxa de quadros que o hardware original não tinha como oferecer.

Estou construindo porque eu amo o jogo, não porque está pronto. Joga. Quebra. Conta o que quebrou.

— **Pedro Braga** ([@SirBraga](https://github.com/SirBraga))

---

## Créditos

- [mgrz18/turok2-decomp](https://github.com/mgrz18/turok2-decomp): a descompilação do Turok 2 que serve de base para o port nativo
- [libultraship](https://github.com/Kenix3/libultraship): a camada de plataforma do port nativo
- [Drahsid/turok3](https://github.com/Drahsid/turok3) e [LibTEngine](https://github.com/Drahsid/LibTEngine): pesquisa sobre a mesma família de motor
- [N64Recomp](https://github.com/Mr-Wiseguy/N64Recomp), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime), [RT64](https://github.com/rt64/rt64) e [RecompFrontend](https://github.com/N64Recomp/RecompFrontend): a base da recompilação
- [splat](https://github.com/ethteck/splat), a comunidade N64Brew, Kaiser / Turok EX e todo mundo que manteve o Turok vivo

Notas completas: [`projects/turok2-decomp/CREDITS.md`](projects/turok2-decomp/CREDITS.md).

---

## Legal

Turok 2: Seeds of Evil e todos os materiais originais do jogo pertencem aos donos dos direitos. Este projeto não tem ligação com eles e **não** distribui a ROM.

O trabalho de engenharia reversa deste repositório é publicado sob [CC0 1.0](projects/turok2-decomp/LICENSE), salvo quando uma dependência incluída tiver licença própria.
