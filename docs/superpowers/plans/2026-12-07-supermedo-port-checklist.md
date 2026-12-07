# Supermedo port: checklist de verificação no jogo

Checagens que dependem de rodar o jogo, coletadas por tarefa para o usuário executar.

## Task 0.1 (linha de base, antes de testar qualquer outra coisa)

Rode o benchmark **num build de antes do port** (`git checkout 2289808` numa worktree, ou antes de
puxar estes commits) e de novo no fim de cada fase, com os mesmos ajustes:

```bash
open -n --env BB_DATA_DIR=$PWD/out/macdata --env BB_LAUNCH_CONF=$PWD/out/macdata/launch.conf Bloodborne.app
```

Clique em **Benchmark…** e copie o `report.md` de `~/Library/Logs/Bloodborne/Benchmarks/<data>/` para a
seção `## 2026-12 Supermedo port: baseline` de `docs/FINDINGS.md`. Este Mac tem 16 GB: anote também a
memória usada (Monitor de Atividade, coluna Memória do `bbgpu-host` e do `bb-probe`) no fim do percurso.

## Task 1.1

As cinco correções do XML (Larger Frame Heaps, More Render Commands, NPC Talk Crash Fix,
Laurence Cutscene Hang Fix, Black Clear Colour) agora são aplicadas em todo lançamento.

Rodar (scratch data, nunca os saves reais de `~/Library/Application Support/Bloodborne`):

```bash
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | tee out/fixes.log
```

Conferir:

- [ ] A linha `Patches: FPS preset ...` lista os cinco nomes.
- [ ] A tela antes do título fica preta, não cinza (Black Clear Colour).
- [ ] Carregar um save de teste e andar 5 minutos sem `Crash:` no log.
- [ ] Procurar `Frame pool: new peak` no log: o limite agora é de 1024 KiB, não 256.
- [ ] Rodar uma vez acima de 1080p (`output_res=1440p`) e conferir no log que o heap GFX e o arena da GPU não falham
      (Larger Frame Heaps e "Increased Graphics Heap Sizes" mexem na mesma tabela de tamanhos do heap GFX, em bytes
      diferentes). Se falharem, aplicar o Larger Frame Heaps só quando o heap maior estiver desligado e registrar
      em `docs/MACOS_BACKLOG.md`.
- [ ] `BB_FIXES=0` no lançamento: a linha `Patches:` não lista mais as cinco correções.

## Task 1.3

Tempo estável do cloth ("Steady cloth time") e "Cloth as on PS4" ("Steady cloth") são aplicados em todo
lançamento, a menos que desligados. O frame rate sem limite precisa ser conferido no jogo.

Configurar `out/macdata/bbport.ini` com `fps_cap=120` e `game_timing=variable`. Rodar (scratch data, nunca os saves
reais de `~/Library/Application Support/Bloodborne`):

```bash
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | tee out/cloth.log
```

Conferir:

- [ ] A linha `Patches: FPS preset ...` lista `Steady cloth time` e `Steady cloth`, e não há linha `skipped` nem
      de conflito de patch.
- [ ] Ficar 2 minutos parado no Hunter's Dream olhando a capa do personagem: a capa cai como a 30 FPS e não dá
      "chutes" nos engasgos.
- [ ] Repetir com `BB_CLOTH_TIME=0 BB_STEADY_CLOTH=0` no lançamento e comparar: sem os patches a capa deve
      balançar de forma diferente (mais rápida/nervosa) e chutar nos engasgos.
- [ ] `BB_STEADY_CLOTH=0` (ou `steady_cloth=0` no bbport.ini) tira só `Steady cloth`; `BB_CODE_PATCHES=0` tira os dois.
- [ ] Registrar o resultado (e a comparação) em `docs/FINDINGS.md`.
