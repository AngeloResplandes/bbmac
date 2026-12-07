# Plano: trazer as melhorias do bloodborne_pc (Supermedo) para o port de Mac

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Portar para o `bloodborne_mac_port` as correções de jogo, de estabilidade, de desempenho e de controles que o `bloodborne_pc` (Supermedo, 1.9.8.8) desenvolveu depois que os dois projetos se separaram, sem quebrar o que é próprio do Mac (processo GPU arm64, renderizador Metal, hooks de runtime, launcher Swift).

**Architecture:** Os dois repositórios têm o mesmo histórico até `cc001f9` (2026-10-01). Por isso a maior parte das mudanças entra por `git cherry-pick -n` a partir de um remote local apontando para `../bloodborne_pc`, com merge de 3 vias. O que no PC é específico de Vulkan, Windows ou placa de vídeo dedicada é reescrito para Metal ou fica de fora. As fases vão do menor risco e maior ganho (patches do jogo em Python) ao maior risco (núcleo de GPU e Metal). Cada fase termina com o jogo rodando e os testes passando.

**Tech Stack:** Python 3 (compilador de patches), C (runtime HLE, x86-64 sob Rosetta), C++20/Objective-C++ (núcleo shadPS4 + `renderer_metal`, arm64), Swift (launcher), `build_macos.sh --test`, `unittest`.

## Global Constraints

- O jogo-alvo é o CUSA03173 versão 1.09. Todo patch de eboot verifica os bytes originais (`check_original`) e é pulado com uma linha de log se não bater; nunca aborta o lançamento.
- Testes no jogo usam sempre `BB_DATA_DIR=$PWD/out/macdata`. **Nunca** rode testes contra `~/Library/Application Support/Bloodborne` (saves reais).
- Nunca anexe lldb/debugserver a um processo Rosetta e o mate; nunca mande sinais a threads do jogo (CLAUDE.md, "Gotchas").
- Nunca commite arquivos do jogo, `out/`, `deps/` ou o submódulo `gpu/third_party/fsr-vulkan`.
- O código próprio do Mac (`src/runtime_hooks.c`, `src/runtime_render_guard.c`, `src/runtime_mac_settings.c`, `src/runtime_exit_menu.c`, `gpu/shim/bbport_split.*`, `host/`, `gpu/shadps4/video_core/renderer_metal/`) tem prioridade em conflitos: a mudança do PC se adapta a ele, nunca o contrário.
- Toda mudança do PC trazida leva no commit a linha `Ported from Supermedo/bloodborne_pc <hash>` e mantém o SPDX `GPL-2.0-or-later` do arquivo de origem. Arquivos do PC sob GPL-3 (`launcher/bbport_fsr41*.py`, `bbport_fsr412.py`, `bbport_driver_runtime.py`) **não** são trazidos.
- Mensagens de commit, comentários e textos do jogo/launcher em inglês (convenção do repo).
- Cada mudança de desempenho é medida em A/B no mesmo cenário (o benchmark do launcher ou `BB_FRAME_STATS=1`) e registrada em `docs/FINDINGS.md`. Atalhos ficam registrados em `docs/MACOS_BACKLOG.md`.
- `$GAME` nos comandos abaixo é o caminho da **sua** pasta `CUSA03173` (definida uma vez na Task 0.1).

---

## Inventário: o que trazer, adaptar ou deixar de fora

Referência: commits do `bloodborne_pc` posteriores a `cc001f9`. O "Estado no Mac" foi conferido no código do Mac em 2026-12-07.

### Trazer (portável quase como está)

| Área | Commits do PC | O que faz | Estado no Mac |
|---|---|---|---|
| Patches de correção | `0ae6969`, `FIXES` em `scripts/patches.py` | Larger Frame Heaps, More Render Commands, NPC Talk Crash Fix, Laurence Cutscene Hang Fix, Black Clear Colour, sempre aplicados | Ausentes no `patches/Bloodborne.xml` do Mac |
| Física em FPS alto | `fabb3ce`, `7d6547c`, `d2063fb`, `7a39487`, `03094a7` (cloth, cloth_time) | Capas e roupas como no PS4 acima de 30 FPS; sem "chute" num engasgo | Ausente |
| Física em FPS alto | `e0bf9f4` (foliage_time), `a83f591` (air_drag), `3b99b54`, `c8f68fc` (effect_time) | Plantas, alcance do pulo e partículas (Ebrietas) corretos em 60/90/uncap | Ausente |
| Guardas de crash | `f199992` (crash_guards) | Evento online sem dados não derruba o jogo | Ausente (relevante para a 0.7 online) |
| Saves | `f7ea858` | Save escrito numa cópia e trocado num rename (crash no meio do save não corrompe) | Ausente |
| Runtime | `bac9cca` (parte `runtime_memory.c`) | Chamadas de memória escrevem resultados fora do lock (freeze) | Mesmo padrão presente no Mac (`direct_map`, `map_flexible`, `direct_allocate`, `virtual_query`) |
| Áudio | `d41e3da`, `52d4c75` | Áudio baixo em saída estéreo; fila SDL mais longa e threads de mix do FMOD primeiro | Ausente; alto-falante de MacBook é estéreo |
| DLC | `53bdccb` | Expansões dumpadas (The Old Hunters) reportadas ao jogo | Ausente em `runtime_content.c` |
| Núcleo GPU | `5ad7b47`, `7e8bd6c`, `136a72d`, `d259c2f`, `e6324aa`, `3a7cde8`, `4009083` | Correções do texture cache (evicção, imagens escritas pela GPU, views fora da imagem, imagens que nunca se movem) | 0 a 30% presentes |
| Núcleo GPU | `2c4ddeb`, `76f5b5f`, `9566a1d` | Draw com tabela de vertex buffer nula é pulado; IRQ de flip antes do label não para o jogo; offsets de buffer ≥ binding 40 dentro dos limites ("polígonos esticados") | Ausentes |
| Cache de shaders | `80b631e`, `2e887b8` | Cache escrito por outro build nunca é carregado (é refeito) | Ausente; o Mac conhece o problema (`serdes.h:109`) |

### Adaptar (a ideia vale, o código é Vulkan ou específico do PC)

| Área | Commits do PC | Como adaptar no Mac |
|---|---|---|
| Pular draws sem saída | `79c250c` / `b7a706e` | Mesma regra no `Rasterizer` (o Mac responde a oclusão com valores fixos em `liverpool.cpp`, então é seguro). Está no roadmap do Mac ("skip draws that produce nothing") |
| SSR em blocos de pixel em 4K | `6085365` (`VK_KHR_fragment_shading_rate`) | Metal: `MTLRasterizationRateMap` (variable rasterization rate) no passe de reflexo. Spike com medição antes |
| Jitter subpixel nas bordas | `be2b0ec` | Mesma correção no SPIR-V (`emit_spirv_special.cpp`) e no jitter do rasterizer; melhora o MetalFX/FSR |
| Pacing de apresentação 30/60/90 | `00092ba`, `dd1686d`, `d646b1d` | `bbport_present_pacing.h` + teste são portáveis; integração em `videoout/driver.cpp` e `mtl_present.mm` |
| Guarda de dispatch indireto | `7d6d64e` | O shader de guarda é GLSL/SPIR-V e passa pelo mesmo caminho SPIR-V→MSL do Mac; o lado Vulkan (`vk_indirect_guard.cpp`) é reescrito no encoder Metal |
| Entrada mais fresca | `9675796` | Leitura ao vivo do gamepad no `bb-probe` (o Mac já lê gamepads lá) |
| Câmera de mouse 1:1 | `edd20a5`, `d3a7584`, `ee2bec4` (`gpu/shim/bloodborne_cam.cpp`) | O backlog do Mac pede "a faster, more direct mouse camera". No Mac o mouse chega pelo bloco compartilhado do host (`runtime_pad_set_shared`) |
| Mouse troca o alvo do lock-on; movimento de teclado | `dbf61f8`, `a147eb8`, `576514c`, `4b930b1` | Em `src/runtime_pad.c` e `src/runtime_bindings.c` (o Mac não usa `input.ini`) |
| Ícones de botão conforme o dispositivo | `615841c`, `c804508`, `efdb099`, `b076d3c` | `bbport_prompts.cpp`/`bbport_prompt_icons.cpp` no host |
| FOV | `fov.py` (+ `mods.py --layer`) | O `mods.py` do Mac ainda não tem `--layer`; adicionar e criar um controle no launcher Swift |

### Deixar de fora (não se aplica ao Mac)

DLSS, FSR 4 / 4.1.x, ML-FG e frame generation FSR3/DLSS, NVIDIA Reflex / AMD Anti-Lag 2, VRR por Vulkan, HDR do Windows, tradução de instruções para CPUs antigas (`cpu_compat.py`: Rosetta faz isso), perfis e avisos de VRAM para placas dedicadas e o ring de staging de VRAM (`44e7644`, `96502c8`, `a1235ee`, `df3c4aa`, `cb5bbf4`: o arena do Mac é outro código, sem `Backing::SubRange`), travas de antivírus e arquivos do Windows, tela cheia exclusiva, "Add to Steam", o launcher em Python e as traduções, Discord, a correção de corrida do `ProcessCommands` (`e3d9e21`: o Mac já corrigiu de outro jeito em `liverpool.cpp:110`).

**Decisões que são suas, fora deste plano:** online pelo SuperMedo Server e o co-op seamless BBSC (o Mac tem a linha `release-0.7` com outra abordagem); Rebirth na Boneca (`rebirth.py`, 519 linhas, muda o save); troféus/conquistas; importação de saves do shadPS4 no launcher Swift. Ficam listados no fim como backlog.

---

## Estrutura de arquivos

| Arquivo | Responsabilidade | Fase |
|---|---|---|
| `scripts/cave.py` (novo) | Montador mínimo de código x86 (`Code`, `rel32`) e o mapa das cavernas no fim do segmento de código do eboot 1.09 | 1 |
| `scripts/cloth_time.py`, `cloth.py`, `foliage_time.py`, `air_drag.py`, `effect_time.py`, `crash_guards.py` (novos, do PC) | Um patch de código por arquivo, cada um com `check_original()` e `code_writes()` | 1 |
| `scripts/patches.py` | Lista `FIXES` sempre aplicada; `eboot_bytes()`; `code_patch_writes()`, que liga os scripts acima pelo `PatchAudit` | 1 |
| `patches/Bloodborne.xml` | Cinco entradas novas do PC | 1 |
| `tests/test_code_patches.py` (novo) | Sem sobreposição entre cavernas e sítios; regras de tempo de cloth, effect e air drag | 1 |
| `src/runtime_file.c` | Save atômico | 2 |
| `src/runtime_memory.c` | Resultados escritos fora do lock | 2 |
| `src/runtime_audio.c`, `src/runtime_thread.c` | Downmix estéreo e prioridade das threads do FMOD | 2 |
| `src/runtime_content.c` | DLC dumpada | 2 |
| `gpu/shadps4/video_core/texture_cache/*`, `common/slot_vector.h` | Correções do texture cache | 3 |
| `gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.cpp` (orquestrador, também no caminho Metal) | Draws pulados | 3 e 4 |
| `gpu/shim/bbport_present_pacing.h` (novo, do PC) | Pacing puro, sem dependência de API gráfica | 4 |
| `gpu/shim/bloodborne_cam.{h,cpp}` (novos, do PC) | Câmera de mouse direta | 5 |

---

## Fase 0: preparação

### Task 0.1: remote, branch e linha de base

**Files:**
- Modify: `docs/FINDINGS.md` (seção nova no fim)
- Create (local, não commitado): `out/macdata/launch.conf`

- [ ] **Step 1: Adicionar o repositório do PC como remote local**

```bash
cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port
git remote add supermedo ../bloodborne_pc
git fetch supermedo
git merge-base master supermedo/HEAD
```
Esperado: `cc001f9...` (o último commit em comum, de 2026-10-01).

- [ ] **Step 2: Criar a branch de trabalho**

```bash
git switch -c port-supermedo master
```

- [ ] **Step 3: Apontar a pasta de teste para o seu dump**

```bash
mkdir -p out/macdata/user
printf 'BB_GAME_DIR=%s\n' "$GAME" > out/macdata/launch.conf
python3 scripts/game_check.py "$GAME"
```
Esperado: o `game_check.py` termina com código 0.

- [ ] **Step 4: Rodar os testes atuais (linha de base)**

```bash
bash build_macos.sh --test 2>&1 | tail -20
```
Esperado: todas as suítes passam. Se alguma já falhar, anote em `docs/FINDINGS.md` antes de mudar qualquer coisa.

- [ ] **Step 5: Medir a linha de base com o benchmark**

Abra o app com `open -n --env BB_DATA_DIR=$PWD/out/macdata --env BB_LAUNCH_CONF=$PWD/out/macdata/launch.conf Bloodborne.app`, clique em **Benchmark…** e copie o `report.md` de `~/Library/Logs/Bloodborne/Benchmarks/<data>/` para uma seção `## 2026-12 Supermedo port: baseline` em `docs/FINDINGS.md`, com o modelo do Mac e a memória.

- [ ] **Step 6: Commit**

```bash
git add docs/FINDINGS.md
git commit -m "FINDINGS: baseline before porting bloodborne_pc fixes"
```

---

## Fase 1: patches do jogo (Python, risco baixo, ganho alto)

### Task 1.1: as cinco correções do XML, sempre aplicadas

**Files:**
- Modify: `patches/Bloodborne.xml`
- Modify: `scripts/patches.py` (perto de `FPS_PRESETS`, linha 20, e em `main()`)
- Test: `tests/test_patches.py`

**Interfaces:**
- Produces: `patches.FIXES: list[str]` (nomes de patch aplicados em todo lançamento)

- [ ] **Step 1: Escrever o teste que falha**

No fim de `tests/test_patches.py`, antes do `if __name__`:

```python
class FixesTest(unittest.TestCase):
    def test_fixes_exist_in_xml_for_109(self):
        import patches
        root = ET.parse(XML).getroot()
        found = {m.get('Name'): m.get('AppVer') for m in root.iter('Metadata')}
        for name in patches.FIXES:
            self.assertEqual(found.get(name), '01.09', name)

    def test_fix_list(self):
        import patches
        self.assertEqual(patches.FIXES, ['Larger Frame Heaps', 'More Render Commands',
                                         'NPC Talk Crash Fix', 'Laurence Cutscene Hang Fix',
                                         'Black Clear Colour'])

    def test_fixes_compile_together_with_the_larger_heap(self):
        import patches
        audit = PatchAudit()
        compile_patches(XML, patches.FIXES + ['Increased Graphics Heap Sizes'], '01.09', SEGMENTS, audit)
```

(`ET`, `XML`, `SEGMENTS`, `PatchAudit` e `compile_patches` já existem no topo do `test_patches.py` do Mac.)

- [ ] **Step 2: Rodar e ver falhar**

Run: `PYTHONPATH=tests python3 -m unittest test_patches.FixesTest -v`
Esperado: FAIL com `AttributeError: module 'patches' has no attribute 'FIXES'`.

- [ ] **Step 3: Copiar as cinco entradas do XML do PC**

```bash
python3 - <<'EOF'
import xml.etree.ElementTree as ET
from pathlib import Path
names = ['Larger Frame Heaps', 'More Render Commands', 'NPC Talk Crash Fix',
         'Laurence Cutscene Hang Fix', 'Black Clear Colour']
pc = Path('../bloodborne_pc/patches/Bloodborne.xml').read_text()
mac_path = Path('patches/Bloodborne.xml')
mac = mac_path.read_text()
blocks = []
for name in names:
    start = pc.index(f'<Metadata Title="Bloodborne" Name="{name}"')
    end = pc.index('</Metadata>', start) + len('</Metadata>')
    blocks.append('    ' + pc[start:end])
anchor = mac.rindex('</Metadata>') + len('</Metadata>')
mac_path.write_text(mac[:anchor] + '\n' + '\n'.join(blocks) + mac[anchor:])
ET.parse(mac_path)
EOF
```

- [ ] **Step 4: Declarar `FIXES` e aplicá-los em `main()`**

Em `scripts/patches.py`, logo depois de `FPS_PRESETS` (linha 21):

```python
# Crash and hang fixes from bloodborne_pc (Supermedo), applied on every launch.
# Ported from Supermedo/bloodborne_pc 0ae6969 and scripts/patches.py FIXES.
FIXES=['Larger Frame Heaps','More Render Commands','NPC Talk Crash Fix','Laurence Cutscene Hang Fix',
       'Black Clear Colour']
```

Em `main()`, troque

```python
    raw_names = fps_patches + [n.strip() for n in a.extra.split(';') if n.strip()]
```

por

```python
    raw_names = FIXES + fps_patches + [n.strip() for n in a.extra.split(';') if n.strip()]
    if os.environ.get('BB_FIXES') == '0':
        raw_names = raw_names[len(FIXES):]
```

- [ ] **Step 5: Rodar os testes**

Run: `PYTHONPATH=tests python3 -m unittest test_patches -v`
Esperado: PASS. Os bytes não se sobrepõem (o Larger Frame Heaps escreve em `0x04b36dc8–0x04b36dcb`; o "Increased Graphics Heap Sizes" do Mac, em `0x04b36dda` e `0x04b36de2`), mas os dois mexem na tabela de tamanhos do heap GFX. Rode o jogo uma vez acima de 1080p (Step 6 com `output_res=1440p`) e confira no log que o heap GFX e o arena da GPU não falham. Se falharem, aplique o Larger Frame Heaps só quando o heap maior estiver desligado e registre isso no `MACOS_BACKLOG.md`.

- [ ] **Step 6: Conferir no jogo**

```bash
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | tee out/fixes.log
```
Esperado: a linha `Patches: FPS preset ...` lista os cinco nomes; a tela antes do título fica preta, não cinza (Black Clear Colour); carregar um save e andar 5 minutos sem `Crash:`. Procure `Frame pool: new peak` no log: o limite agora é de 1024 KiB, não 256.

- [ ] **Step 7: Commit**

```bash
git add patches/Bloodborne.xml scripts/patches.py tests/test_patches.py
git commit -m "Patches: five crash/hang fixes applied on every launch

Larger Frame Heaps, More Render Commands, NPC Talk Crash Fix,
Laurence Cutscene Hang Fix, Black Clear Colour. BB_FIXES=0 turns them off.
Ported from Supermedo/bloodborne_pc 0ae6969 and its FIXES list."
```

### Task 1.2: infraestrutura de cavernas de código (`cave.py`, `eboot_bytes`)

**Files:**
- Create: `scripts/cave.py`
- Modify: `scripts/patches.py` (depois de `eboot_segments`, linha 294)
- Test: `tests/test_code_patches.py`

**Interfaces:**
- Produces: `cave.EBOOT_BASE = 0x400000`, `cave.CODE_END = 0x50D96DC`, `cave.CAVE = 0x50D9700`, `cave.CAVE_END = 0x50DA000`, `cave.rel32(at, end, target) -> bytes`, `class cave.Code(offset)` com `.offset`, `.data`, `.here`, `.raw(hex)`, `.call(target)`, `.jmp(target)`, `.lea(prefix, target)`, e `cave.check_segments(segments)`; `patches.eboot_bytes(elf, start, end) -> bytes`.

No Mac, o menu de saída e o Mac Settings são hooks em C de runtime (`runtime_exit_menu.c`, `runtime_mac_settings.c`) e não usam a página `0x50D9700–0x50DA000`. Os scripts do PC podem então manter os mesmos endereços (o que facilita comparar com o PC), desde que nada do Mac escreva lá. O Step 1 verifica isso.

- [ ] **Step 1: Confirmar que a página das cavernas está livre no Mac**

```bash
grep -rniE '0x50d9[0-9a-f]{3}|0x50da000|0x56d3f9' src gpu/shim scripts host || echo FREE
```
Esperado: `FREE`. Se aparecer algo, pare e redistribua as cavernas antes de seguir.

- [ ] **Step 2: Escrever o teste que falha**

`tests/test_code_patches.py`:

```python
# SPDX-License-Identifier: GPL-2.0-or-later
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import cave  # noqa: E402
import patches  # noqa: E402


def tiny_elf(segments):
    """A minimal ELF64 header with PT_LOADs: (vaddr, file bytes, memsz)."""
    phoff, phentsize = 0x40, 0x38
    out = bytearray(phoff + phentsize * len(segments))
    struct.pack_into('<Q', out, 0x20, phoff)
    struct.pack_into('<HH', out, 0x36, phentsize, len(segments))
    for i, (vaddr, data, memsz) in enumerate(segments):
        offset = len(out)
        out += data
        struct.pack_into('<IIQQQQQQ', out, phoff + i * phentsize,
                         1, 5, offset, vaddr, vaddr, len(data), memsz, 0x1000)
    return bytes(out)


class CaveTest(unittest.TestCase):
    def test_code_encodes_relative_jump_and_call(self):
        code = cave.Code(0x1000)
        code.jmp(0x2000)
        code.call(0x1000)
        self.assertEqual(code.data[:5], b'\xe9' + struct.pack('<i', 0x2000 - 0x1005))
        self.assertEqual(code.data[5:], b'\xe8' + struct.pack('<i', 0x1000 - 0x100A))
        self.assertEqual(code.here, 0x100A)

    def test_cave_page(self):
        self.assertEqual(cave.CAVE_END, 0x50DA000)
        self.assertLess(cave.CODE_END, cave.CAVE)

    def test_check_segments(self):
        cave.check_segments([(0x400000, cave.CODE_END), (0x5100000, 0x5200000)])
        with self.assertRaises(ValueError):
            cave.check_segments([(0x400000, cave.CODE_END + 0x10)])

    def test_eboot_bytes_reads_file_and_zero_fills(self):
        elf = tiny_elf([(0x1000, b'\x11\x22\x33', 0x10)])
        self.assertEqual(patches.eboot_bytes(elf, 0x1001, 0x1005), b'\x22\x33\x00\x00')


if __name__ == '__main__':
    unittest.main()
```

- [ ] **Step 3: Rodar e ver falhar**

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches -v`
Esperado: FAIL com `ModuleNotFoundError: No module named 'cave'`.

- [ ] **Step 4: Criar `scripts/cave.py`**

```python
# SPDX-License-Identifier: GPL-2.0-or-later
"""Code caves in the 1.09 eboot: a minimal x86-64 assembler for rip-relative code and the free
tail of the code segment's last page. Taken from Supermedo/bloodborne_pc scripts/quit_menu.py
(its Code class and segment check); the Mac port's menus are runtime hooks, so the whole page
from CAVE to CAVE_END is free for the code patches (cloth_time.py, cloth.py, ...)."""
import struct

EBOOT_BASE = 0x400000
CODE_END = 0x50D96DC                      # end of the code segment (image offset)
CAVE = 0x50D9700
CAVE_END = (CODE_END + 0xFFF) & ~0xFFF    # 0x50DA000: the end of that 4 KiB page


def rel32(at, end, target):
    return struct.pack('<i', target - (at + end))


class Code:
    """Machine code placed at an image offset, with rip-relative references."""

    def __init__(self, offset):
        self.offset, self.data, self.messages = offset, bytearray(), []

    @property
    def here(self):
        return self.offset + len(self.data)

    def raw(self, hexbytes):
        self.data += bytes.fromhex(hexbytes)

    def call(self, target):
        self.data += b'\xe8' + struct.pack('<i', target - (self.here + 5))

    def jmp(self, target):
        self.data += b'\xe9' + struct.pack('<i', target - (self.here + 5))

    def lea(self, prefix, target):  # prefix: '488d3d' (rdi), '488d05' (rax)
        self.data += bytes.fromhex(prefix) + struct.pack('<i', target - (self.here + 7))


def check_segments(segments):
    """segments: [(start, end)] of the eboot's PT_LOADs, as image offsets. Raises unless the code
    segment ends at CODE_END and nothing else lies in the rest of its page."""
    if not any(end == CODE_END for _, end in segments) or \
            any(start < CAVE_END and end > CODE_END for start, end in segments if end != CODE_END):
        raise ValueError('Code caves: unexpected code segment layout')
```

- [ ] **Step 5: Adicionar `eboot_bytes` ao `patches.py`**

Logo depois de `def eboot_segments(elf):` (linha 294 do Mac), cole a função do PC (`../bloodborne_pc/scripts/patches.py:305-314`):

```python
def eboot_bytes(elf,start,end):
    """The eboot's memory image at [start, end): its PT_LOAD file bytes, zero past their file size."""
    phoff,=struct.unpack_from('<Q',elf,0x20)
    phentsize,phnum=struct.unpack_from('<HH',elf,0x36)
    out=bytearray(end-start)
    for i in range(phnum):
        kind,_,offset,vaddr,_,filesz,_,_=struct.unpack_from('<IIQQQQQQ',elf,phoff+i*phentsize)
        low,high=max(start,vaddr),min(end,vaddr+filesz)
        if kind==1 and low<high: out[low-start:high-start]=elf[offset+low-vaddr:offset+high-vaddr]
    return bytes(out)
```

Atenção: os endereços em `check_segments` e em `eboot_segments` precisam estar na mesma base. No PC, `quit_menu.check_segments(eboot_segments(elf))` compara direto com `CODE_END`, um offset de imagem. Confira se o `eboot.elf` gerado pelo `prepare.py` do Mac tem `vaddr` com base 0. Se a base for `0x400000`, subtraia `cave.EBOOT_BASE` dos segmentos antes de chamar `check_segments`, e anote isso no topo de `cave.py`.

- [ ] **Step 6: Rodar os testes**

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches -v`
Esperado: PASS (4 testes).

- [ ] **Step 7: Commit**

```bash
git add scripts/cave.py scripts/patches.py tests/test_code_patches.py
git commit -m "Patches: code cave helper and eboot_bytes for code patches

Ported from Supermedo/bloodborne_pc scripts/quit_menu.py (Code, check_segments)
and scripts/patches.py (eboot_bytes)."
```

### Task 1.3: tempo estável do cloth e "Cloth as on PS4"

**Files:**
- Create: `scripts/cloth_time.py`, `scripts/cloth.py` (do PC, `quit_menu` → `cave`)
- Modify: `scripts/patches.py` (nova função `code_patch_writes` chamada em `main()`)
- Test: `tests/test_cloth_time.py`, `tests/test_cloth.py` (do PC, adaptados)

**Interfaces:**
- Consumes: `cave.Code`, `cave.CAVE_END`, `cave.EBOOT_BASE`, `patches.eboot_bytes`
- Produces: `patches.code_patch_writes(elf: bytes, names: list[str], settings: dict, audit: PatchAudit) -> list[tuple[int, bytes]]` (acrescenta nomes em `names`); `cloth_time.STEADY_TIME` (lido por cloth, foliage_time e effect_time)

- [ ] **Step 1: Trazer os scripts e os testes**

```bash
for f in cloth_time cloth; do
  sed -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402  (Mac: scripts\/cave.py)/' \
      ../bloodborne_pc/scripts/$f.py > scripts/$f.py
  cp ../bloodborne_pc/tests/test_$f.py tests/test_$f.py
done
grep -n "quit_menu\.\(CAVE\|CODE_END\|CAVE_END\|EBOOT_BASE\|Code\|rel32\)" scripts/cloth_time.py scripts/cloth.py | head
```

O alias `import cave as quit_menu` mantém o código do PC idêntico (só o import muda), o que facilita trazer correções futuras com `diff`. Confirme que todo `quit_menu.<nome>` usado existe em `cave.py`. Se aparecer `quit_menu.TEXT`, `quit_menu.BROWSER` ou outro nome que não existe lá, pare: aquele trecho depende do menu Quit do PC e precisa ser reescrito.

- [ ] **Step 2: Adaptar os testes do PC**

Os testes do PC importam `pc_menu`, `rebirth` e `crash_guards` só para checar que as cavernas não se sobrepõem. No Mac:

```bash
sed -i '' -e '/^import pc_menu/d' -e '/^import rebirth/d' -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402/' tests/test_cloth_time.py tests/test_cloth.py
PYTHONPATH=tests python3 -m unittest test_cloth_time test_cloth -v 2>&1 | tail -20
```

Apague (ou troque por `self.skipTest('PC-only cave')`) cada teste que falhar com `NameError` em `pc_menu`/`rebirth`. A garantia de que nada se sobrepõe passa para o Step 4. O resto (a regra de 5% por quadro, o teto de 1/30 s, a correção de Verlet) precisa passar sem mudança.

- [ ] **Step 3: Escrever o teste de integração que falha**

Acrescente em `tests/test_code_patches.py`:

```python
class CodePatchWiringTest(unittest.TestCase):
    def test_cloth_writes_stay_in_their_caves_and_do_not_overlap(self):
        import cloth
        import cloth_time
        writes = cloth_time.code_writes() + cloth.code_writes()
        spans = sorted((at, at + len(data)) for at, data in writes)
        for (a0, a1), (b0, b1) in zip(spans, spans[1:]):
            self.assertLessEqual(a1, b0, f'{a0:#x}..{a1:#x} overlaps {b0:#x}..{b1:#x}')

    def test_code_patch_writes_is_wired(self):
        self.assertTrue(callable(patches.code_patch_writes))
```

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches.CodePatchWiringTest -v`
Esperado: o primeiro teste passa, o segundo falha com `AttributeError: ... 'code_patch_writes'`.

- [ ] **Step 4: Ligar os patches de código pelo `PatchAudit`**

Em `scripts/patches.py`, antes de `def main():`:

```python
def code_patch_writes(elf, names, settings, audit):
    """The port's own code patches (Supermedo/bloodborne_pc), each checked against the 1.09
    bytes it replaces and skipped with a log line otherwise. Order matters: cloth.py reads
    cloth_time.py's steady time."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import cave
    writes = []
    def image(start, end):
        return eboot_bytes(elf, start, end)
    def add(label, module, **kwargs):
        try:
            module.check_original(image)
            writes.extend(audit.add(label, module.code_writes(**kwargs)))
            names.append(label)
            return True
        except ValueError as error:
            print(f'Patches: {error}; {label.lower()} skipped')
            return False
    cave.check_segments(eboot_segments(elf))
    import cloth_time
    steady = os.environ.get('BB_CLOTH_TIME') != '0' and add('Steady cloth time', cloth_time)
    if steady and settings.get('steady_cloth', '1') != '0' and os.environ.get('BB_STEADY_CLOTH') != '0':
        import cloth
        add('Steady cloth', cloth)
    return writes
```

Em `main()`, logo antes de `if a.patches_dir:` (as patches externas vêm depois das internas):

```python
    if os.environ.get('BB_CODE_PATCHES') != '0':
        writes += code_patch_writes((a.out/'eboot.elf').read_bytes(), names, read_settings(a.settings), audit)
```

Confira que `os`, `sys` e `Path` já são importados no topo do `patches.py` do Mac (são, nas linhas 7–15).

- [ ] **Step 5: Rodar todos os testes de patch**

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches test_cloth_time test_cloth test_patches -v 2>&1 | tail -5`
Esperado: `OK`.

- [ ] **Step 6: Proteger os hooks do Mac**

O Mac recusa patches que mudam o prólogo de um hook ativo (`runtime_patch_conflict`, `src/runtime_patch_guard.h`). Confira que nenhum sítio do cloth cai num hook:

```bash
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | grep -iE 'patch.*(conflict|refus|skip)|Steady cloth'
```
Esperado: `Steady cloth time` e `Steady cloth` aparecem na lista de patches, sem nenhuma linha de conflito.

- [ ] **Step 7: Conferir no jogo (frame rate sem limite)**

Com `fps_cap=120` e `game_timing=variable` no `out/macdata/bbport.ini`, fique 2 minutos parado no Hunter's Dream olhando a capa do personagem. Esperado: a capa cai como a 30 FPS e não dá "chutes" nos engasgos. Compare com `BB_CLOTH_TIME=0 BB_STEADY_CLOTH=0` e registre em `docs/FINDINGS.md`.

- [ ] **Step 8: Commit**

```bash
git add scripts/cloth_time.py scripts/cloth.py scripts/patches.py tests/test_cloth_time.py tests/test_cloth.py tests/test_code_patches.py docs/FINDINGS.md
git commit -m "Patches: steady cloth time and cloth as on PS4 at any frame rate

BB_CLOTH_TIME=0 / BB_STEADY_CLOTH=0 (bbport.ini steady_cloth=0) turn them off.
Ported from Supermedo/bloodborne_pc fabb3ce, 7d6547c, d2063fb, 7a39487, 03094a7."
```

### Task 1.4: plantas, pulo e efeitos (Ebrietas) em qualquer frame rate

**Files:**
- Create: `scripts/foliage_time.py`, `scripts/air_drag.py`, `scripts/effect_time.py`
- Modify: `scripts/patches.py` (`code_patch_writes`)
- Test: `tests/test_foliage_time.py`, `tests/test_air_drag.py`, `tests/test_effect_time.py` (do PC)

**Interfaces:**
- Consumes: `patches.code_patch_writes` (Task 1.3), `cloth.CODE_END`, `cloth_time.STEADY_TIME`
- Produces: os nomes de patch `Plant sway time`, `Jumps as at 30 FPS` e `Effects in 1/60 s steps`

- [ ] **Step 1: Trazer scripts e testes**

```bash
for f in foliage_time air_drag effect_time; do
  sed -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402  (Mac: scripts\/cave.py)/' \
      ../bloodborne_pc/scripts/$f.py > scripts/$f.py
  sed -e '/^import pc_menu/d' -e '/^import rebirth/d' \
      -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402/' \
      ../bloodborne_pc/tests/test_$f.py > tests/test_$f.py
done
PYTHONPATH=tests python3 -m unittest test_foliage_time test_air_drag test_effect_time -v 2>&1 | tail -15
```
Esperado: passa, exceto testes que dependem de `pc_menu`/`rebirth`; pule esses como na Task 1.3.

- [ ] **Step 2: Estender o teste de sobreposição (falha primeiro)**

Em `tests/test_code_patches.py`, troque o primeiro teste de `CodePatchWiringTest` por:

```python
    def test_all_code_patch_writes_are_disjoint(self):
        import air_drag, cloth, cloth_time, effect_time, foliage_time
        writes = (cloth_time.code_writes() + cloth.code_writes() + foliage_time.code_writes() +
                  air_drag.code_writes() + effect_time.code_writes(measured=True))
        spans = sorted((at, at + len(data)) for at, data in writes)
        for (a0, a1), (b0, b1) in zip(spans, spans[1:]):
            self.assertLessEqual(a1, b0, f'{a0:#x}..{a1:#x} overlaps {b0:#x}..{b1:#x}')

    def test_effect_time_only_with_fast_presets(self):
        self.assertEqual(patches.EFFECT_TIME_PRESETS, ('Uncap FPS++', '90 FPS++'))
```

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches -v`
Esperado: o primeiro passa; o segundo falha (`EFFECT_TIME_PRESETS` ainda não existe).

- [ ] **Step 3: Ligar os três em `code_patch_writes`**

No topo do `patches.py`, perto de `FIXES`:

```python
EFFECT_TIME_PRESETS=('Uncap FPS++','90 FPS++')
```

Em `code_patch_writes`, antes do `return writes`:

```python
    if os.environ.get('BB_FOLIAGE_TIME') != '0':
        import foliage_time
        add('Plant sway time', foliage_time)
    if os.environ.get('BB_AIR_DRAG') != '0':
        import air_drag
        add('Jumps as at 30 FPS', air_drag)
    if any(p in names for p in EFFECT_TIME_PRESETS) and os.environ.get('BB_EFFECT_TIME') != '0':
        import effect_time
        add('Effects in 1/60 s steps', effect_time, measured='Uncap FPS++' in names)
```

- [ ] **Step 4: Rodar os testes**

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches test_foliage_time test_air_drag test_effect_time test_patches -v 2>&1 | tail -3`
Esperado: `OK`.

- [ ] **Step 5: Conferir no jogo**

1. Pulo: com `fps_cap=120` e sem limite, pule do parapeito atrás da primeira lanterna de Central Yharnam. O alcance deve ficar parecido com o de 30 FPS (o docstring do `air_drag.py` registra 5,9 m a 30 FPS contra 3,1 m sem o patch a 120).
2. Ebrietas (se tiver um save nela): `BB_FRAME_STATS=1` sem limite; o número de draws no pico deve ficar perto do de 60 FPS++, não 5–6 vezes maior.
3. Plantas no Hunter's Dream: balançam no mesmo ritmo a 60 e a 120 FPS.

Registre os resultados em `docs/FINDINGS.md`.

- [ ] **Step 6: Commit**

```bash
git add scripts/foliage_time.py scripts/air_drag.py scripts/effect_time.py scripts/patches.py tests/test_foliage_time.py tests/test_air_drag.py tests/test_effect_time.py tests/test_code_patches.py docs/FINDINGS.md
git commit -m "Patches: plant sway, jumps and effects as at 30/60 FPS at any frame rate

BB_FOLIAGE_TIME=0, BB_AIR_DRAG=0, BB_EFFECT_TIME=0 turn them off.
Ported from Supermedo/bloodborne_pc e0bf9f4, a83f591, 3b99b54, c8f68fc."
```

### Task 1.5: guardas de crash

**Files:**
- Create: `scripts/crash_guards.py`
- Modify: `scripts/patches.py` (`code_patch_writes`)
- Test: `tests/test_crash_guards.py` (do PC)

- [ ] **Step 1: Trazer script e teste**

No PC, `crash_guards.CAVE = quit_menu.CAVE + 0x1C0` (0x50D98C0) cai no meio da página. Com `cave.CAVE = 0x50D9700` o endereço fica igual. Antes de seguir, confirme que ele não colide com `cloth_time` (que vai até 0x50D9894) nem com `effect_time` (até 0x50D98C0):

```bash
sed -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402  (Mac: scripts\/cave.py)/' ../bloodborne_pc/scripts/crash_guards.py > scripts/crash_guards.py
sed -e '/^import pc_menu/d' -e '/^import rebirth/d' -e 's/^import quit_menu  # noqa: E402/import cave as quit_menu  # noqa: E402/' ../bloodborne_pc/tests/test_crash_guards.py > tests/test_crash_guards.py
PYTHONPATH=tests python3 -m unittest test_crash_guards -v 2>&1 | tail -5
```

- [ ] **Step 2: Incluir no teste de sobreposição e ver falhar**

Em `test_all_code_patch_writes_are_disjoint`, acrescente `import crash_guards` e `+ crash_guards.code_writes()` à soma. Acrescente também:

```python
    def test_crash_guards_named(self):
        self.assertIn('Crash guards', patches.CODE_PATCH_NAMES)
```

E no topo do `patches.py` crie a lista que o teste espera (ela também documenta a ordem):

```python
CODE_PATCH_NAMES=('Steady cloth time','Steady cloth','Plant sway time','Jumps as at 30 FPS',
                  'Effects in 1/60 s steps','Crash guards')
```

Run: `PYTHONPATH=tests python3 -m unittest test_code_patches -v`
Esperado: passa se não houver sobreposição; se houver, o teste mostra os dois intervalos.

- [ ] **Step 3: Ligar em `code_patch_writes`**

Antes do `return writes`:

```python
    if os.environ.get('BB_CRASH_GUARDS') != '0':
        import crash_guards
        add('Crash guards', crash_guards)
```

- [ ] **Step 4: Testes e commit**

```bash
python3 -m unittest discover -s tests -p 'test_*.py' 2>&1 | tail -3
git add scripts/crash_guards.py scripts/patches.py tests/test_crash_guards.py tests/test_code_patches.py
git commit -m "Patches: crash guard for an online event without its data

BB_CRASH_GUARDS=0 turns it off. Ported from Supermedo/bloodborne_pc f199992."
```
Esperado na descoberta: `OK` (testes que precisam de Swift ou do jogo continuam no `build_macos.sh --test`).

### Task 1.6: chaves no launcher e no menu do jogo

**Files:**
- Modify: `launcher/Model/GameSettings.swift`, `launcher/App/LauncherView.swift` (página Advanced)
- Modify: `gpu/shim/bbport_settings.cpp`, `gpu/shim/bbport_settings.h` (manter a chave `steady_cloth` ao reescrever o ini)
- Test: `launcher/Tests/main.swift`, `tests/test_settings_keep.cpp`

- [ ] **Step 1: Teste que falha (Swift)**

Em `launcher/Tests/main.swift`, siga o padrão dos testes de `GameSettings` que já existem (procure `func test` e `check(`) e acrescente:

```swift
check(GameSettings.parse("steady_cloth=0\n").steadyCloth == false, "steady_cloth=0 is read")
check(GameSettings.parse("").steadyCloth == true, "steady_cloth defaults on")
check(GameSettings(steadyCloth: false).serialized().contains("steady_cloth=0"), "steady_cloth=0 is written")
```

Ajuste o nome do parser e do serializador para os que `GameSettings.swift` já usa (abra o arquivo e copie a forma de uma chave booleana existente, por exemplo a de `skip intro`).

Run: `bash scripts/macos/build_launcher.sh --test`
Esperado: falha de compilação (`steadyCloth` não existe).

- [ ] **Step 2: Implementar `steadyCloth` em `GameSettings.swift`** espelhando uma chave booleana existente (propriedade, leitura `steady_cloth`, padrão `true`, escrita `0/1`) e um toggle "Steady cloth (as on PS4)" na página Advanced → Performance do `LauncherView.swift`.

- [ ] **Step 3: Testes**

```bash
bash scripts/macos/build_launcher.sh --test
bash build_macos.sh --test 2>&1 | tail -5
```
Esperado: os dois passam. O `test_settings_keep.cpp` garante que o overlay ⌘, não apague a chave nova; se ele falhar, acrescente `steady_cloth` à lista de chaves mantidas em `bbport_settings.cpp`.

- [ ] **Step 4: Commit**

```bash
git add launcher gpu/shim/bbport_settings.cpp gpu/shim/bbport_settings.h tests/test_settings_keep.cpp
git commit -m "Launcher: steady cloth switch (bbport.ini steady_cloth)"
```

---

## Fase 2: runtime (C, processo x86-64)

Todas as tasks desta fase usam o mesmo fluxo de cherry-pick:

```bash
git cherry-pick -n <hash>
git restore --staged --worktree -- launcher docs README.md packaging tests/test_launcher* 2>/dev/null
git status --short
```
Resolva os conflitos mantendo o código do Mac (Global Constraints) e só então rode os testes.

### Task 2.1: save atômico

**Files:**
- Modify: `src/runtime_file.c`
- Test: `tests/test_runtime.c`

**Interfaces:**
- Consumes: `runtime_file_configure(app0, user)`, `runtime_file_mount(guest, host)`, `runtime_file_open/write/close` (`src/runtime.h`)

- [ ] **Step 1: Escrever o teste que falha**

Em `tests/test_runtime.c`, uma função nova chamada de `main()`:

```c
static void test_save_commit_on_close(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    assert(mkdtemp(dir));
    char file[256]; snprintf(file, sizeof(file), "%s/userdata0010", dir);
    FILE *f = fopen(file, "wb"); fputs("old", f); fclose(f);
    assert(runtime_file_mount("/savedata0", dir) == 0);
    int64_t fd = runtime_file_open("/savedata0/userdata0010", 0x0601 /* O_WRONLY|O_CREAT|O_TRUNC, FreeBSD */, 0644);
    assert(fd >= 0);
    assert(runtime_file_write((int)fd, "new", 3) == 3);
    char seen[8] = {0};
    f = fopen(file, "rb"); fread(seen, 1, sizeof(seen) - 1, f); fclose(f);
    assert(!strcmp(seen, "old"));          /* still the old save while it is being written */
    assert(runtime_file_close((int)fd) == 0);
    memset(seen, 0, sizeof(seen));
    f = fopen(file, "rb"); fread(seen, 1, sizeof(seen) - 1, f); fclose(f);
    assert(!strcmp(seen, "new"));          /* replaced in one rename on close */
    runtime_file_unmount("/savedata0");
}
```

Confira o valor de `O_WRONLY|O_CREAT|O_TRUNC` que `do_open` em `src/runtime_file.c` espera: as flags vêm do convidado no formato FreeBSD (`O_WRONLY=1`, `O_CREAT=0x200`, `O_TRUNC=0x400`). Se `do_open` converter de outro jeito, use a constante que ele aceita.

Run: `bash build_macos.sh --test 2>&1 | grep -A3 runtime-test`
Esperado: `Assertion failed: (!strcmp(seen, "old"))`.

- [ ] **Step 2: Trazer a mudança**

```bash
git cherry-pick -n f7ea858
```
O PC usa `MoveFileEx` dentro de `#ifdef _WIN32`; o Mac tirou o código Windows. Mantenha só o ramo POSIX (`rename` + `fsync` do diretório) e apague o ramo `_WIN32`. O `remove_stale_temps` roda quando o diretório de saves é montado: confira que ele usa o `runtime_savedata_dir` do Mac (que respeita `BB_SAVE_DIR`).

- [ ] **Step 3: Rodar os testes**

Run: `bash build_macos.sh --test 2>&1 | tail -5`
Esperado: todas as suítes passam.

- [ ] **Step 4: Conferir no jogo**

Com `BB_SAVE_TRACE=1`, entre no jogo com o save de teste, acenda uma lanterna (o jogo salva) e saia por Exit Game. Esperado no log: `open ... temp`, `commit ... rename` para cada `userdata`; nenhum arquivo `*.tmp*` sobrando em `out/macdata/user/savedata`.

- [ ] **Step 5: Commit**

```bash
git add src/runtime_file.c tests/test_runtime.c
git commit -m "Saves: write save files to a copy and replace them in one rename

BB_SAVE_TRACE=1 logs every save file operation.
Ported from Supermedo/bloodborne_pc f7ea858 (POSIX path only)."
```

### Task 2.2: chamadas de memória sem escrever sob o lock

**Files:**
- Modify: `src/runtime_memory.c` (`direct_allocate` ~400, `direct_map` 438, `map_flexible` 527, `virtual_query` 591, `direct_memory_type` 609, mapeamento em lote e consulta de proteção)

**Por que vale no Mac:** no modo dividido, uma escrita do runtime numa página rastreada pela GPU vira um fault em `bb-probe`, que espera a resposta do `bbgpu-host` (`gpu_process.c`). Se esse caminho precisar da mesma rwlock que o fault está segurando, o jogo trava. É o mesmo padrão que o PC corrigiu. Mesmo que não haja deadlock no Mac, escrever fora do lock encurta a seção crítica.

- [ ] **Step 1: Trazer só a parte do runtime**

```bash
git cherry-pick -n bac9cca
git restore --staged --worktree -- gpu/shadps4/video_core/page_manager.cpp
git diff --stat
```
A parte do `page_manager.cpp` trata dos workers de preparação de draw do Vulkan; o Mac tem outro arranjo de threads no host. Ela fica para a Task 3.4.

- [ ] **Step 2: Conferir cada função**

Para cada função do Step 1 do PC (`direct_allocate`, `direct_map`, `map_flexible`, mapeamento em lote, `virtual_query`, consulta de proteção, `direct_memory_type`), confirme no diff resolvido que (a) os ponteiros do jogo são lidos antes de `read_lock()`/`write_lock()`; (b) os resultados vão para variáveis locais; (c) a escrita na estrutura do jogo acontece depois de `*_unlock()`. Em `virtual_query`, monte a `VirtualQueryInfo` numa variável local `VirtualQueryInfo out` e faça `*info = out;` depois de `read_unlock()`.

- [ ] **Step 3: Testes**

Run: `bash build_macos.sh --test 2>&1 | tail -5`
Esperado: passam (`runtime-test` cobre mapear, consultar e desmapear).

- [ ] **Step 4: Teste de resistência**

Rode o benchmark do launcher 3 vezes seguidas. Esperado: nenhum `Hang:` ou "no new frame for 30 seconds" no `game.log`; FPS dentro de ±2% da linha de base.

- [ ] **Step 5: Commit**

```bash
git add src/runtime_memory.c
git commit -m "Memory calls: read the game's arguments before the lock, write results after it

A write into a GPU-tracked page while holding the region lock faults into the
GPU process relay. Ported from Supermedo/bloodborne_pc bac9cca (runtime part)."
```

### Task 2.3: áudio estéreo e prioridade do FMOD

**Files:**
- Modify: `src/runtime_audio.c`, `src/runtime_thread.c`

- [ ] **Step 1: Reproduzir o problema antes de corrigir**

Ligue o dump de áudio do Mac (a variável que `runtime_audio.c:150` usa para gerar `...portN.Nch...`) e jogue 1 minuto numa saída estéreo (alto-falantes do MacBook). Meça o pico dos canais do port de 8 canais. Se o áudio já sair com volume cheio, registre em FINDINGS e pule para o Step 4 (só a prioridade).

- [ ] **Step 2: Trazer o downmix**

```bash
git cherry-pick -n d41e3da
```
O commit refaz o downmix 7.1→2.0 para não perder o canal central e os surrounds. No Mac a saída é SDL3 sobre CoreAudio: mantenha a abertura de `SDL_AudioSpec` do Mac (linha 128) e traga só a função de downmix e o ponto onde ela é chamada.

- [ ] **Step 3: Comparar**

Repita o dump do Step 1. Esperado: pico do diálogo próximo de 0 dBFS em estéreo, sem clipping.

- [ ] **Step 4: Trazer a fila mais longa e a prioridade**

```bash
git cherry-pick -n 52d4c75
```
No PC, "threads acima do normal" usa `SetThreadPriority` do Windows (`0a03907`, que não é trazido). No Mac, dê às threads de mix do FMOD a classe `QOS_CLASS_USER_INTERACTIVE` com `pthread_set_qos_class_self_np` dentro de `runtime_thread.c`, no mesmo ponto em que o PC identifica essas threads pelo nome. Nunca use sinais.

- [ ] **Step 5: Testes, verificação e commit**

```bash
bash build_macos.sh --test 2>&1 | tail -3
```
Jogue 10 minutos com `BB_AUDIO_TRACE=1` e o Mac ocupado (um vídeo tocando ao lado). Esperado: nenhum underrun registrado (`runtime_audio_get_underruns` no resumo de saída).

```bash
git add src/runtime_audio.c src/runtime_thread.c docs/FINDINGS.md
git commit -m "Audio: full level on stereo output, longer SDL lead, FMOD mix threads first

Ported from Supermedo/bloodborne_pc d41e3da and 52d4c75 (QoS instead of Windows priority)."
```

### Task 2.4: DLC dumpada

**Files:**
- Modify: `src/runtime_content.c`, `scripts/content_profile.py` (se o PC mudou), `run.sh` (variável `BB_DLC_DIR`)
- Test: `tests/test_content.c`, `tests/test_content.py`

- [ ] **Step 1: Trazer código e testes**

```bash
git cherry-pick -n 53bdccb
git restore --staged --worktree -- README.md
bash build_macos.sh --test 2>&1 | grep -A5 content-test
```
Esperado: o `test_content.c` do PC (com os casos de add-on) passa. Se o `tests/test_content.c` do Mac entrar em conflito, mantenha os dois conjuntos de casos.

- [ ] **Step 2: Montar `addcont`**

O PC procura as expansões em `user/addcont/<title id>/` ou numa pasta escolhida. No `run.sh` do Mac, passe a pasta para o `bb-probe` do mesmo jeito que o PC (`--addcont` ou variável de ambiente, conforme o commit) com padrão `${BB_DLC_DIR:-$data/user/addcont}`.

- [ ] **Step 3: Conferir no jogo**

Com um dump do jogo base (não GOTY) e a pasta `SPEXPANSIONDLC03` em `out/macdata/user/addcont/CUSA00207/`, o log mostra o add-on reportado e o item que dá acesso à DLC aparece no jogo. Sem o dump base, registre "não verificado no jogo" no FINDINGS.

- [ ] **Step 4: Commit**

```bash
git add src/runtime_content.c tests/test_content.c tests/test_content.py run.sh scripts/content_profile.py
git commit -m "DLC: report dumped add-ons (The Old Hunters) to the game

Ported from Supermedo/bloodborne_pc 53bdccb."
```

---

## Fase 3: núcleo GPU compartilhado (estabilidade)

Estes arquivos (`texture_cache/`, `amdgpu/`, `shader_recompiler/`, `core/libraries/videoout/`) são compilados nos dois processos e servem os dois renderizadores. No Mac a GPU roda no host arm64: compile e teste os dois lados com `bash build_macos.sh --test`, que constrói `out/gpu/libbbgpu.dylib` e `out/gpu-arm64/libbbgpu.dylib`.

### Task 3.1: correções do texture cache

**Files:**
- Modify: `gpu/shadps4/video_core/texture_cache/texture_cache.{h,cpp}`, `gpu/shadps4/common/lru_cache.h`, `gpu/shadps4/common/slot_vector.h`
- Create: `gpu/shim/common/slot_vector_pages.cpp` (do `3a7cde8`) e a entrada dele em `gpu/CMakeLists.txt`

- [ ] **Step 1: Trazer na ordem do PC, um por vez, compilando a cada um**

```bash
for c in 5ad7b47 7e8bd6c 136a72d d259c2f e6324aa 3a7cde8 4009083; do
  git cherry-pick -n $c || { echo "resolve conflicts of $c, then: git add -u"; break; }
  bash build_macos.sh --gpu-only 2>&1 | tail -3
done
```
Se um commit não compilar, resolva antes de passar ao próximo. O `4009083` mexe em `bbport_toggles.h`: use um bit livre no enum do Mac em vez do número do PC.

- [ ] **Step 2: Atenção ao Metal**

O `7e8bd6c` e o `136a72d` decidem o que fazer com imagens que a GPU escreveu. No Mac, a detecção de "escrita pela GPU" vem do `renderer_metal` (`mtl_texture.mm`). Confira que a flag lida pelo texture cache (`ImageFlagBits::GpuModified` ou equivalente) é acionada pelo caminho Metal: procure onde o `vk_rasterizer.cpp` do Mac marca alvos de renderização e confirme que o ramo Metal passa por lá.

- [ ] **Step 3: Testes e verificação**

```bash
bash build_macos.sh --test 2>&1 | tail -5
```
No jogo: crie um personagem novo (o preview da criação de personagem usa imagens escritas pela GPU sobre memória velha: o `7e8bd6c` corrige isso no PC); jogue 30 minutos com `BB_FRAME_STATS=1` e confirme que a memória da GPU no overlay ⌘, não cresce sem parar.

- [ ] **Step 4: Commit**

```bash
git add -u gpu
git add gpu/shim/common/slot_vector_pages.cpp
git commit -m "Texture cache: eviction, GPU-written images, bounded views, stable slots

Ported from Supermedo/bloodborne_pc 5ad7b47, 7e8bd6c, 136a72d, d259c2f,
e6324aa, 3a7cde8, 4009083."
```

### Task 3.2: guardas de draw e de flip

**Files:**
- Modify: `gpu/shadps4/shader_recompiler/info.h`, `vk_pipeline_cache.cpp` (`2c4ddeb`)
- Modify: `gpu/shadps4/core/libraries/videoout/video_out.cpp` (`76f5b5f`)
- Modify: `gpu/shadps4/shader_recompiler/backend/spirv/spirv_emit_context.cpp`, `shader_recompiler/resource.h` (`9566a1d`)
- Modify: `gpu/shadps4/video_core/renderer_metal/vk_to_mtl.mm` (o equivalente do `5a09b8f` para Metal)

- [ ] **Step 1: Draw com tabela de vertex buffer nula**

```bash
git cherry-pick -n 2c4ddeb
bash build_macos.sh --gpu-only 2>&1 | tail -3
```
A verificação fica em `vk_pipeline_cache.cpp`. Confira que o caminho Metal chama essa mesma função antes de montar o draw (procure `GetGraphicsPipeline` ou o nome que o diff usa em `renderer_metal/`). Se o Metal tiver a própria seleção de pipeline, repita a checagem lá.

- [ ] **Step 2: IRQ de flip antes do label**

```bash
git cherry-pick -n 76f5b5f
```
No modo dividido, os labels de flip só são escritos pelo host (`video_out.cpp:395`, "design P3a"). Confira que o diff do PC não lê `port->buffer_labels` quando `BbSplit::Remote()`; se ler, use `BbSplit::Shared()->label_address` como o resto do arquivo.

- [ ] **Step 3: Offsets de buffer ≥ binding 40**

```bash
git cherry-pick -n 9566a1d
```
O commit muda o SPIR-V gerado. No Mac, o SPIR-V vira MSL e o cache de shaders tem uma versão de metadados (a 11 no 0.5.5): **suba essa versão em 1** para o cache antigo ser refeito, no mesmo arquivo onde o Mac a define (procure `meta version` em `gpu/shadps4/video_core/renderer_metal/mtl_pso_cache.mm` e em `vk_pipeline_serialization.cpp`).

- [ ] **Step 4: Formato de textura desconhecido**

O `5a09b8f` troca um formato desconhecido por outro do mesmo tamanho em vez de parar o jogo, em `liverpool_to_vk.cpp`. No Mac, a conversão final é `vk_to_mtl.mm`. Leia o diff (`git -C ../bloodborne_pc show 5a09b8f`) e aplique a mesma regra no ponto do `vk_to_mtl.mm` em que um `vk::Format` sem equivalente Metal hoje gera erro ou `MTLPixelFormatInvalid`.

- [ ] **Step 5: Testes e commit**

```bash
bash build_macos.sh --test 2>&1 | tail -5
git add -u gpu
git commit -m "GPU: skip draws with a null vertex buffer table, tolerate an early flip IRQ,
in-bounds buffer offsets for bindings 40+, same-size fallback for unknown formats

Ported from Supermedo/bloodborne_pc 2c4ddeb, 76f5b5f, 9566a1d, 5a09b8f (Metal)."
```

### Task 3.3: cache de shaders marcado com o build

**Files:**
- Modify: `gpu/CMakeLists.txt`, `gpu/shadps4/video_core/renderer_vulkan/vk_pipeline_serialization.cpp`, `gpu/shadps4/video_core/renderer_metal/mtl_pso_cache.mm`

- [ ] **Step 1: Trazer**

```bash
git cherry-pick -n 80b631e 2e887b8
```
O `CMakeLists.txt` do PC calcula uma impressão digital do build a partir dos fontes do recompilador. No Mac há dois builds (x86-64 e arm64) e só o host arm64 grava o cache: a impressão deve vir dos fontes, não da arquitetura, para os dois concordarem.

- [ ] **Step 2: Estender ao arquivo de pipelines Metal**

Grave a mesma impressão no cabeçalho do arquivo de pipelines Metal (`mtl_pso_cache.mm`) e descarte o arquivo quando ela não bater, como o PC faz no `vk_pipeline_serialization.cpp`.

- [ ] **Step 3: Verificar**

```bash
bash build_macos.sh --test 2>&1 | tail -3
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | grep -i 'cache' | head
```
Rode duas vezes: na segunda o cache é carregado. Mude um comentário em `shader_recompiler/` e recompile: na terceira o log diz que o cache de outro build foi refeito, sem o erro `serdes.h:109`.

- [ ] **Step 4: Commit**

```bash
git add -u gpu
git commit -m "Shader cache: the build that wrote it is in the cache; another build's cache is rebuilt

Also the Metal pipeline archive. Ported from Supermedo/bloodborne_pc 80b631e, 2e887b8."
```

### Task 3.4: o resto da correção de freeze nos workers de draw (avaliação)

**Files:**
- Modify (se aplicável): `gpu/shadps4/video_core/page_manager.cpp`

- [ ] **Step 1: Ver se o Mac tem o mesmo cenário**

```bash
git -C ../bloodborne_pc show bac9cca -- gpu/shadps4/video_core/page_manager.cpp
grep -n "IsGpuSideThread\|DrawPrep\|prep_worker\|recover" gpu/shadps4/video_core/page_manager.cpp gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.cpp | head
```
O freeze do PC exige um worker de preparação de draw lendo memória do jogo enquanto segura a lock do cache de shaders. Se o Mac não tem workers de preparação (`BB_PREP_WORKERS`) ativos no host, registre "não se aplica" no `MACOS_BACKLOG.md` e encerre a task.

- [ ] **Step 2: Se tiver, trazer e commitar**

```bash
git -C ../bloodborne_pc show bac9cca -- gpu/shadps4/video_core/page_manager.cpp | git apply -3
bash build_macos.sh --test 2>&1 | tail -3
git add gpu/shadps4/video_core/page_manager.cpp
git commit -m "Draw preparation: a fault on a GPU-written page returns to the recovery point

Ported from Supermedo/bloodborne_pc bac9cca (page_manager part)."
```

---

## Fase 4: desempenho e pacing

Toda task desta fase: benchmark antes e depois no mesmo Mac, mesma resolução, launcher sem nada aberto ao lado. Registre FPS médio, 1% low e GPU ms em `docs/FINDINGS.md`. Uma mudança que não ganhar pelo menos 2% (ou não melhorar o 1% low) fica atrás de uma variável de ambiente e desligada.

### Task 4.1: pular draws que não mudam nada

**Files:**
- Modify: `gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.{h,cpp}` (e o ponto equivalente no caminho Metal)

**Por que é seguro no Mac:** esses draws só alimentam contadores de oclusão, e o Mac responde a `ZpassDone` com um valor fixo (`pixel_counter | OcclusionCounterValidMask`, `liverpool.cpp:1335`), não com o resultado real da GPU.

- [ ] **Step 1: Trazer**

```bash
git cherry-pick -n 79c250c
```
(O `b7a706e` é o merge do mesmo PR; não precisa.)

- [ ] **Step 2: Cobrir o caminho Metal**

`SkipOutputlessDraw(pipeline)` é chamado antes de gravar o draw. Confira em `vk_rasterizer.cpp` do Mac onde o ramo Metal grava draws (`Draw`/`DrawIndirect` chamando `renderer_metal/mtl_draw.mm`) e ponha a mesma checagem lá, antes do `Prepare`. A checagem usa só `GraphicsPipeline` (estágios, buffers e imagens escritos) e os registradores: confirme que o pipeline Metal expõe a mesma informação (`DrawPipeline::buffers`, `writes_images` em `mtl_draw.h:87`).

- [ ] **Step 3: Medir**

```bash
BB_FRAME_STATS=1 ... # benchmark com BB_SKIP_EMPTY_DRAWS=0 e depois sem a variável
```
Esperado: menos encoders por quadro (`BB_ENCODER_STATS=1`) e GPU ms igual ou menor. Confira screenshots lado a lado: a imagem não pode mudar.

- [ ] **Step 4: Commit**

```bash
git add -u gpu docs/FINDINGS.md
git commit -m "GPU: skip draws that cannot change anything (BB_SKIP_EMPTY_DRAWS=0 keeps them)

Safe here: occlusion dumps answer fixed values. Ported from Supermedo/bloodborne_pc 79c250c."
```

### Task 4.2: jitter subpixel nas bordas da tela

**Files:**
- Modify: `gpu/shadps4/shader_recompiler/backend/spirv/emit_spirv_special.cpp`, `vk_rasterizer.cpp`, a versão de metadados do cache

- [ ] **Step 1: Trazer e subir a versão do cache**

```bash
git cherry-pick -n be2b0ec
```
Suba a versão de metadados do cache de shaders (como na Task 3.2, Step 3).

- [ ] **Step 2: Verificar**

Com MetalFX Quality em 1440p, compare as bordas da tela (a coluna e a linha de pixels nas bordas). Antes há uma faixa sem cobertura que pisca; depois, não. Confira também que o "MetalFX distant shimmer" do backlog do Mac não piorou.

- [ ] **Step 3: Commit**

```bash
git add -u gpu docs/FINDINGS.md
git commit -m "Upscalers: subpixel jitter covers the screen edges

Ported from Supermedo/bloodborne_pc be2b0ec."
```

### Task 4.3: pacing de apresentação nos modos 30/60/90

**Files:**
- Create: `gpu/shim/bbport_present_pacing.h` (do PC), `tests/test_present_pacing.cpp` (do PC)
- Modify: `gpu/shadps4/core/libraries/videoout/driver.cpp`, `gpu/shadps4/video_core/renderer_metal/mtl_present.mm`, `build_macos.sh` (`--test`)

**Interfaces:**
- Produces: o que o `bbport_present_pacing.h` do PC declara (leia o arquivo; ele não depende de Vulkan)

- [ ] **Step 1: Trazer o cabeçalho e o teste, e ver o teste passar sozinho**

```bash
git -C ../bloodborne_pc show 00092ba:gpu/shim/bbport_present_pacing.h > gpu/shim/bbport_present_pacing.h
git -C ../bloodborne_pc show 00092ba:tests/test_present_pacing.cpp > tests/test_present_pacing.cpp
/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Igpu/shim tests/test_present_pacing.cpp -o out/present-pacing-test && out/present-pacing-test
```
Esperado: passa (é lógica pura). Acrescente essas duas linhas ao bloco `--test` do `build_macos.sh`, perto do `settings-keep-test`.

- [ ] **Step 2: Comparar com o limitador do Mac**

Leia `driver.cpp:1159-1200` do Mac ("slots advance by one period (no drift)") e os commits do PC `dd1686d` e `d646b1d`. Se o Mac já garante "nunca dois flips mais perto que o período", traga só a parte do `00092ba` que mexe em `driver.cpp`. Se não garante, traga os três.

- [ ] **Step 3: Integrar com o presenter Metal**

O PC usa `vk_low_latency.cpp` para segurar o início do quadro até o momento planejado. No Mac, o equivalente é o ponto em que o `mtl_present.mm` obtém o próximo drawable e apresenta (`presentDrawable:afterMinimumDuration:` já é usado pelo "frame pacing" opcional do Mac). Use as funções de `bbport_present_pacing.h` para escolher esse momento quando `fps_cap` for 30, 60 ou 90. Mantenha o comportamento atual quando o "Frame pacing" do menu estiver desligado.

- [ ] **Step 4: Medir**

Benchmark (percurso a 60 FPS): compare o desvio padrão dos tempos de quadro e os "late frames" do CSV por quadro. Esperado: desvio menor e latência de entrada igual ou menor. Registre em FINDINGS.

- [ ] **Step 5: Commit**

```bash
git add gpu/shim/bbport_present_pacing.h tests/test_present_pacing.cpp build_macos.sh gpu docs/FINDINGS.md
git commit -m "Frame times: even present pacing in the 30/60/90 FPS modes

Ported from Supermedo/bloodborne_pc 00092ba (pacing logic and test), adapted to the Metal presenter."
```

### Task 4.4: guarda de dispatch indireto

**Files:**
- Create: `gpu/shadps4/video_core/host_shaders/indirect_dispatch_guard.comp` (do PC)
- Modify: o caminho de dispatch indireto do Metal (`renderer_metal/mtl_draw.mm` ou onde `dispatchThreadgroupsWithIndirectBuffer` é chamado)

**Por que:** um dispatch indireto com contagem de grupos absurda trava a GPU. No Mac, isso aparece como "the GPU stopped making progress" (#106/#107).

- [ ] **Step 1: Entender o guarda do PC**

```bash
git -C ../bloodborne_pc show 7d6d64e -- '*indirect_dispatch_guard.comp' '*vk_indirect_guard.h' | head -150
```

- [ ] **Step 2: Implementar no Metal**

Antes de cada dispatch indireto, rode um kernel de 1 thread que lê os três contadores de grupo, zera o dispatch se algum passar do limite que o PC usa, e escreve num buffer intermediário. O dispatch real lê esse buffer. O kernel pode ser um `mtl_host_kernel` (o Mac já tem essa infraestrutura em `mtl_host_kernel.mm`) escrito em MSL, com a mesma regra do `.comp`.

- [ ] **Step 3: Testar**

Crie `tests/test_indirect_guard.mm` no estilo de `tests/test_mtl_host_kernel.mm`: um buffer com `(1, 1, 1)` passa intacto; `(0xFFFFFFFF, 1, 1)` vira `(0, 0, 0)`. Acrescente-o ao `--test`.

```bash
bash build_macos.sh --test 2>&1 | tail -3
```

- [ ] **Step 4: Commit**

```bash
git add gpu tests/test_indirect_guard.mm build_macos.sh
git commit -m "GPU: indirect dispatches with nonsense group counts are skipped (Metal)

Rule from Supermedo/bloodborne_pc 7d6d64e."
```

### Task 4.5: SSR com taxa de rasterização variável em 4K (spike)

**Files:**
- Create: `docs/SSR_RASTERIZATION_RATE.md` (resultado do spike)
- Modify (só se o spike aprovar): `gpu/shadps4/video_core/renderer_metal/mtl_render_pipeline.mm`, `mtl_encoder.mm`

- [ ] **Step 1: Identificar o passe de SSR no Mac**

O PC identifica o passe de reflexo pelo hash do pixel shader (`git -C ../bloodborne_pc show 6085365 -- '*vk_graphics_pipeline.cpp'`). Use o mesmo hash. Com `BB_PASS_STATS=1` em 4K nativo, meça o tempo de GPU desse passe com SSR ligado e desligado (`effect_ssr` no `bbport.ini`).

- [ ] **Step 2: Decidir**

Se o passe custar menos de 1 ms em 4K num M4 Max, registre o número e encerre a task (não vale a complexidade). Se custar mais, siga.

- [ ] **Step 3: Protótipo**

Crie um `MTLRasterizationRateMap` 2×2 (≥ 6 MP) ou 2×1 (≥ 3 MP) só para o render pass do SSR, ligado por `BB_SSR_SHADING_RATE` com os mesmos valores do PC (`2x2`, `2x1`, `1x2`, `1x1`). Atenção: com rate map, o alvo é menor e precisa de um passe de reescala (`MTLRasterizationRateMap` tem `copyParameterDataToBuffer` para o shader de leitura). Meça de novo e compare screenshots.

- [ ] **Step 4: Registrar e commitar**

Escreva os números em `docs/SSR_RASTERIZATION_RATE.md` e em FINDINGS. Commite o protótipo só se ganhar ≥ 5% de FPS em 4K sem diferença visível; caso contrário, commite apenas o documento.

---

## Fase 5: controles

### Task 5.1: câmera de mouse direta (1:1)

**Files:**
- Create: `gpu/shim/bloodborne_cam.{h,cpp}` (do PC)
- Modify: `gpu/shim/bbport_mouse.{h,cpp}`, `gpu/bbgpu.h`, `gpu/shim/bbgpu.cpp`, `src/runtime_pad.c`, `src/runtime_bindings.c`, `launcher/Model/Bindings.swift`, `launcher/App/ControlsView.swift`
- Test: `tests/test_pad.c`

O PC escreve o movimento do mouse direto na atualização da câmera do jogo (`d3a7584`), lendo a memória do jogo. No Mac, o jogo roda no `bb-probe` e o mouse chega pelo bloco compartilhado do host (`runtime_pad_set_shared`). Por isso o código do `bloodborne_cam.cpp` tem que rodar **no `bb-probe`**, não no host.

- [ ] **Step 1: Ler o desenho do PC**

```bash
git -C ../bloodborne_pc show edd20a5 d3a7584 ee2bec4 --stat
git -C ../bloodborne_pc show d3a7584:gpu/shim/bloodborne_cam.cpp | sed -n 1,80p
```
Anote os endereços do 1.09 que ele usa e o ponto do hook de câmera. Confira contra `runtime_hooks.c` e `runtime_patch_conflict` que esse ponto não é um hook do Mac.

- [ ] **Step 2: Teste que falha**

Em `tests/test_pad.c`, um caso: com `mouse_camera=direct`, um delta de mouse de `(+100, 0)` lido do bloco compartilhado vira uma rotação de câmera proporcional à sensibilidade e não passa mais pelo stick direito (o valor do stick fica em repouso). Use as funções que o `bloodborne_cam.h` exporta para isolar o cálculo do acesso à memória do jogo.

- [ ] **Step 3: Implementar**

Mova `bloodborne_cam.cpp` para ser compilado no lado x86-64 (o `bb-probe` já linka `libbbgpu.dylib` x86-64; confira em `build_macos.sh`). Ligue-o ao `runtime_pad.c` quando `mouse_camera=direct`, lendo o delta acumulado do bloco compartilhado a cada atualização de câmera. Acrescente `direct` às opções de "Mouse camera" no `ControlsView.swift`.

- [ ] **Step 4: Testes, verificação e commit**

```bash
bash build_macos.sh --test 2>&1 | tail -3
bash scripts/macos/build_launcher.sh --test
```
No jogo: movimento do mouse vira a câmera sem aceleração nem suavização, e parar o mouse para a câmera na hora.

```bash
git add gpu src launcher tests
git commit -m "Mouse camera: direct 1:1 mode (mouse_camera=direct)

Ported from Supermedo/bloodborne_pc edd20a5, d3a7584, ee2bec4; runs in the game process."
```

### Task 5.2: lock-on pelo mouse e movimento pelo teclado

**Files:**
- Modify: `src/runtime_pad.c`, `src/runtime_bindings.c`
- Test: `tests/test_pad.c`

- [ ] **Step 1: Trazer os testes do PC primeiro**

```bash
for c in dbf61f8 a147eb8 576514c 4b930b1; do git -C ../bloodborne_pc show $c -- tests/test_pad.c; done > /tmp/pc-pad-tests.diff
```
Copie os casos de teste do PC para o `tests/test_pad.c` do Mac (troque chamadas a `input_config_*` pelas funções de `runtime_bindings.c`). Rode: os novos casos falham.

- [ ] **Step 2: Implementar em `runtime_pad.c`**

- `a147eb8`: teclas opostas, a última vence; atraso opcional na soltura.
- `576514c`: o stick esquerdo do teclado fica num círculo (diagonal com módulo 1, não 1,41) e as viradas são suaves.
- `4b930b1`: correr continua ao mudar de direção.
- `dbf61f8`: com o lock-on ativo, um movimento horizontal do mouse acima de um limite troca o alvo (pulso no stick direito).

O Mac não tem `input.ini`: as opções novas viram chaves `bind_`/`mouse_` no `bbport.ini`, lidas em `runtime_bindings.c`.

- [ ] **Step 3: Testes e commit**

```bash
bash build_macos.sh --test 2>&1 | tail -3
git add src tests/test_pad.c
git commit -m "Keyboard and mouse: last-wins opposite keys, round stick gate, sprint kept through turns,
mouse switches the lock-on target

Ported from Supermedo/bloodborne_pc a147eb8, 576514c, 4b930b1, dbf61f8."
```

### Task 5.3: ícones de botão conforme o dispositivo

**Files:**
- Create: `gpu/shim/bbport_prompts.{h,cpp}`, `gpu/shim/bbport_prompt_icons.{h,cpp}` (do PC)
- Modify: `gpu/CMakeLists.txt` (lados x86-64 e arm64), `gpu/shim/bbgpu.cpp`, `host/host_runtime.c` (se o desenho de texturas for no host)

- [ ] **Step 1: Ler o desenho do PC** (`git -C ../bloodborne_pc show 615841c c804508 efdb099 b076d3c --stat`) e decidir em qual processo trocar as texturas de ícone: a textura do jogo é lida pelo host, então a troca precisa ser no host, a partir do "último dispositivo usado", que o `bb-probe` publica no bloco compartilhado.
- [ ] **Step 2:** Acrescentar ao bloco compartilhado (`host/bbgpu_shared.h`) um campo `last_input_device` e **subir a versão do bloco** (o CLAUDE.md lembra que PRs concorrentes já brigaram por esse número).
- [ ] **Step 3:** Trazer os arquivos, compilar dos dois lados, testar com teclado, um controle de Xbox e um DualSense. Esperado: os ícones do HUD e dos menus trocam em menos de um segundo depois que outro dispositivo é usado.
- [ ] **Step 4: Commit** com `Ported from Supermedo/bloodborne_pc 615841c, c804508, efdb099, b076d3c`.

### Task 5.4: campo de visão (FOV)

**Files:**
- Create: `scripts/fov.py` (do PC)
- Modify: `scripts/mods.py` (opção `--layer`), `run.sh`, `launcher/Model/GameSettings.swift`, `launcher/App/LauncherView.swift`
- Test: `tests/test_fov.py` (do PC), `tests/test_mods.py`

- [ ] **Step 1:** Copiar `tests/test_fov.py` do PC e rodar (falha: não há `fov.py`).
- [ ] **Step 2:** Copiar `scripts/fov.py`. Trazer só o `--layer` do `mods.py` do PC (`../bloodborne_pc/scripts/mods.py:356-370`): camadas da porta ficam abaixo dos mods do jogador, para um mod que troque `gameparam.parambnd.dcx` vencer.
- [ ] **Step 3:** No `run.sh`, quando `fov` no `bbport.ini` for diferente de 43, rodar `fov.py` para gerar a camada em `$out/layers/fov` e passá-la com `--layer` ao `mods.py`.
- [ ] **Step 4:** Slider "Field of view" (30–90, padrão 43) no launcher, gravando `fov=`.
- [ ] **Step 5:** `PYTHONPATH=tests python3 -m unittest test_fov test_mods -v` e `bash scripts/macos/build_launcher.sh --test`; no jogo, `fov=60` abre visivelmente a câmera. Commit com `Ported from Supermedo/bloodborne_pc b75e811 (fov.py)`.

---

## Ordem, dependências e paralelismo

1. Fase 0 primeiro (linha de base).
2. Fase 1 em ordem (1.2 → 1.3 → 1.4 → 1.5 dependem da caverna e do tempo estável do cloth). A 1.1 é independente.
3. Fases 2 e 3 são independentes entre si e da Fase 1 (arquivos diferentes): podem andar em paralelo, em worktrees separadas.
4. A Fase 4 depende da 3 (mesmos arquivos de GPU e versão do cache de shaders).
5. A Fase 5 é independente; a 5.3 mexe na versão do bloco compartilhado: faça uma de cada vez.

Ao fim de cada fase: `bash build_macos.sh --test`, `bash scripts/macos/build_launcher.sh --test`, o benchmark completo, e uma sessão de 30 minutos no save de teste sem `Crash:`.

## Backlog (fora deste plano; decisão do dono)

- Online pelo SuperMedo Server / shadNet (`gpu/bbnet`, `3287274`, `75a431e`, `e2aba56`) frente à linha `release-0.7` do Mac.
- Co-op seamless BBSC (`45f7ca9`, `packaging/bbsc`), GPL-2.0, com binário próprio.
- Rebirth na Boneca (`rebirth.py`, `src/runtime_rebirth.c`): muda o save; precisa de backups antes.
- Launcher: importação de saves do shadPS4 e de outros ports (`bbport_saves.py`), página de ajuda com checagens da instalação (`bbport_help.py`), backup ao sair do jogo (`85667a1`), gráfico de tempo de quadro no overlay (`d3650c1`…`cd702b6`), conquistas.
- Texto e voz em idiomas separados; layout japonês (Circle confirma, `Circle Confirm` no XML do PC) como opção de Cheats & Tweaks.
