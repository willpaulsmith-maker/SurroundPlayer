// ISO 226 loudness compensation settings (Sources/PlayerCore/pc_loudness.c): the replacement for the old
// bass/treble tone controls. Quiet sound loses bass, and treble to a lesser extent, to the ear;
// given how loud you are listening and the level the material was balanced at, the filter puts
// back what is missing. Kept apart from the upmix presets so it survives mode changes.
import Foundation
import PlayerCore

struct LoudnessSettings: Equatable {
    var enabled = false
    var listenDb = 60           // 10...120 dB SPL: how loud it is at your ears
    var refDb = 83              // 10...120 dB SPL: no correction at this level (cinema reference)
    var strengthPct = 100       // 0...100
    var limitDb = 15            // 3...30: the largest boost or cut anywhere
    var extrapolate = true      // go beyond the standard's 20...90 phon range
    var keepLevel = true        // no headroom cut: peaks go through a limiter instead

    var engine: PCLoudness {
        PCLoudness(enabled: enabled ? 1 : 0, listen_db: Int32(listenDb), ref_db: Int32(refDb),
                   strength_pct: Int32(strengthPct), limit_db: Int32(limitDb),
                   extrapolate: extrapolate ? 1 : 0, keep_level: keepLevel ? 1 : 0)
    }

    static func load(_ d: UserDefaults) -> LoudnessSettings {
        var s = LoudnessSettings()
        s.enabled = d.object(forKey: "loudnessEnabled") as? Bool ?? s.enabled
        s.listenDb = d.object(forKey: "loudnessListenDb") as? Int ?? s.listenDb
        s.refDb = d.object(forKey: "loudnessRefDb") as? Int ?? s.refDb
        s.strengthPct = d.object(forKey: "loudnessStrengthPct") as? Int ?? s.strengthPct
        s.limitDb = d.object(forKey: "loudnessLimitDb") as? Int ?? s.limitDb
        s.extrapolate = d.object(forKey: "loudnessExtrapolate") as? Bool ?? s.extrapolate
        s.keepLevel = d.object(forKey: "loudnessKeepLevel") as? Bool ?? s.keepLevel
        return s
    }

    func save(_ d: UserDefaults) {
        d.set(enabled, forKey: "loudnessEnabled")
        d.set(listenDb, forKey: "loudnessListenDb")
        d.set(refDb, forKey: "loudnessRefDb")
        d.set(strengthPct, forKey: "loudnessStrengthPct")
        d.set(limitDb, forKey: "loudnessLimitDb")
        d.set(extrapolate, forKey: "loudnessExtrapolate")
        d.set(keepLevel, forKey: "loudnessKeepLevel")
    }
}
