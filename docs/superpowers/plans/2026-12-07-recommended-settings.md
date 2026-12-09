# Plano: configurações recomendadas por Mac (Fase 6)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** O launcher detecta o Mac (chip, núcleos de GPU, memória, tela) e propõe a resolução de saída, o upscaler, a qualidade e o limite de FPS. Aplica sozinho na primeira execução, oferece um botão "Recommended Settings…" com prévia das mudanças e volta a perguntar quando o `launch.conf` foi feito em outro Mac. Se houver um benchmark desta máquina, a recomendação usa o FPS medido no lugar da estimativa.

**Architecture:** Tudo fica no launcher Swift; o jogo, o `run.sh` e o `bbport.ini` continuam como estão. Três peças puras em `launcher/Model` (testadas por `launcher/Tests/main.swift`):
- `MacHardware`: lê sysctl e IOKit e extrai a geração e a variante do chip.
- `Recommendation`: estima a "capacidade" de GPU em megapixels·FPS, escolhe a maior imagem que cabe em 60 FPS (ou em 30) e respeita os limites de memória e de tela.
- `RecommendationPrompt`: decide entre aplicar, só registrar o Mac, perguntar ou nada fazer.

A parte de UI (`LauncherModel` e `RecommendationView`) só liga essas peças. Ao contrário do `bbport_hardware.py` do PC, que usa tabelas de placas de vídeo, aqui há uma fórmula de uma constante calibrável, porque só temos medições de dois Macs: o M4 Max (FINDINGS) e o M5 do usuário (Task 7).

**Tech Stack:** Swift / SwiftUI (macOS 15+, `-target arm64-apple-macos15.0`), sysctl, IOKit (`AGXAccelerator gpu-core-count`), `scripts/macos/build_launcher.sh --test`.

## Global Constraints

- Comece só depois que o usuário terminar os testes da Fase 5 (`docs/superpowers/plans/2026-12-07-supermedo-port-checklist.md`, seção "Fase 5"). Trabalhe num branch `recommended-settings` criado a partir de `port-supermedo-controls`. Nada de merge nem push sem perguntar ao usuário.
- **As constantes da fórmula são provisórias** (`Recommendation.generationFactors`, `megapixelFPSPerCore = 2.1`, `safety = 0.85`). A Task 7 calibra com medições do M5 do usuário e registra os números em `docs/FINDINGS.md`. Não invente medições.
- A recomendação mexe só nestes campos de `GameSettings`: `ultrawide` (vira false), `output`, `upscaler` (`.off` ou `.metalfx`), `preset` (0 a 3), `frameCap` (`.fps60` ou `.fps30`), `gameTiming` (vira `.fixed`) e `textureCompression` (vira true). Efeitos, controles, tela cheia, `live_resolution`, FOV, cheats e mods ficam como estão, até existirem medições do custo de cada efeito.
- Os limites de memória vêm do FINDINGS ("16 GB Macs", 2026-10-19; `Resolution.ultrawideMemoryWarning`): com 24 GB ou menos a saída vai até 1080p; com 8 GB ou menos, até 720p, e aparece um aviso.
- A recomendação só sobrescreve as configurações do jogador em dois casos: na primeira execução sem `bbport.ini`, ou quando ele clica em **Apply**. Num Mac diferente, ele é perguntado antes.
- Os textos do launcher, os comentários e as mensagens de commit ficam em inglês (convenção do repo). Arquivos novos levam o cabeçalho SPDX do repo (`// SPDX-FileCopyrightText: Copyright 2026 Mark Hall` + `// SPDX-License-Identifier: GPL-2.0-or-later`).
- Testes manuais do launcher usam `BB_DATA_DIR`/`BB_LAUNCH_CONF` apontando para `out/macdata-rec`. **Nunca** use `~/Library/Application Support/Bloodborne`, onde ficam os saves reais.
- Não rode `package_app.sh` nem builds enquanto o jogo estiver rodando a partir de `dist/`. Nunca commite `out/`, `deps/`, arquivos do jogo ou o submódulo `gpu/third_party/fsr-vulkan`.
- O benchmark continua com as configurações fixas dele (`Benchmark.settings(for:)`). A recomendação não o afeta.

---

## Mapa de arquivos

| Arquivo | Responsabilidade |
|---|---|
| `launcher/Model/MacHardware.swift` (novo) | Chip, GPU e memória do Mac; geração e variante; assinatura para o `launch.conf`; leitura de sysctl e IOKit (movida do `BenchmarkRunner`) |
| `launcher/Model/Recommendation.swift` (novo) | `RecommendedProfile`, a fórmula de capacidade, a escolha do perfil, os textos de prévia, a busca do último benchmark compatível, `RecommendationPrompt` |
| `launcher/Model/LaunchConfig.swift` | Chave `BB_HARDWARE` |
| `launcher/App/BenchmarkRunner.swift` | `BenchmarkSystem` passa a usar `MacHardware` (sem código de sysctl duplicado) |
| `launcher/App/RecommendationView.swift` (novo) | A folha (sheet) com o Mac, o resumo, as mudanças e os botões Apply e Cancel/Keep |
| `launcher/App/LauncherModel.swift` | Hardware atual, estado da folha, aplicar na primeira execução, perguntar num Mac novo |
| `launcher/App/LauncherView.swift` | Botão na seção Display e a `.sheet` |
| `launcher/Tests/main.swift` | Testes das Tasks 1 a 4 |
| `docs/DESIGN_RECOMMENDED_SETTINGS.md` (novo), `docs/MACOS_BACKLOG.md`, `docs/FINDINGS.md`, checklist | Documentação e calibração |

---

### Task 1: `MacHardware`, o que é este Mac

**Files:**
- Create: `launcher/Model/MacHardware.swift`
- Modify: `launcher/App/BenchmarkRunner.swift` (enum `BenchmarkSystem`, por volta das linhas 118–184)
- Test: `launcher/Tests/main.swift` (novo bloco antes de `if failures > 0 {`)

**Interfaces:**
- Consumes: nada.
- Produces:
  - `struct MacHardware: Equatable { var chip: String; var gpuCores: Int?; var memoryGB: Int; var performanceCores = 0; var efficiencyCores = 0 }`
  - `enum MacHardware.Variant: String { case base, pro, max, ultra }`
  - `var generation: Int?`, `var variant: Variant`, `var signature: String`, `var description: String`
  - `static func current() -> MacHardware`, `static func sysctlString(_ name: String) -> String`, `static func sysctlInt(_ name: String) -> Int`, `static func agxGPUCores() -> Int?`

- [ ] **Step 1: Escreva o teste que falha**

Em `launcher/Tests/main.swift`, logo antes de `if failures > 0 {`:

```swift
// MacHardware: chip generation and variant, the launch.conf signature, this Mac.
do {
    let m5 = MacHardware(chip: "Apple M5", gpuCores: 8, memoryGB: 16)
    check(m5.generation == 5 && m5.variant == .base, "M5: generation 5, base")
    let m4max = MacHardware(chip: "Apple M4 Max", gpuCores: 40, memoryGB: 48)
    check(m4max.generation == 4 && m4max.variant == .max, "M4 Max")
    check(MacHardware(chip: "Apple M3 Pro", gpuCores: 18, memoryGB: 18).variant == .pro, "M3 Pro")
    check(MacHardware(chip: "Apple M2 Ultra", gpuCores: 76, memoryGB: 192).variant == .ultra, "M2 Ultra")
    check(MacHardware(chip: "Intel(R) Core(TM) i9", gpuCores: nil, memoryGB: 16).generation == nil, "not an M chip")
    check(m5.signature == "Apple M5|8|16", "signature: \(m5.signature)")
    let noCores = MacHardware(chip: "Apple M3 Max", gpuCores: nil, memoryGB: 36)
    check(noCores.signature == "Apple M3 Max|0|36", "signature without GPU cores")
    check(m5.description == "Apple M5, 8-core GPU, 16 GB", "description: \(m5.description)")
    check(noCores.description == "Apple M3 Max, 36 GB", "description without GPU cores")
    let here = MacHardware.current()
    check(here.memoryGB > 0 && here.chip != "unknown" && !here.chip.isEmpty, "this Mac: \(here.description)")
}
```

E troque a última linha do arquivo por:

```swift
print("PASS: launcher model (ini, resolutions, settings, launch.conf, saves, launch plan, crash report, updates, session logs, native crashes, benchmark, mods and cheats, controls, hardware, recommended settings)")
```

- [ ] **Step 2: Rode e veja falhar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: erro de compilação `cannot find 'MacHardware' in scope`.

- [ ] **Step 3: Crie `launcher/Model/MacHardware.swift`**

```swift
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import IOKit

/// The Mac's chip, GPU and memory (sysctl, IOKit): for the recommended settings
/// (Recommendation.swift) and the benchmark report's header.
struct MacHardware: Equatable {
    enum Variant: String { case base, pro, max, ultra }

    /// machdep.cpu.brand_string: "Apple M4 Max".
    var chip: String
    /// AGXAccelerator's gpu-core-count; nil when IOKit doesn't say.
    var gpuCores: Int?
    /// hw.memsize in GiB (what Apple sells as "16 GB").
    var memoryGB: Int
    var performanceCores = 0
    var efficiencyCores = 0

    /// The n of "M<n>": "Apple M4 Max" -> 4; nil for a chip name without one.
    var generation: Int? {
        for word in chip.split(separator: " ") where word.hasPrefix("M") {
            if let n = Int(word.dropFirst()) { return n }
        }
        return nil
    }

    var variant: Variant {
        let words = chip.lowercased().split(separator: " ").map(String.init)
        for v in [Variant.ultra, .max, .pro] where words.contains(v.rawValue) { return v }
        return .base
    }

    /// Stored in launch.conf (BB_HARDWARE): a different one means the settings were made on another Mac.
    var signature: String { "\(chip)|\(gpuCores ?? 0)|\(memoryGB)" }

    /// "Apple M5, 8-core GPU, 16 GB".
    var description: String {
        [chip, gpuCores.map { "\($0)-core GPU" }, "\(memoryGB) GB"].compactMap { $0 }.joined(separator: ", ")
    }

    static func current() -> MacHardware {
        MacHardware(chip: sysctlString("machdep.cpu.brand_string"), gpuCores: agxGPUCores(),
                    memoryGB: sysctlInt("hw.memsize") >> 30,
                    performanceCores: sysctlInt("hw.perflevel0.physicalcpu"),
                    efficiencyCores: sysctlInt("hw.perflevel1.physicalcpu"))
    }

    static func sysctlString(_ name: String) -> String {
        var size = 0
        guard sysctlbyname(name, nil, &size, nil, 0) == 0, size > 0 else { return "unknown" }
        var bytes = [CChar](repeating: 0, count: size)
        guard sysctlbyname(name, &bytes, &size, nil, 0) == 0 else { return "unknown" }
        return String(cString: bytes)
    }

    static func sysctlInt(_ name: String) -> Int {
        var value: Int64 = 0
        var size = MemoryLayout<Int64>.size
        guard sysctlbyname(name, &value, &size, nil, 0) == 0 else { return 0 }
        // 4-byte values fill the low half.
        return size == 4 ? Int(Int32(truncatingIfNeeded: value)) : Int(value)
    }

    /// AGXAccelerator's gpu-core-count (Apple GPUs; best effort).
    static func agxGPUCores() -> Int? {
        var iterator: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AGXAccelerator"), &iterator) == KERN_SUCCESS else {
            return nil
        }
        defer { IOObjectRelease(iterator) }
        var service = IOIteratorNext(iterator)
        while service != 0 {
            defer { IOObjectRelease(service); service = IOIteratorNext(iterator) }
            if let value = IORegistryEntryCreateCFProperty(service, "gpu-core-count" as CFString, kCFAllocatorDefault, 0)?
                .takeRetainedValue() as? Int {
                return value
            }
        }
        return nil
    }
}
```

- [ ] **Step 4: Faça `BenchmarkSystem` usar `MacHardware`**

Em `launcher/App/BenchmarkRunner.swift`, apague de `enum BenchmarkSystem` as funções `string(_:)`, `int(_:)` e `gpuCores()` (que agora são `MacHardware.sysctlString`, `sysctlInt` e `agxGPUCores`) e troque `current(info:)` por:

```swift
    @MainActor
    static func current(info: [String: Any]) -> BenchmarkSystemInfo {
        let os = ProcessInfo.processInfo.operatingSystemVersion
        let short = info["CFBundleShortVersionString"] as? String ?? "development build"
        let mac = MacHardware.current()
        return BenchmarkSystemInfo(
            model: MacHardware.sysctlString("hw.model"), chip: mac.chip,
            performanceCores: mac.performanceCores, efficiencyCores: mac.efficiencyCores,
            gpuCores: mac.gpuCores, memoryGB: mac.memoryGB,
            macOS: "\(os.majorVersion).\(os.minorVersion).\(os.patchVersion)", macOSBuild: MacHardware.sysctlString("kern.osversion"),
            appVersion: short, appBuild: info["CFBundleVersion"] as? String ?? short, commit: info["BBCommit"] as? String,
            display: display(), power: power(), lowPowerMode: ProcessInfo.processInfo.isLowPowerModeEnabled)
    }
```

`power()` e `display()` continuam onde estão. Verifique que nada mais no arquivo chama as funções apagadas:

Run: `grep -n "gpuCores()\|[^.]string(\"\|[^.]int(\"" launcher/App/BenchmarkRunner.swift`
Expected: nenhuma linha.

- [ ] **Step 5: Rode e veja passar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: o build do app passa e a última linha é `PASS: launcher model (... hardware, recommended settings)`.

- [ ] **Step 6: Commit**

```bash
git add launcher/Model/MacHardware.swift launcher/App/BenchmarkRunner.swift launcher/Tests/main.swift
git commit -m "launcher: MacHardware (chip, GPU cores, memory) shared with the benchmark report"
```

---

### Task 2: `Recommendation`, a fórmula e o perfil

**Files:**
- Create: `launcher/Model/Recommendation.swift`
- Test: `launcher/Tests/main.swift` (novo bloco depois do bloco da Task 1)

**Interfaces:**
- Consumes: `MacHardware` (Task 1); `GameSettings`, `PixelSize`, `Resolution.outputs`, `Resolution.renderSize(output:preset:)`, `Resolution.presetNames`, `Upscaler`, `FrameCap`, `GameTiming`, `BenchmarkSummary`, `PassSummary`, `FrameMetrics.averageFPS` (código existente).
- Produces:
  - `struct RecommendedProfile: Equatable { var output: PixelSize; var upscaler: Upscaler; var preset: Int; var frameCap: FrameCap; var belowMinimum = false; var basis: Basis }`
  - `enum RecommendedProfile.Basis: Equatable { case estimated; case measured(date: String) }`
  - `func apply(to settings: inout GameSettings)`, `func changes(from settings: GameSettings) -> [String]`, `var summary: String`
  - `enum Recommendation` com `generationFactors`, `defaultGPUCores`, `megapixelFPSPerCore`, `safety`, `minimumRenderHeight`, `benchmarkMegapixels`, `estimatedCapacity(_:) -> Double`, `measuredCapacity(throughputFPS:) -> Double`, `maxOutput(memoryGB:) -> PixelSize`, `memoryNote(memoryGB:) -> String?`, `profile(capacity:memoryGB:display:basis:) -> RecommendedProfile`, `profile(for:display:benchmark:) -> RecommendedProfile`
  - `extension BenchmarkSummary { var throughputFPS: Double? }`

**A fórmula** (fica documentada na Task 6):
- capacidade estimada = núcleos de GPU × fator da geração × 2,1 (megapixels·FPS). Fatores: M1 1,0; M2 1,15; M3 1,35; M4 1,5; M5 1,8. Uma geração acima de 5 usa 1,8; sem geração, 1,0. Sem contagem de núcleos, usa base 8, Pro 14, Max 30, Ultra 60.
- capacidade medida = FPS médio da passada throughput do benchmark (1920×1080 nativo, sem limite) × 2,0736.
- orçamento(limite) = capacidade × 0,85 ÷ limite, em megapixels renderizados.
- Saídas candidatas são as de `Resolution.outputs` que cabem no teto de memória e na tela. Para 60 FPS e depois para 30, testa as qualidades 0 a 3 de cada saída, ignorando renders com menos de 480 linhas, e fica com o maior render dentro do orçamento (no empate, a saída mais larga). Qualidade 0 significa upscaler desligado; as outras usam MetalFX. Se nada couber, o resultado é 1280×720, MetalFX Quality, 30 FPS, com `belowMinimum`.

Valores esperados (calculados com a fórmula; servem de teste). Atualizados na calibração de 2026-12-07 (Task 7): constante 5,1 e fator do M5 3,5. Os valores originais, com 2,1 e 1,8, estão no histórico do git:

| Mac (chip, núcleos, GB, tela) | Capacidade | Resultado |
|---|---|---|
| M5, 8, 16, 2560×1664 (Air 13") | 142,8 | 1920×1080, MetalFX Quality, 60 |
| M4 Max, 40, 48, 3456×2234 | 306 | 2560×1440, nativo, 60 |
| M4 Max, 40, 48, 1920×1200 | 306 | 1920×1080, nativo, 60 |
| M1, 8, 8, sem tela | 40,8 | 1280×720, MetalFX Quality, 60 |
| M3 Pro, 18, 18, sem tela | 123,9 | 1920×1080, MetalFX Quality, 60 |
| M2 Ultra, 76, 192, 3840×2160 | 445,7 | 3840×2160, MetalFX Quality, 60 |
| M3 Max, sem núcleos, 36, sem tela | 206,6 | 3840×2160, MetalFX Balanced, 60 |
| M7, 8, 16, sem tela | 142,8 | 1920×1080, MetalFX Quality, 60 |
| capacidade 75×2,0736, 16 GB | 155,5 | 1920×1080, nativo, 60 |
| capacidade 40×2,0736, 16 GB | 82,9 | 1920×1080, MetalFX Quality, 60 |
| capacidade 20, 16 GB | 20 | 1920×1080, MetalFX Performance, 30 |
| capacidade 5, 16 GB | 5 | 1280×720, MetalFX Quality, 30, `belowMinimum` |

- [ ] **Step 1: Escreva o teste que falha**

Depois do bloco da Task 1:

```swift
// Recommendation: the capacity formula and the chosen profile (docs/DESIGN_RECOMMENDED_SETTINGS.md).
do {
    func mac(_ chip: String, _ cores: Int?, _ gb: Int) -> MacHardware { MacHardware(chip: chip, gpuCores: cores, memoryGB: gb) }
    func expect(_ p: RecommendedProfile, _ output: PixelSize, _ upscaler: Upscaler, _ preset: Int, _ cap: FrameCap,
                _ what: String, line: Int = #line) {
        check(p.output == output && p.upscaler == upscaler && p.preset == preset && p.frameCap == cap,
              "\(what): got \(p.summary)", line: line)
    }
    let m5 = Recommendation.profile(for: mac("Apple M5", 8, 16), display: PixelSize(2560, 1664))
    expect(m5, PixelSize(1280, 720), .metalfx, 1, .fps60, "M5 MacBook Air")
    check(m5.basis == .estimated && !m5.belowMinimum, "M5: estimated")
    expect(Recommendation.profile(for: mac("Apple M4 Max", 40, 48), display: PixelSize(3456, 2234)),
           PixelSize(3456, 1944), .metalfx, 3, .fps60, "M4 Max on its own display")
    expect(Recommendation.profile(for: mac("Apple M4 Max", 40, 48), display: PixelSize(1920, 1200)),
           PixelSize(1920, 1080), .metalfx, 1, .fps60, "output fits the display")
    expect(Recommendation.profile(for: mac("Apple M1", 8, 8), display: nil),
           PixelSize(1280, 720), .metalfx, 1, .fps30, "M1 8 GB: 30 FPS")
    expect(Recommendation.profile(for: mac("Apple M3 Pro", 18, 18), display: nil),
           PixelSize(1920, 1080), .metalfx, 2, .fps60, "M3 Pro 18 GB")
    expect(Recommendation.profile(for: mac("Apple M2 Ultra", 76, 192), display: PixelSize(3840, 2160)),
           PixelSize(3456, 1944), .metalfx, 2, .fps60, "M2 Ultra")
    expect(Recommendation.profile(for: mac("Apple M3 Max", nil, 36), display: nil),
           PixelSize(2560, 1440), .metalfx, 3, .fps60, "no GPU core count: the variant's default")
    expect(Recommendation.profile(for: mac("Apple M7", 8, 16), display: nil),
           PixelSize(1280, 720), .metalfx, 1, .fps60, "a newer chip: the newest known factor")
    check(abs(Recommendation.estimatedCapacity(mac("Apple M5", 8, 16)) - 30.24) < 0.001, "M5 capacity")
    check(abs(Recommendation.estimatedCapacity(mac("Intel(R) Core(TM) i9", nil, 16)) - 16.8) < 0.001, "no generation: factor 1")

    let bm = Recommendation.benchmarkMegapixels
    expect(Recommendation.profile(capacity: 75 * bm, memoryGB: 16, display: nil, basis: .estimated),
           PixelSize(1920, 1080), .off, 0, .fps60, "fast enough for native 1080p")
    expect(Recommendation.profile(capacity: 40 * bm, memoryGB: 16, display: nil, basis: .estimated),
           PixelSize(1920, 1080), .metalfx, 1, .fps60, "1080p MetalFX Quality")
    let slow = Recommendation.profile(capacity: 5, memoryGB: 16, display: nil, basis: .estimated)
    expect(slow, PixelSize(1280, 720), .metalfx, 1, .fps30, "nothing fits: the floor")
    check(slow.belowMinimum, "below the minimum")
    check(Recommendation.measuredCapacity(throughputFPS: 50) == 50 * bm, "measured capacity")

    check(Recommendation.maxOutput(memoryGB: 8) == PixelSize(1280, 720) && Recommendation.maxOutput(memoryGB: 16) == PixelSize(1920, 1080)
          && Recommendation.maxOutput(memoryGB: 24) == PixelSize(1920, 1080) && Recommendation.maxOutput(memoryGB: 32) == PixelSize(3840, 2160),
          "memory limits")
    check(Recommendation.memoryNote(memoryGB: 8)?.contains("untested") == true, "8 GB note")
    check(Recommendation.memoryNote(memoryGB: 16)?.contains("1080p") == true, "16 GB note")
    check(Recommendation.memoryNote(memoryGB: 32) == nil, "no note at 32 GB")

    check(m5.summary == "1280 × 720, MetalFX Quality, 60 FPS cap", "summary: \(m5.summary)")
    check(Recommendation.profile(capacity: 75 * bm, memoryGB: 16, display: nil, basis: .estimated).summary
          == "1920 × 1080, native, 60 FPS cap", "native summary")
    check(m5.changes(from: GameSettings()) == ["Output resolution: 1920 × 1080 → 1280 × 720", "Upscaler: Off → MetalFX",
                                               "Quality: Native AA → Quality"], "changes: \(m5.changes(from: GameSettings()))")
    var mine = GameSettings()
    mine.ultrawide = true
    mine.gameTiming = .variable
    mine.textureCompression = false
    mine.frameCap = .fps120
    mine.effects["effect_dof"] = false
    mine.mouseSensitivity = 3
    check(m5.changes(from: mine).contains("Ultrawide or 16:10: on → off") && m5.changes(from: mine).contains("Frame rate cap: 120 → 60")
          && m5.changes(from: mine).contains("Game timing: Variable → Fixed steps")
          && m5.changes(from: mine).contains("Texture compression: off → on"), "changes list the other fields")
    m5.apply(to: &mine)
    check(mine.output == PixelSize(1280, 720) && mine.upscaler == .metalfx && mine.preset == 1 && mine.frameCap == .fps60,
          "apply: display fields")
    check(!mine.ultrawide && mine.gameTiming == .fixed && mine.textureCompression, "apply: wide off, fixed timing, compression on")
    check(mine.effects["effect_dof"] == false && mine.mouseSensitivity == 3, "apply leaves effects and controls alone")
    check(m5.changes(from: mine).isEmpty, "no changes after apply")
}
```

- [ ] **Step 2: Rode e veja falhar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: erro de compilação `cannot find 'Recommendation' in scope`.

- [ ] **Step 3: Crie `launcher/Model/Recommendation.swift`**

```swift
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

/// The display settings the launcher recommends for a Mac (docs/DESIGN_RECOMMENDED_SETTINGS.md).
/// Only these fields change: effects, controls, full screen and the rest stay the player's.
struct RecommendedProfile: Equatable {
    enum Basis: Equatable {
        /// From the chip's GPU cores and generation.
        case estimated
        /// From this Mac's benchmark (its summary.json date).
        case measured(date: String)
    }

    var output: PixelSize
    var upscaler: Upscaler
    var preset: Int
    var frameCap: FrameCap
    /// Nothing reaches 30 FPS by the estimate: the lightest profile, with a warning.
    var belowMinimum = false
    var basis: Basis

    /// "1280 × 720, MetalFX Quality, 60 FPS cap".
    var summary: String {
        let scaling = upscaler.usesPreset ? "\(upscaler.label) \(Resolution.presetNames[preset])" : "native"
        return "\(output), \(scaling), \(frameCap.rawValue) FPS cap"
    }

    func apply(to settings: inout GameSettings) {
        settings.ultrawide = false
        settings.output = output
        settings.upscaler = upscaler
        settings.preset = preset
        settings.frameCap = frameCap
        settings.gameTiming = .fixed
        settings.textureCompression = true
    }

    /// What Apply changes, one line per setting, in the launcher's words.
    func changes(from settings: GameSettings) -> [String] {
        var lines: [String] = []
        if settings.ultrawide { lines.append("Ultrawide or 16:10: on → off") }
        if settings.output != output { lines.append("Output resolution: \(settings.output) → \(output)") }
        if settings.upscaler != upscaler { lines.append("Upscaler: \(settings.upscaler.label) → \(upscaler.label)") }
        if upscaler.usesPreset && settings.preset != preset {
            lines.append("Quality: \(Resolution.presetNames[settings.preset]) → \(Resolution.presetNames[preset])")
        }
        if settings.frameCap != frameCap { lines.append("Frame rate cap: \(settings.frameCap.label) → \(frameCap.label)") }
        if settings.gameTiming != .fixed { lines.append("Game timing: \(settings.gameTiming.label) → \(GameTiming.fixed.label)") }
        if !settings.textureCompression { lines.append("Texture compression: off → on") }
        return lines
    }
}

enum Recommendation {
    /// GPU speed per core relative to the M1 (provisional: calibrated in docs/FINDINGS.md).
    static let generationFactors: [Int: Double] = [1: 1.0, 2: 1.15, 3: 1.35, 4: 1.5, 5: 1.8]
    /// When IOKit gives no core count: the smallest common configuration of each variant.
    static let defaultGPUCores: [MacHardware.Variant: Int] = [.base: 8, .pro: 14, .max: 30, .ultra: 60]
    /// Rendered megapixels × FPS per M1-equivalent GPU core (provisional; the M4 Max ran 1080p
    /// native at ~62 FPS: 40 cores × 1.5 × 2.1 = 126 ≈ 62 × 2.07).
    static let megapixelFPSPerCore = 2.1
    /// Room for heavier scenes than the measurement (1% lows, the city's tessellation).
    static let safety = 0.85
    /// Below this many lines the upscaled image is too soft to recommend.
    static let minimumRenderHeight = 480
    /// The benchmark renders 1920 × 1080 native.
    static let benchmarkMegapixels = 1920.0 * 1080 / 1_000_000

    static func estimatedCapacity(_ mac: MacHardware) -> Double {
        let cores = mac.gpuCores ?? defaultGPUCores[mac.variant] ?? 8
        let newest = generationFactors.keys.max() ?? 1
        let factor = mac.generation.map { generationFactors[min($0, newest)] ?? 1.0 } ?? 1.0
        return Double(cores) * factor * megapixelFPSPerCore
    }

    static func measuredCapacity(throughputFPS: Double) -> Double { throughputFPS * benchmarkMegapixels }

    /// docs/FINDINGS.md "16 GB Macs": above 1080p the game's graphics outgrow 24 GB or less.
    static func maxOutput(memoryGB: Int) -> PixelSize {
        if memoryGB <= 8 { return PixelSize(1280, 720) }
        if memoryGB <= 24 { return PixelSize(1920, 1080) }
        return PixelSize(3840, 2160)
    }

    static func memoryNote(memoryGB: Int) -> String? {
        if memoryGB <= 8 {
            return "Macs with 8 GB of memory are untested: the game may not start or may run out of memory."
        }
        if memoryGB <= 24 {
            return "Output stays at 1080p or lower: above it the game's graphics can outgrow the memory of Macs with 24 GB or less."
        }
        return nil
    }

    /// The largest render that fits 60 FPS, else 30 (docs/DESIGN_RECOMMENDED_SETTINGS.md).
    static func profile(capacity: Double, memoryGB: Int, display: PixelSize?, basis: RecommendedProfile.Basis) -> RecommendedProfile {
        let limit = maxOutput(memoryGB: memoryGB)
        let outputs = Resolution.outputs.filter { o in
            o.width <= limit.width && o.height <= limit.height
                && (display.map { o.width <= $0.width && o.height <= $0.height } ?? true)
        }
        for cap in [FrameCap.fps60, .fps30] {
            let budget = capacity * safety / Double(cap.rawValue)
            var best: (pixels: Double, output: PixelSize, preset: Int)?
            for output in outputs {
                for preset in 0...3 {
                    let render = Resolution.renderSize(output: output, preset: preset)
                    let pixels = Double(render.width * render.height) / 1_000_000
                    guard render.height >= minimumRenderHeight, pixels <= budget else { continue }
                    let better = best.map { pixels > $0.pixels || (pixels == $0.pixels && output.width > $0.output.width) } ?? true
                    if better { best = (pixels, output, preset) }
                }
            }
            if let best {
                return RecommendedProfile(output: best.output, upscaler: best.preset == 0 ? .off : .metalfx,
                                          preset: best.preset, frameCap: cap, basis: basis)
            }
        }
        return RecommendedProfile(output: PixelSize(1280, 720), upscaler: .metalfx, preset: 1, frameCap: .fps30,
                                  belowMinimum: true, basis: basis)
    }

    /// This Mac's profile: measured when `benchmark` (a run on this Mac) has a throughput result.
    static func profile(for mac: MacHardware, display: PixelSize?, benchmark: BenchmarkSummary? = nil) -> RecommendedProfile {
        if let benchmark, let fps = benchmark.throughputFPS {
            return profile(capacity: measuredCapacity(throughputFPS: fps), memoryGB: mac.memoryGB, display: display,
                           basis: .measured(date: benchmark.date))
        }
        return profile(capacity: estimatedCapacity(mac), memoryGB: mac.memoryGB, display: display, basis: .estimated)
    }
}

extension BenchmarkSummary {
    /// The throughput pass's average FPS (1920 × 1080 native, uncapped), when it finished.
    var throughputFPS: Double? { passes.first { $0.pass == .throughput && $0.ok }?.frames?.averageFPS }
}
```

- [ ] **Step 4: Rode e veja passar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: última linha `PASS: launcher model (...)`. Se uma linha da tabela falhar, recalcule primeiro o caso à mão com a fórmula do cabeçalho da Task 2. A tabela e o código precisam concordar; não ajuste um só para fazer o outro passar.

- [ ] **Step 5: Commit**

```bash
git add launcher/Model/Recommendation.swift launcher/Tests/main.swift
git commit -m "launcher: recommended display settings from the Mac's GPU capacity"
```

---

### Task 3: usar o benchmark desta máquina

**Files:**
- Modify: `launcher/Model/Recommendation.swift` (acrescentar no fim)
- Test: `launcher/Tests/main.swift` (novo bloco depois do bloco da Task 2)

**Interfaces:**
- Consumes: `Recommendation.profile(for:display:benchmark:)`, `BenchmarkSummary.throughputFPS` (Task 2); `BenchmarkSummary`, `BenchmarkSystemInfo`, `PassSummary`, `BenchmarkCSV`, `BenchmarkFrame`, `BenchmarkSummary.json` (existentes).
- Produces:
  - `extension BenchmarkSummary { func ran(on mac: MacHardware) -> Bool }`
  - `extension Recommendation { static func latestBenchmark(in folder: URL, for mac: MacHardware) -> BenchmarkSummary? }`

Regras: vale a pasta de execução mais recente (o nome `yyyy-MM-dd HH.mm.ss` ordena por data) cujo `summary.json` foi gerado no mesmo chip, com o mesmo número de núcleos e a mesma memória, tem a passada throughput completa e não tem `extra`. Execuções com variáveis `BB_*` extras são testes A/B e não servem para recomendar.

- [ ] **Step 1: Escreva o teste que falha**

```swift
// Recommendation: the newest benchmark run on this Mac replaces the estimate.
do {
    let fm = FileManager.default
    let folder = fm.temporaryDirectory.appendingPathComponent("launcher-rec-\(getpid())")
    try? fm.removeItem(at: folder)
    let m5 = MacHardware(chip: "Apple M5", gpuCores: 8, memoryGB: 16)
    func run(_ date: String, chip: String, cores: Int, fps: Double?, extra: [String: String]? = nil) {
        func info() -> BenchmarkSystemInfo {
            BenchmarkSystemInfo(model: "Mac17,1", chip: chip, performanceCores: 4, efficiencyCores: 6, gpuCores: cores,
                                memoryGB: 16, macOS: "27.2", macOSBuild: "27C1", appVersion: "0.5.17", appBuild: "0.5.17",
                                commit: nil, display: "2560x1664 @ 60 Hz", power: "AC power", lowPowerMode: false)
        }
        var throughput = BenchmarkCSV(text: fps == nil ? "" : "# result=ok\n")
        // 100 frames of 1000/fps ms: averageFPS == fps.
        throughput.frames = fps.map { Array(repeating: BenchmarkFrame(frame: 1000 / $0), count: 100) } ?? []
        let traversal = BenchmarkCSV(text: "# result=ok\nt_ms,frame_ms\n16.7,16.7\n")
        var summary = BenchmarkSummary(date: date, system: info(),
                                       passes: [PassSummary(pass: .traversal, csv: traversal, samples: [], exitStatus: 0),
                                                PassSummary(pass: .throughput, csv: throughput, samples: [], exitStatus: 0)])
        summary.extra = extra
        let dir = folder.appendingPathComponent(date)
        try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        try? summary.json.write(to: dir.appendingPathComponent("summary.json"))
    }
    check(Recommendation.latestBenchmark(in: folder, for: m5) == nil, "no Benchmarks folder")
    run("2026-12-08 20.00.00", chip: "Apple M5", cores: 8, fps: 50)
    run("2026-12-08 19.00.00", chip: "Apple M5", cores: 8, fps: 30)
    run("2026-12-09 10.00.00", chip: "Apple M4 Max", cores: 40, fps: 140)
    run("2026-12-09 11.00.00", chip: "Apple M5", cores: 8, fps: 90, extra: ["BB_SPIRV_PRECISE": "vertex"])
    run("2026-12-09 12.00.00", chip: "Apple M5", cores: 8, fps: nil)
    try? fm.createDirectory(at: folder.appendingPathComponent("2026-12-10 09.00.00"), withIntermediateDirectories: true)
    let latest = Recommendation.latestBenchmark(in: folder, for: m5)
    check(latest?.date == "2026-12-08 20.00.00", "newest complete run on this Mac, no A/B: \(latest?.date ?? "none")")
    check(latest.map { abs(($0.throughputFPS ?? 0) - 50) < 0.001 } == true, "its throughput FPS")
    check(latest?.ran(on: m5) == true && latest?.ran(on: MacHardware(chip: "Apple M5", gpuCores: 10, memoryGB: 16)) == false,
          "same chip, cores and memory")
    let measured = Recommendation.profile(for: m5, display: nil, benchmark: latest)
    check(measured.output == PixelSize(1920, 1080) && measured.upscaler == .metalfx && measured.preset == 1 && measured.frameCap == .fps60,
          "measured 50 FPS: 1080p MetalFX Quality, got \(measured.summary)")
    check(measured.basis == .measured(date: "2026-12-08 20.00.00"), "basis: measured")
    try? fm.removeItem(at: folder)
}
```

Conta do caso medido: 50 × 2,0736 = 103,68; 103,68 × 0,85 ÷ 60 = 1,469 MP. 1080p nativo (2,07) não cabe. 1080p Quality (1280×720 = 0,92) cabe e empata com 720p nativo, então o desempate pela saída mais larga escolhe 1080p.

- [ ] **Step 2: Rode e veja falhar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: erro de compilação `type 'Recommendation' has no member 'latestBenchmark'`.

- [ ] **Step 3: Implemente no fim de `launcher/Model/Recommendation.swift`**

```swift
extension BenchmarkSummary {
    /// Run on the same chip, GPU core count and memory.
    func ran(on mac: MacHardware) -> Bool {
        system.chip == mac.chip && system.gpuCores == mac.gpuCores && system.memoryGB == mac.memoryGB
    }
}

extension Recommendation {
    /// The newest run in `folder` (~/Library/Logs/Bloodborne/Benchmarks: one folder per run, named by
    /// date) made on this Mac, with a finished throughput pass and no extra BB_ variables (A/B runs).
    static func latestBenchmark(in folder: URL, for mac: MacHardware) -> BenchmarkSummary? {
        let runs = ((try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []).sorted(by: >)
        for run in runs {
            let url = folder.appendingPathComponent(run).appendingPathComponent("summary.json")
            guard let data = try? Data(contentsOf: url),
                  let summary = try? JSONDecoder().decode(BenchmarkSummary.self, from: data),
                  summary.ran(on: mac), summary.extra == nil, summary.throughputFPS != nil else { continue }
            return summary
        }
        return nil
    }
}
```

- [ ] **Step 4: Rode e veja passar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: `PASS: launcher model (...)`.

- [ ] **Step 5: Commit**

```bash
git add launcher/Model/Recommendation.swift launcher/Tests/main.swift
git commit -m "launcher: recommended settings use this Mac's newest benchmark when there is one"
```

---

### Task 4: lembrar o Mac (`BB_HARDWARE`) e decidir quando perguntar

**Files:**
- Modify: `launcher/Model/LaunchConfig.swift`
- Modify: `launcher/Model/Recommendation.swift` (acrescentar no fim)
- Test: `launcher/Tests/main.swift` (novo bloco depois do bloco da Task 3)

**Interfaces:**
- Consumes: `MacHardware.signature` (Task 1).
- Produces:
  - `LaunchConfig.hardwareSignature: String?` (chave `BB_HARDWARE` do `launch.conf`, entre aspas simples)
  - `enum RecommendationPrompt: Equatable { case applyNow, recordOnly, askNewMac, none; static func decide(settingsExist: Bool, saved: String?, current: String) -> RecommendationPrompt }`

- [ ] **Step 1: Escreva o teste que falha**

```swift
// launch.conf BB_HARDWARE and when the launcher applies or offers the recommended settings.
do {
    var conf = LaunchConfig(ini: IniFile(text: "BB_HARDWARE='Apple M5|8|16'\nBB_FRAME_STATS=1\n"))
    check(conf.hardwareSignature == "Apple M5|8|16", "read BB_HARDWARE")
    check(conf.extraEnvironment["BB_HARDWARE"] == nil && conf.extraEnvironment["BB_FRAME_STATS"] == "1",
          "BB_HARDWARE is the launcher's own, not passed to the game")
    check(LaunchConfig().hardwareSignature == nil && LaunchConfig(ini: IniFile(text: "BB_HARDWARE=\n")).hardwareSignature == nil,
          "absent or empty")
    var ini = IniFile()
    conf.hardwareSignature = "Apple M4 Max|40|48"
    conf.apply(to: &ini)
    check(ini["BB_HARDWARE"] == "'Apple M4 Max|40|48'", "written shell-quoted: \(ini["BB_HARDWARE"] ?? "nil")")
    check(LaunchConfig(ini: ini).hardwareSignature == conf.hardwareSignature, "round trip")

    check(RecommendationPrompt.decide(settingsExist: false, saved: nil, current: "a") == .applyNow, "first start: apply")
    check(RecommendationPrompt.decide(settingsExist: false, saved: "b", current: "a") == .applyNow, "settings deleted: apply")
    check(RecommendationPrompt.decide(settingsExist: true, saved: nil, current: "a") == .recordOnly, "settings from before: remember the Mac")
    check(RecommendationPrompt.decide(settingsExist: true, saved: "a", current: "a") == .none, "same Mac: nothing")
    check(RecommendationPrompt.decide(settingsExist: true, saved: "b", current: "a") == .askNewMac, "another Mac: ask")
}
```

- [ ] **Step 2: Rode e veja falhar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: erros de compilação `value of type 'LaunchConfig' has no member 'hardwareSignature'` e `cannot find 'RecommendationPrompt' in scope`.

- [ ] **Step 3: Implemente `BB_HARDWARE` em `launcher/Model/LaunchConfig.swift`**

1. No comentário do `struct LaunchConfig`, depois de `BB_UPDATE_CHECKED (the last automatic check, Unix seconds).`, acrescente: `BB_HARDWARE is the Mac the settings were made for (MacHardware.signature).`
2. Depois de `var lastUpdateCheck: Date?`:

```swift
    /// MacHardware.signature of the Mac bbport.ini's display settings were made on; nil before
    /// the recommended settings existed (RecommendationPrompt).
    var hardwareSignature: String?
```

3. Em `ownKeys`, acrescente `"BB_HARDWARE"` ao conjunto (por exemplo, logo depois de `"BB_UPDATE_CHECKED",`).
4. Em `init(ini:)`, depois da linha de `lastUpdateCheck`:

```swift
        hardwareSignature = ini["BB_HARDWARE"].map(Shell.unquote).flatMap { $0.isEmpty ? nil : $0 }
```

5. No fim de `apply(to:)`:

```swift
        ini["BB_HARDWARE"] = hardwareSignature.map(Shell.quote)
```

- [ ] **Step 4: Implemente `RecommendationPrompt` no fim de `launcher/Model/Recommendation.swift`**

```swift
/// What the launcher does with the recommended settings when it reads the settings.
enum RecommendationPrompt: Equatable {
    /// No bbport.ini: the first start; apply without asking.
    case applyNow
    /// Settings from before this feature: remember this Mac, don't ask.
    case recordOnly
    /// The settings were made on another Mac: offer the recommendation.
    case askNewMac
    case none

    static func decide(settingsExist: Bool, saved: String?, current: String) -> RecommendationPrompt {
        guard settingsExist else { return .applyNow }
        guard let saved else { return .recordOnly }
        return saved == current ? .none : .askNewMac
    }
}
```

- [ ] **Step 5: Rode e veja passar**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: `PASS: launcher model (...)`.

- [ ] **Step 6: Commit**

```bash
git add launcher/Model/LaunchConfig.swift launcher/Model/Recommendation.swift launcher/Tests/main.swift
git commit -m "launcher: remember the Mac in launch.conf (BB_HARDWARE) and decide when to recommend"
```

---

### Task 5: a UI (botão, folha, primeira execução, Mac novo)

**Files:**
- Create: `launcher/App/RecommendationView.swift`
- Modify: `launcher/App/LauncherModel.swift` (propriedades perto de `@Published var settings`; `load()`; novas funções depois de `save()`)
- Modify: `launcher/App/LauncherView.swift` (início de `Section("Display")` em `general`; uma `.background { Color.clear.sheet … }` depois da do benchmark)

**Interfaces:**
- Consumes: `MacHardware.current()`, `.description`, `.signature`, `.memoryGB` (Task 1); `RecommendedProfile`, `.apply(to:)`, `.changes(from:)`, `.summary`, `.basis`, `.belowMinimum`, `Recommendation.profile(for:display:benchmark:)`, `Recommendation.memoryNote(memoryGB:)` (Task 2); `Recommendation.latestBenchmark(in:for:)` (Task 3); `RecommendationPrompt.decide`, `LaunchConfig.hardwareSignature` (Task 4); `Benchmark.folder(home:)` (existente).
- Produces (LauncherModel): `let hardware: MacHardware`, `@Published var showingRecommendation: Bool`, `@Published private(set) var recommendation: RecommendedProfile?`, `@Published private(set) var recommendationForNewMac: Bool`, `func showRecommendation(newMac: Bool = false)`, `func applyRecommendation()`, `func dismissRecommendation()`.

- [ ] **Step 1: Estado e ações em `launcher/App/LauncherModel.swift`**

Depois de `@Published var settings = GameSettings()`:

```swift
    /// This Mac (chip, GPU cores, memory), for the recommended settings.
    let hardware = MacHardware.current()
    @Published var showingRecommendation = false
    @Published private(set) var recommendation: RecommendedProfile?
    /// The sheet asks because the settings were made on another Mac.
    @Published private(set) var recommendationForNewMac = false
```

Em `load()`, logo depois de `settings = GameSettings(ini: settingsFile)`:

```swift
        switch RecommendationPrompt.decide(settingsExist: exists, saved: config.hardwareSignature, current: hardware.signature) {
        case .applyNow:
            makeRecommendation().apply(to: &settings)
            config.hardwareSignature = hardware.signature
            save()
        case .recordOnly:
            config.hardwareSignature = hardware.signature
            save()
        case .askNewMac:
            showRecommendation(newMac: true)
        case .none:
            break
        }
```

Logo depois de `func save() { … }`:

```swift
    /// The main display's size in pixels (outputs larger than it are not recommended).
    private var mainDisplaySize: PixelSize? {
        NSScreen.main.map { PixelSize(Int($0.frame.width * $0.backingScaleFactor), Int($0.frame.height * $0.backingScaleFactor)) }
    }

    private func makeRecommendation() -> RecommendedProfile {
        let runs = Benchmark.folder(home: URL(fileURLWithPath: NSHomeDirectory()))
        return Recommendation.profile(for: hardware, display: mainDisplaySize,
                                      benchmark: Recommendation.latestBenchmark(in: runs, for: hardware))
    }

    func showRecommendation(newMac: Bool = false) {
        recommendation = makeRecommendation()
        recommendationForNewMac = newMac
        showingRecommendation = true
    }

    /// Apply in the sheet: the profile's fields only, saved at once (not while the game runs:
    /// its menu writes bbport.ini too).
    func applyRecommendation() {
        guard !running, let recommendation else { return }
        recommendation.apply(to: &settings)
        config.hardwareSignature = hardware.signature
        showingRecommendation = false
        save()
    }

    /// Cancel / Keep My Settings: this Mac is now the settings' Mac, so it doesn't ask again.
    func dismissRecommendation() {
        showingRecommendation = false
        guard !running else { return }
        config.hardwareSignature = hardware.signature
        save()
    }
```

- [ ] **Step 2: Crie `launcher/App/RecommendationView.swift`**

```swift
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

/// The Recommended Settings sheet: this Mac, the profile, what Apply changes.
struct RecommendationView: View {
    @ObservedObject var model: LauncherModel
    let hardware: MacHardware
    let profile: RecommendedProfile
    let newMac: Bool

    private var basisText: String {
        switch profile.basis {
        case .estimated: "Estimated for this chip. Run Benchmark… for a recommendation measured on this Mac."
        case let .measured(date): "Measured by this Mac's benchmark of \(date)."
        }
    }

    var body: some View {
        let changes = profile.changes(from: model.settings)
        VStack(alignment: .leading, spacing: 12) {
            Text(newMac ? "This Mac Is Different" : "Recommended Settings").font(.title2.bold())
            if newMac {
                Text("Your settings were made on another Mac. These suit this one better.")
                    .foregroundStyle(.secondary)
            }
            Text(hardware.description).foregroundStyle(.secondary)
            Text(profile.summary).font(.headline)
            Text(basisText).font(.caption).foregroundStyle(.secondary)
            if profile.belowMinimum {
                Text("This Mac is below what the game needs for 30 FPS: expect slowdowns even with these settings.")
                    .font(.caption).foregroundStyle(.orange)
            }
            if let note = Recommendation.memoryNote(memoryGB: hardware.memoryGB) {
                Text(note).font(.caption).foregroundStyle(.secondary)
            }
            if changes.isEmpty {
                Text("Your settings already match.").foregroundStyle(.secondary)
            } else {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(changes, id: \.self) { Text("• " + $0) }
                }
            }
            Text("Effects, controls, full screen and mods are not changed.").font(.caption).foregroundStyle(.secondary)
            HStack {
                Spacer()
                Button(newMac ? "Keep My Settings" : "Cancel") { model.dismissRecommendation() }
                    .keyboardShortcut(.cancelAction)
                Button("Apply") { model.applyRecommendation() }
                    .keyboardShortcut(.defaultAction)
                    .disabled(changes.isEmpty || model.running)
            }
        }
        .padding(20)
        .frame(width: 460)
    }
}
```

- [ ] **Step 3: Botão e folha em `launcher/App/LauncherView.swift`**

Logo no começo de `Section("Display") {`, antes de `Toggle("Ultrawide or 16:10", …)`:

```swift
                    Button("Recommended Settings…") { model.showRecommendation() }
                        .disabled(model.running)
                        .help("Picks the resolution, upscaler and frame rate cap for this Mac (\(model.hardware.description)).")
```

Depois do bloco `.background { Color.clear.sheet(isPresented: … model.benchmark.showingResult …) { … } }`:

```swift
        .background {
            Color.clear.sheet(isPresented: $model.showingRecommendation) {
                if let profile = model.recommendation {
                    RecommendationView(model: model, hardware: model.hardware, profile: profile,
                                       newMac: model.recommendationForNewMac)
                }
            }
        }
```

(Mais de uma `.sheet` na mesma view não funciona no SwiftUI. Por isso usamos `Color.clear` dentro de `.background`, igual às outras folhas do arquivo.)

- [ ] **Step 4: Compile e rode os testes**

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: o app compila (`out/launcher/Bloodborne`) e a última linha é `PASS: launcher model (...)`.

- [ ] **Step 5: Teste manual: primeira execução** (com o jogo fechado)

```bash
bash scripts/macos/make_app.sh
rm -rf out/macdata-rec && mkdir -p out/macdata-rec/user
open -n --env BB_DATA_DIR=$PWD/out/macdata-rec --env BB_LAUNCH_CONF=$PWD/out/macdata-rec/launch.conf Bloodborne.app
```

Expected: o launcher abre sem perguntar nada. Feche-o e confira:

```bash
grep -E "^(output_res|upscaler|preset|fps_cap|game_timing|texture_compression)=" out/macdata-rec/bbport.ini
grep BB_HARDWARE out/macdata-rec/launch.conf
```

Expected: no M5 base 16 GB do usuário (após a calibração da Task 7), `output_res=1920x1080`, `upscaler=metalfx`, `preset=1`, `fps_cap=60`, `game_timing=fixed`, `texture_compression=1` e `BB_HARDWARE='Apple M5|8|16'`. Se já existir um benchmark deste Mac em `~/Library/Logs/Bloodborne/Benchmarks`, os valores seguem a medição.

- [ ] **Step 6: Teste manual: Mac novo e botão**

```bash
sed -i '' "s/^BB_HARDWARE=.*/BB_HARDWARE='Apple M1|8|8'/" out/macdata-rec/launch.conf
open -n --env BB_DATA_DIR=$PWD/out/macdata-rec --env BB_LAUNCH_CONF=$PWD/out/macdata-rec/launch.conf Bloodborne.app
```

Expected: a folha "This Mac Is Different" com "Your settings already match.", porque o perfil já foi aplicado. Clique em "Keep My Settings" e confira que `BB_HARDWARE` voltou a ser `'Apple M5|8|16'`. Depois mude a saída para 2560×1440 na janela e clique em "Recommended Settings…". A folha deve listar `Output resolution: 2560 × 1440 → 1280 × 720`; Apply troca o picker e grava o `bbport.ini`.

- [ ] **Step 7: Commit**

```bash
git add launcher/App/RecommendationView.swift launcher/App/LauncherModel.swift launcher/App/LauncherView.swift
git commit -m "launcher: Recommended Settings sheet, applied at first start and offered on a different Mac"
```

---

### Task 6: documentação

**Files:**
- Create: `docs/DESIGN_RECOMMENDED_SETTINGS.md`
- Modify: `docs/MACOS_BACKLOG.md` (seção `## 3. Mac GUI`)
- Modify: `docs/superpowers/plans/2026-12-07-supermedo-port-checklist.md` (nova seção no fim)

**Interfaces:** nenhuma de código.

- [ ] **Step 1: Escreva `docs/DESIGN_RECOMMENDED_SETTINGS.md`**

```markdown
# Recommended settings

The launcher picks the output resolution, upscaler, quality level and frame rate cap for the Mac it
runs on (`launcher/Model/MacHardware.swift`, `launcher/Model/Recommendation.swift`). The PC port
does the same from GPU score tables (`bloodborne_pc/launcher/bbport_hardware.py`); Macs have one GPU
family, so here one formula with a calibration constant replaces the tables.

## When

- First start (no `bbport.ini`): applied without asking.
- "Recommended Settings…" (Display section): a sheet with the Mac, the profile and every change; Apply.
- `launch.conf` `BB_HARDWARE` (chip|GPU cores|GB) differs from this Mac: the sheet asks ("Keep My
  Settings" remembers this Mac). Settings from before this feature: the Mac is recorded, no question.

## The formula

- Capacity (rendered megapixels × FPS): GPU cores × generation factor × 2.1, or measured: the
  benchmark's throughput pass (1920 × 1080 native, uncapped) average FPS × 2.0736, from the newest
  run on the same chip, core count and memory without extra BB_ variables.
- Generation factors (M1 = 1): M2 1.15, M3 1.35, M4 1.5, M5 1.8; newer chips use the newest factor.
  Without a core count: base 8, Pro 14, Max 30, Ultra 60.
- Budget = capacity × 0.85 / cap. For 60 FPS, then 30: the largest render (outputs of the in-game
  list, quality levels Native AA to Performance, at least 480 lines) within the budget; ties go to the
  wider output. Native AA = upscaler off; the others use MetalFX (temporal).
- Limits: output no larger than the main display; at most 1080p with 24 GB or less, 720p with 8 GB
  or less (docs/FINDINGS.md "16 GB Macs"). Nothing fits: 720p MetalFX Quality at 30, with a warning.

## What it changes

Output, upscaler, quality, frame rate cap, ultrawide off, fixed game timing, texture compression on.
Effects, controls, full screen, live resolution, field of view, cheats and mods stay the player's.

## Calibration

The constants are provisional: 2.1 comes from the M4 Max (1080p native ~62 FPS, 2026-10-13) and the
generation factors from Apple's published GPU gains. Each measured Mac goes into docs/FINDINGS.md
("Recommended settings calibration"); adjust `generationFactors` (and the test table in
`launcher/Tests/main.swift`) when a measured capacity is more than 25% from the estimate.
```

- [ ] **Step 2: Backlog**

Em `docs/MACOS_BACKLOG.md`, no fim da seção `## 3. Mac GUI`, acrescente:

```markdown
- **Recommended settings, effects** (2026-12-07): the recommendation only sets resolution, upscaler,
  quality and cap (docs/DESIGN_RECOMMENDED_SETTINGS.md). Measure each effect's GPU cost (SSAO, DOF,
  motion blur, dynamic shadows) with the benchmark on a base chip, then let the lowest profiles turn
  the expensive ones off. Also: calibrate the generation factors on an M1/M2/M3 base and Pro.
```

- [ ] **Step 3: Checklist**

No fim de `docs/superpowers/plans/2026-12-07-supermedo-port-checklist.md`, acrescente:

```markdown
## Fase 6: configurações recomendadas

- [ ] Primeira execução com `out/macdata-rec` vazio: o `bbport.ini` recebe o perfil e o `launch.conf` recebe `BB_HARDWARE` (plano, Task 5, Step 5).
- [ ] "Recommended Settings…" lista as mudanças e Apply as grava (Task 5, Step 6).
- [ ] `BB_HARDWARE` de outro Mac: aparece a folha "This Mac Is Different"; "Keep My Settings" não pergunta de novo.
- [ ] Calibração no M5 (Task 7): FPS medido × 2,0736 comparado com a estimativa de 30,24, registrado no FINDINGS.
- [ ] Jogar 10 minutos com o perfil recomendado: FPS segura o limite nas ruas de Yharnam Central (anote o mínimo).
```

- [ ] **Step 4: Commit**

```bash
git add docs/DESIGN_RECOMMENDED_SETTINGS.md docs/MACOS_BACKLOG.md docs/superpowers/plans/2026-12-07-supermedo-port-checklist.md
git commit -m "docs: recommended settings design, backlog and checklist"
```

---

### Task 7: calibração (precisa do usuário no Mac)

**Por que mudou (revisão final, 2026-12-07):** a constante 2,1 foi ancorada numa medição antiga do M4 Max: 1080p nativo a ~62 FPS em 2026-10-13. Os builds atuais rodam o mesmo trecho parado, sem limite, a ~124 FPS. O limite agora é a CPU do jogo, com a GPU em ~6,8 ms por frame (FINDINGS, "Standing uncapped at 1080p"). Por isso a estimativa sai cerca de 2x baixa para Pro, Max e Ultra. Corrigir isso só mexendo no fator do M5 esconderia o erro dentro de um único chip. Além disso, ainda não sabemos se o custo cresce só com os pixels: o M4 Max foi de 6,1 ms a 1080p para 7,39 ms a 1440p, o que sugere uma parte fixa grande. A calibração precisa responder às duas perguntas.

**Files:**
- Modify: `docs/FINDINGS.md` (nova seção no fim, "Recommended settings calibration")
- Modify (só se as medições pedirem): `launcher/Model/Recommendation.swift` (`megapixelFPSPerCore`, `generationFactors`, e talvez o modelo de custo), `launcher/Tests/main.swift` (a tabela da Task 2), `docs/DESIGN_RECOMMENDED_SETTINGS.md`, este plano (a tabela da Task 2 e o resultado esperado da Task 5, Step 5)

**Interfaces:**
- Consumes: `Recommendation.estimatedCapacity`, `Recommendation.measuredCapacity(throughputFPS:)`, `BenchmarkSummary.throughputFPS`.
- Produces: constantes calibradas e a entrada no FINDINGS.

- [ ] **Step 1: Meça o M5 sem limite de FPS, em duas resoluções**

As duas passadas usam um jogo de teste (`BB_DATA_DIR=$PWD/out/macdata`): janela, upscaler Off, `show_fps=1`, 30 s parado no ponto de respawn da cidade. A primeira é em 1920×1080, a segunda em 1280×720.

O painel do Air é de 60 Hz, então `fps_cap=120` **não** tira o limite. Use as mesmas variáveis do benchmark (`launcher/Model/Benchmark.swift`): `BB_FPS_LIMIT=0 BB_VBLANK_HZ=480 BB_PRESENT_MODE=Immediate`. Com `BB_FRAME_STATS=1`, anote o FPS médio e o tempo de GPU por frame de cada passada.

Se o botão "Benchmark…" funcionar neste build, rode-o também. A passada throughput dele já é 1080p nativo sem limite. Leia o resultado assim:

```bash
run=$(ls -d ~/Library/Logs/Bloodborne/Benchmarks/*/ | sort | tail -1)
python3 -c "import json,sys; s=json.load(open(sys.argv[1]+'summary.json')); print(s['system']['chip'], s['system']['gpuCores'], s['system']['memoryGB']); [print(p['pass'], p['ok'], p['frames']['averageFPS'] if p.get('frames') else None, p['frames']['gpuMsPerFrame'] if p.get('frames') else None) for p in s['passes']]" "$run"
```

- [ ] **Step 2: Decida o modelo de custo**

Dois pontos de GPU, (2,07 MP, t1080) e (0,92 MP, t720), dão `t = a + b·MP`. Se `a` passar de 30% de t1080, o modelo "só pixels" promete demais para renders pequenos.

Nesse caso, troque o orçamento por `maxPixels = (1000/cap × 0.85 − a) / b`, com `a` e `b` por núcleo-equivalente. Isso implica um novo teste e novas linhas na tabela, e mudar a fórmula exige perguntar ao usuário antes.

Se `a` ficar baixo, mantenha o modelo atual.

- [ ] **Step 3: Reancore a constante e confira o fator do M5**

1. Reancore `megapixelFPSPerCore` com o M4 Max atual. Use o tempo de GPU, não o FPS, porque a 1080p o limite é a CPU: `1000 / gpuMs × 2,0736 ÷ (40 × 1,5)`. Com os ~6,8 ms do FINDINGS dá cerca de 5,1. Se o dono do repo rodar o benchmark de novo no M4 Max, use o número novo.
2. Com a constante nova, a estimativa do M5 é `8 × 1,8 × constante`. Compare-a com a capacidade medida no Step 1 (`1000 / gpuMs1080 × 2,0736`). Só se a diferença passar de 25%, ajuste `generationFactors[5]` para `medido ÷ (8 × constante)`.
3. Recalcule a tabela da Task 2 com a fórmula do cabeçalho da Task 2 e atualize o teste, esta tabela e o resultado esperado da Task 5, Step 5.

Run: `bash scripts/macos/build_launcher.sh --test`
Expected: `PASS: launcher model (...)`.

- [ ] **Step 4: Confira em jogo**

Jogue 10 minutos em Yharnam Central com o perfil recomendado do M5, com o limite de FPS ligado e `BB_FRAME_STATS=1`. Anote o FPS mínimo e o médio. Se não segurar 60, reduza `safety` ou revise o Step 2.

- [ ] **Step 5: Registre no FINDINGS**

No fim de `docs/FINDINGS.md`, troque os colchetes pelos números medidos:

```markdown
## 2026-12-XX: recommended settings calibration, Apple M5 (8-core GPU, 16 GB, macOS 27.2)

Method: city respawn spot, 30 s, uncapped (BB_FPS_LIMIT=0 BB_VBLANK_HZ=480 BB_PRESENT_MODE=Immediate), window.
1920x1080 native: [N] FPS, GPU [N] ms. 1280x720 native: [N] FPS, GPU [N] ms. Fixed part a = [N] ms ([N]% of 1080p).
M4 Max anchor: GPU [6.8] ms at 1080p native → megapixelFPSPerCore [N] (was 2.1, from 2026-10-13).
Generation factor for M5: [kept 1.8 | changed to X]. Cost model: [pixels only | a + b·MP].
Recommended profile now: [summary line]. Ten minutes in Central Yharnam with it: [min/avg FPS].
```

- [ ] **Step 6: Commit**

```bash
git add docs/FINDINGS.md launcher/Model/Recommendation.swift launcher/Tests/main.swift docs/DESIGN_RECOMMENDED_SETTINGS.md docs/superpowers/plans/2026-12-07-recommended-settings.md
git commit -m "launcher: calibrate the recommended settings (M4 Max anchor, M5 measured; FINDINGS)"
```

---

## Fora do escopo (de propósito)

- Desligar efeitos por perfil: ainda não há medição do custo de cada efeito (backlog, Task 6).
- Ultrawide e 16:10 recomendados: a recomendação sempre sugere 16:9, e o jogador volta para o 16:10 se quiser.
- `live_resolution`, FSR 3 e MetalFX Spatial: o MetalFX temporal foi o melhor em movimento nos testes da #90.
- Tabelas por modelo de Mac no estilo do PC: só fazem sentido com medições de vários Macs. A fórmula cobre o resto até lá.
