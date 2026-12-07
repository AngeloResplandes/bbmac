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
        case .estimated:
            model.benchmarkProblem != nil
                ? "Estimated for this chip."
                : "Estimated for this chip. Run Benchmark… for a recommendation measured on this Mac."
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
