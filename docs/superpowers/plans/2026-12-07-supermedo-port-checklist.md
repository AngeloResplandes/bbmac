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

Tempo estável do cloth ("Steady cloth time") é aplicado em todo lançamento. "Cloth as on PS4" ("Steady cloth") é
opcional e desligado por padrão (`steady_cloth=1` no bbport.ini ou `BB_STEADY_CLOTH=1`): com ele o jogo crashou
depois de ~10 minutos em uncap num MacBook Pro de 120 Hz (FINDINGS 2026-12-07). Os itens abaixo que citam
`Steady cloth` valem só com ele ligado.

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
- [ ] Sem `steady_cloth=1`, a linha `Patches:` não lista `Steady cloth`; `BB_STEADY_CLOTH=1` o põe de volta e
      `BB_CODE_PATCHES=0` tira os dois.
- [ ] Com `BB_FPS=uncap` e `BB_STEADY_CLOTH=1`, jogar 15 minutos: se crashar de novo em `guest offset 0x2087418`,
      anotar no FINDINGS (confirma o crash do Steady cloth).
- [ ] Registrar o resultado (e a comparação) em `docs/FINDINGS.md`.

## Task 1.4

Três patches de código novos, aplicados em todo lançamento a menos que desligados: "Plant sway time"
(`BB_FOLIAGE_TIME=0` desliga), "Jumps as at 30 FPS" (`BB_AIR_DRAG=0`) e "Effects in 1/60 s steps"
(`BB_EFFECT_TIME=0`; só com `Uncap FPS++` ou `90 FPS++`). Eles precisam ser conferidos no jogo.

Configurar `out/macdata/bbport.ini` com `fps_cap=120` e `game_timing=variable` (frame rate sem limite). Rodar
(scratch data, nunca os saves reais de `~/Library/Application Support/Bloodborne`):

```bash
BB_DATA_DIR=$PWD/out/macdata BB_GAME_DIR=$GAME bash run.sh 2>&1 | tee out/foliage-air-effects.log
```

Conferir:

- [ ] A linha `Patches: FPS preset ...` lista `Plant sway time` e `Jumps as at 30 FPS` (e `Effects in 1/60 s steps`
      com `Uncap FPS++`/`90 FPS++`), sem linha `skipped` nem de conflito de patch.
- [ ] Pulo: com `fps_cap=120` e sem limite, pular do parapeito atrás da primeira lanterna de Central Yharnam. O
      alcance deve ficar parecido com o de 30 FPS (o docstring do `air_drag.py` registra 5,9 m a 30 FPS contra
      3,1 m sem o patch a 120). Comparar com `BB_AIR_DRAG=0`: o pulo deve ficar bem mais curto.
- [ ] Ebrietas (se houver um save nela): `BB_FRAME_STATS=1` sem limite; o número de draws no pico deve ficar
      perto do de 60 FPS++, não 5 a 6 vezes maior. Comparar com `BB_EFFECT_TIME=0`: sem o patch os draws sobem.
- [ ] Plantas no Hunter's Dream: balançam no mesmo ritmo a 60 e a 120 FPS. Comparar com `BB_FOLIAGE_TIME=0`: sem o
      patch o balanço acompanha o frame rate.
- [ ] `fps=60` (`60 FPS++`) não lista `Effects in 1/60 s steps`.
- [ ] Registrar os resultados (e as comparações) em `docs/FINDINGS.md`.

## Task 1.5

Guarda de crash "Crash guards" (`BB_CRASH_GUARDS=0` desliga). Ela só age quando chega um evento online sem os
dados dele; numa sessão normal não há nada para ver, então não existe passo no jogo.

- [ ] Em qualquer lançamento, a linha `Patches:` do log lista `Crash guards`, sem linha `skipped` nem de conflito.

## Task 1.6

Chave `steady_cloth` no launcher e no overlay do jogo. Use o diretório de dados de teste
(`BB_DATA_DIR=$PWD/out/macdata`), nunca `~/Library/Application Support/Bloodborne`.

- [ ] Abrir o launcher: a chave `Steady cloth (as on PS4, experimental)` aparece em Advanced → Performance,
      desligada por padrão.
- [ ] Com a chave desligada, a linha `Patches:` do log não lista `Steady cloth`, mas continua listando
      `Steady cloth time`. Ligando a chave, o `bbport.ini` passa a ter `steady_cloth=1` e o log lista `Steady cloth`.
- [ ] Abrir o overlay do jogo (⌘,), mudar qualquer opção e fechar: `steady_cloth=0` continua no `bbport.ini`.

## Fase 2

## Task 2.1

Save atômico: um save (`/savedataN`) aberto para escrita vai para uma cópia temporária (`<arquivo>.<pid>.<n>.bbtmp`) que
substitui o arquivo num único `rename` ao fechar. Use o diretório de dados de teste
(`BB_DATA_DIR=$PWD/out/macdata`), nunca `~/Library/Application Support/Bloodborne`.

- [ ] Iniciar com `BB_SAVE_TRACE=1`, entrar no jogo com o save de teste, acender uma lanterna (o jogo salva) e sair
      por Exit Game. O log tem, para cada `userdata`, uma linha `Save trace: open(... ) ... copy ...` e uma
      `Save trace: close(fd N, /savedataN/...) commit -> 0` (o `rename`).
- [ ] Depois de sair, nenhum arquivo `*.bbtmp` sobra na pasta de saves (`out/macdata/user/savedata`, ou `BB_SAVE_DIR`).
- [ ] Matar o jogo durante um save: acender uma lanterna e, na hora de salvar, `kill -9` no `bb-probe`. Na próxima
      inicialização o log mostra `Runtime: removed ... (a save interrupted earlier ...)` se havia cópia, o save
      carrega normalmente e nenhum `*.bbtmp` sobra.

## Task 2.2

Chamadas de memória (`sceKernelAllocateDirectMemory`, `MapDirectMemory`, `MapFlexibleMemory`, `ReserveVirtualRange`,
`BatchMap`/`BatchMap2`, `VirtualQuery`, `QueryMemoryProtection`, `GetDirectMemoryType`) leem os argumentos do jogo antes
da rwlock de regiões e escrevem os resultados depois de soltá-la. Use o diretório de dados de teste
(`BB_DATA_DIR=$PWD/out/macdata`), nunca `~/Library/Application Support/Bloodborne`.

- [ ] Teste de resistência: rodar o benchmark do launcher 3 vezes seguidas. Nenhum `Hang:` e nenhum
      "no new frame for 30 seconds" no `game.log` de cada sessão.
- [ ] O FPS médio de cada uma das 3 execuções fica dentro de ±2% da linha de base da Task 0.1.

## Task 2.3

O áudio de 8 canais agora é rebaixado pelo próprio AudioOut para o número de canais do dispositivo (frentes em ganho
unitário; o SDL as multiplicava por ~0,21, uns 13 dB a menos) e as threads do FMOD (nome começando com `FMOD`,
prioridade PS4 1 a 320) ganham `QOS_CLASS_USER_INTERACTIVE`. A fila do SDL continua no padrão do Mac (2 buffers do jogo); uma fila mais
longa é opcional com `BB_AUDIO_LEAD_MS=<ms>` (por exemplo 80). `BB_THREAD_QOS=0` desliga o QoS. Use o diretório de
dados de teste (`BB_DATA_DIR=$PWD/out/macdata`), nunca `~/Library/Application Support/Bloodborne`.

Com `BB_AUDIO_STATS=1`, cada linha `Audio stats port N` (a cada 5 s) traz `underruns` (acumulado), `clipped`
(amostras em +-1 depois do clamp, por janela de 5 s), `starved` (por janela), `max gap` e `peak`.

- [ ] Saída estéreo (alto-falantes do MacBook), com `BB_AUDIO_STATS=1`: o pico do diálogo fica perto de 0 dBFS
      (`peak` próximo de 1.0), sem clipping audível. Compare o `clipped` em cenas altas: se subir muito, teste
      `BB_AUDIO_GAIN=0.5`. O log tem `Runtime: audio device 2 ch, period ... gain 1.00` e
      `audio port N opened (... 8 ch -> 2 ch ...)`.
- [ ] A/B de latência e underruns: 10 minutos com um vídeo tocando ao lado do jogo e `BB_AUDIO_STATS=1`, quatro
      rodadas: (a) padrão; (b) `BB_AUDIO_LEAD_MS=80`; (c) padrão com `BB_THREAD_QOS=0`; (d) `BB_AUDIO_LEAD_MS=80`
      com `BB_THREAD_QOS=0`. Em cada uma anote o último `underruns`, o maior `max gap` e a soma de `starved` no
      docs/FINDINGS.md (seção "Supermedo port: stereo level"). Só mude o padrão da fila se o padrão (a) tiver
      underruns; senão a fila longa continua opcional.
- [ ] Conferir no `game.log` as linhas `is host thread ... prio N`: as threads do FMOD (mixer, stream, file) e os
      workers `EzWorkPool_Type*` aparecem com prio <= 320 (256), mas só as de nome `FMOD...` ganham o QoS; os
      workers ficam no QoS padrão. No Monitor de Atividade (ou `ps -M`), os workers não devem subir de prioridade.
- [ ] Comparar com `BB_AUDIO_GAIN` sem definir (ganho 1.00) e com `BB_AUDIO_GAIN=0.5`: o segundo fica 6 dB mais baixo,
      e o primeiro soa tão alto quanto outros apps do Mac no mesmo volume do sistema (ouça o diálogo perto de
      0 dBFS em estéreo e compare o `clipped`).
- [ ] Com saída de 8 canais (ou 5.1) o caminho antigo continua igual: `audio port N opened (... 8 ch -> 8 ch ...)`
      (nível padrão inalterado, fator 0,60; o clamp agora é duro em vez do soft clip antigo).

## Task 2.4

`sceAppContentGetAddcontInfoList` agora informa como instaladas as pastas de add-on em `BB_DLC_DIR` (uma pasta por
add-on, com o nome do rótulo, p. ex. `SPEXPANSIONDLC03`) e em `<data>/user/addcont/<title id>/`. Cada rótulo conta uma vez.

- [ ] Com um dump do jogo base (não GOTY) e a pasta `SPEXPANSIONDLC03` em `<data>/user/addcont/<title id>/`, o log
      mostra `Runtime: AppContent add-ons reported installed: 1` e o item que dá acesso à DLC (The Old Hunters)
      aparece no jogo.
- [ ] Com um dump GOTY (como o CUSA03173), confira que nada muda e que nenhum erro de add-on aparece no log
      (sem a pasta `addcont`, a contagem continua 0).

## Fase 3

## Task 3.1

Sete correções do texture cache vindas do PC (`5ad7b47` a `4009083`): imagens escritas pela GPU deixam de ser
cobertas por memória velha do jogo, imagens que nunca mudam de endereço (SlotVector estável), views limitadas à
imagem, hash só de memória mapeada, e o coletor só conta as marcas de pressão/crítica quando evictar texturas
consegue aliviá-las (`BbToggle::GcRelievable`, bit 56 no `BB_TOGGLE_FILE`; opt-in até ser medido num Mac de 16 GB:
por padrão toda marca conta, como antes). Use o diretório
de dados de teste (`BB_DATA_DIR=$PWD/out/macdata`), nunca `~/Library/Application Support/Bloodborne`.

- [ ] Criar um personagem novo: o preview da criação de personagem aparece certo e continua certo depois do
      primeiro quadro (no PC ele ficava preto após um quadro: textura 1x1 de exposição escrita pela GPU e
      sobrescrita pela memória velha). Girar e dar zoom no personagem: nenhum halo escuro (ghosting) em volta
      dele, nem crescendo com o zoom.
- [ ] Jogar 30 minutos com `BB_FRAME_STATS=1`, passando por várias áreas (Sonho do Caçador, Yharnam Central,
      uma lanterna para outra área). No overlay (⌘,) a memória da GPU sobe ao entrar em áreas novas e depois se
      estabiliza; não cresce sem parar. No `game.log`, as linhas `GPU memory: ... MiB allocated ... collector
      usage ... MiB, trigger ... MiB, N images freed` mostram o mesmo: o `collector usage` oscila, não sobe a
      sessão inteira.
- [ ] Linhas novas no `game.log` (do `4009083` e do `5ad7b47`):
      - uma vez no início: `Texture budget: <budget> MiB, resident buffers charged as ... ; marks A / B / C MiB
        (collect / pressure / critical)`. Anote os três números (num Mac de 16 GB devem ficar bem abaixo do
        budget).
      - evicções pela regra de ociosidade (no máximo a cada 5 s): `Texture cache: X of Y MiB: N idle images
        evicted since the last report (textures T MiB)`. Esperado: aparecem ao sair de uma área (texturas sem
        uso há `BB_GC_IDLE_SECONDS`, 20 s), em rajadas, e somem quando você fica parado numa área. Centenas por
        minuto o tempo todo é o sintoma que o PC corrigiu: anote e compare com a regra antiga: escreva
        `72057594037927936` (bit 56, `GcRelievable`) no arquivo de `BB_TOGGLE_FILE` (ver abaixo: é isso que liga
        a regra nova).
      - sob pressão: `Texture cache: memory pressure, X of Y MiB (critical Z): N images evicted, M written back
        since the last report; K old GPU-written tiled images kept (S MiB)`. Esperado: raro num Mac de 16 GB;
        se aparecer, X deve cair para baixo de Y em poucos relatórios e o `kept` não deve crescer sem parar.
      - `Texture cache: view mips ... clamped to image ...` (no máximo 8 vezes): só informativo; antes era uma
        view fora da imagem. Se aparecer, anote o endereço e a área.
- [ ] Benchmark A/B contra a linha de base da Task 0.1 (mesmos ajustes): o FPS médio fica dentro de ±2% e o
      1% low não piora. Anote no docs/FINDINGS.md (seção "Supermedo port: texture cache") o FPS, o 1% low e
      a memória do `bbgpu-host` no fim do percurso, junto com o número de linhas `idle images evicted` da sessão.
- [ ] (a) Cena do `b0d4557` (FINDINGS 2026-10-18: textura R32F tiled em `0x7069fd0000`, escrita pelo compute shader
      `0x3d5ebf4e`): rode com `BB_LOG_UPLOAD_MB=5 BB_FRAME_STATS=1`. A linha `Image refresh 0x7069fd0000 ...`
      deve terminar com `hash off` para essa imagem. Compare a mediana de `t_refresh` nos quadros lentos com
      0,2 ms (o valor depois do `b0d4557`). Anote no FINDINGS ("Texture cache (Task 3.1)").
- [ ] (b) Como este Mac tem 16 GB: rode 4K MetalFX por 20 minutos duas vezes, uma com os toggles padrão e outra
      com o bit 56 ligado. Observe se o `collector usage` (linhas `GPU memory: ...`) passa da marca crítica e não
      volta a descer. Anote as duas rodadas no FINDINGS. Como ligar o bit 56: o `BB_TOGGLE_FILE` é um arquivo com
      um único número decimal (lido com `%llu` a cada 250 ms, vale com o jogo rodando). O bit 56 vale
      `72057594037927936`; some esse valor ao que já estiver no arquivo (sem outros bits, o arquivo contém só
      esse número): `echo 72057594037927936 > out/toggles`. Para voltar ao padrão, `echo 0 > out/toggles`.
- [ ] (c) Benchmark A/B contra a linha de base (o item "Benchmark A/B" acima; mantenha-o): rode também com o
      bit 56 ligado e anote a diferença.

## Task 3.2

Portados: `2c4ddeb` (draw com tabela de vertex buffer nula), `76f5b5f` (IRQ de flip antes do label) e `5a09b8f`
(formato desconhecido, com o equivalente em `vk_to_mtl.mm`). O `9566a1d` (offsets de buffer do binding 40 em
diante) não se aplica a este Mac: aqui `NUM_BUFFERS` é 40, não 56, então o SPIR-V não mudou e o cache de
shaders não foi invalidado (versão de metadados continua 11). Por isso não há reconstrução de shaders no
primeiro início depois desta atualização.

- [ ] Jogue 10 minutos em Yharnam central e na cena depois de Rom (cutscene que travava no PC): nenhuma linha
      `Crash:` ou `STOP:` no `game.log`. Se aparecer `GPU: draw skipped: its vertex buffer table pointer is
      null` (no máximo 5 vezes por sessão), anote a cena e se algum objeto sumiu naquele quadro.
- [ ] Luta contra Ebrietas ou a Floresta Proibida (#74, FINDINGS 2026-10-27): ali a tabela de vertex buffer vem
      nula, e esses draws, que desde a 0.5.10 liam zeros, agora são pulados. Jogue alguns minutos na cena: nenhuma
      linha `Crash:` ou `STOP:`, nenhum `SRT walker load N faulted` em série, e a linha `GPU: draw skipped: its
      vertex buffer table pointer is null` pode aparecer. Compare com um print ou vídeo da 0.5.10 na mesma cena:
      nada deve sumir (os draws pulados tinham vertex buffers de tamanho zero). Se algo sumir, anote o que e onde.
- [ ] Sem polígonos esticados nem membros gigantes em personagens e inimigos (a área do relatório do PC é a
      Clínica da Iosefka, e personagens em geral). Neste Mac não se espera o defeito (limite de 40 buffers);
      se aparecer, anote a cena e o hash do shader, porque o `9566a1d` então precisaria de um porte maior.
- [ ] Flips: nenhuma linha `Crash:`/`STOP:` com "Out of order flip IRQ" nem "EOP flip submission failed". A
      linha `VideoOut: flip IRQ for buffer N before its label (...); flipping anyway` pode aparecer (no máximo 5
      vezes por sessão; o flip segue na hora, sem esperar pelo label); se aparecer em toda cena, anote.
- [ ] Linha `Unknown data_format=... and num_format=..., using ...` ou `image format ... has no Metal texture
      format, using ...` no log: cada uma sai uma vez por formato. Anote qual formato e a cena; o jogo não
      deve parar.

## Task 3.3

Portados: `80b631e` e `2e887b8`. O `80b631e` (versões do cache acima das de qualquer release e nomes dos
binários com a versão) não foi aplicado: as versões deste Mac (metadados 11, binário 8, chave de pipeline 8)
ficam como estão e a impressão digital abaixo já limpa o cache de outro build. O `2e887b8` entrou com a
impressão digital (`BB_SHADER_BUILD`, 16 hex, calculada em `gpu/CMakeLists.txt` só do conteúdo dos fontes do
recompilador, dos registradores, das chaves de pipeline e do lado Metal que gera pipelines; o mesmo valor nos
builds x86-64 e arm64). O arquivo de pipelines Metal (`pipelines.binaryarchive`) ganhou um arquivo
`pipelines.binaryarchive.build` ao lado (o formato do Metal não tem espaço para a marca): sem ele, ou com outro
build, o arquivo é descartado e refeito. Este primeiro início depois da atualização reconstrói os dois caches
uma vez (o cache de shaders e o arquivo Metal não tinham a marca).

- [ ] Rode o jogo duas vezes seguidas com `BB_DATA_DIR=$PWD/out/macdata` (sem apagar o cache entre elas). Na
      primeira, `grep -i cache game.log` mostra `Pipeline cache: new, for shader build <16 hex>` (ou `written by
      another build (one without a shader build)`) e, na do arquivo Metal, `Metal binary archive: written by
      another build, rebuilt for shader build <o mesmo>` se havia um arquivo antigo. Na segunda, `Pipeline cache:
      preloaded N of N pipelines ... (shader build <o mesmo>)` com N maior que 0 e nenhuma linha "another build".
- [ ] Mude um comentário em qualquer arquivo de `gpu/shadps4/shader_recompiler/`, rode `bash build_macos.sh
      --gpu-only` e `bash scripts/macos/build_gpu_arm64.sh` (sem reconfigurar na mão) e rode o jogo uma terceira
      vez: o log diz `Pipeline cache: written by another build (<hex antigo>), rebuilt for shader build <hex
      novo>` e `Metal binary archive: written by another build, rebuilt ...`, o hex novo difere do da segunda
      rodada, e não aparece o erro `serdes.h:109`. Desfaça a mudança do comentário ao terminar.

## Fase 5 (branch `port-supermedo-controls`)

Rode do checkout (`bash scripts/macos/make_app.sh` ou `Bloodborne.command`) ou gere um pacote novo com
`bash scripts/macos/package_app.sh` com o jogo fechado. Use o save de teste (`BB_DATA_DIR=$PWD/out/macdata`).

### Task 5.2: teclado (`stick_socd`, `stick_release_delay_ms`, `stick_turn_rate`)

- [ ] Correndo (Circle segurado) com W, trocar para W+A e para A: a corrida não para em nenhuma troca.
- [ ] Correndo de lado, A → D → A rápido: a corrida não para (antes parava ao passar pelo neutro).
- [ ] Soltar todas as teclas de movimento: o personagem para em até ~60 ms (não "escorrega").
- [ ] Com `stick_socd=neutral`, `stick_release_delay_ms=0`, `stick_turn_rate=0` no `bbport.ini`, o comportamento
      volta ao de antes (A+D juntos = parado).

### Task 5.4: campo de visão (`fov`)

- [ ] Launcher → Camera → Field of view em 60: o log do lançamento mostra `Field of view: 60 degrees (72 cameras)` e
      a câmera abre visivelmente no jogo. Um segundo lançamento diz `(kept)`.
- [ ] De volta a 43: nenhuma linha `Field of view` e a câmera do jogo é a original.
- [ ] Com um mod que troque `param/gameparam/gameparam.parambnd.dcx`, o mod vence (a câmera é a dele).

### Task 5.1: câmera de mouse direta (`mouse_camera=direct`)

- [ ] Controls → Mouse → Turning → Direct (1:1), Mouse camera ligado. O log mostra `Mouse camera: direct mode (camera
      update at 0x143ceaa hooked)`.
- [ ] Clicar na janela e mover o mouse: a câmera gira sem aceleração nem atraso; parar o mouse para a câmera na hora.
      Sensitivity, Vertical speed e Invert vertical do menu (⌘,) mudam isso ao vivo.
- [ ] Soltar o cursor (⌘): o controle volta a girar a câmera normalmente (as escritas do jogo voltam).
- [ ] Lock-on (R3) com mouse: um movimento rápido para o lado troca o alvo; um movimento lento não troca.
      `mouse_lock_switch=0` desliga a troca.
- [ ] Luneta (Monocular): o mouse gira a vista da luneta, mais devagar.
- [ ] Cutscene e tela de carregamento com o mouse se movendo: nada de câmera torta nem crash.
- [ ] Jogar 15 minutos com a câmera direta, sem `Crash:` no log.

## Fase 6: configurações recomendadas

- [x] Primeira execução com `out/macdata-rec` vazio: o `bbport.ini` recebe o perfil e o `launch.conf` recebe `BB_HARDWARE` (plano, Task 5, Step 5).
- [ ] "Recommended Settings…" lista as mudanças e Apply as grava (Task 5, Step 6).
- [ ] `BB_HARDWARE` de outro Mac: aparece a folha "This Mac Is Different"; "Keep My Settings" não pergunta de novo.
- [x] Calibração no M5 (Task 7): FPS medido × 2,0736 comparado com a estimativa de 30,24, registrado no FINDINGS.
- [x] Jogar 10 minutos com o perfil recomendado: FPS segura o limite nas ruas de Yharnam Central (anote o mínimo).
