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
    // 2026-12-14, from the ISO 226 Loudness APO
    var trebleMode = 0          // above 12.5 kHz: 0 fade to flat, 1 hold, 2 continue the slope (up to the bass boost)
    var followVolume = false    // unused in the Player (no volume control)
    var vinyl = false           // the Vinyl feel stage
    var vinylAmountPct = 100    // 0...300
    var vinylMonoHz = 150       // < 40 = off
    var vinylWarmthPct = 30     // 0...300
    var vinylNoisePct = 0       // 0...100
    var vinylWowPct = 0         // 0...100
    var preGainDb = 0           // -12...0: pre-gain (headroom) before everything (pc_player_set_pregain; not in PCLoudness)

    /// The engine's settings, with the followed volume (dB, 0 = full).
    func engine(volumeDb: Float = 0) -> PCLoudness {
        var l = PCLoudness()
        l.enabled = enabled ? 1 : 0
        l.listen_db = Int32(listenDb)
        l.ref_db = Int32(refDb)
        l.strength_pct = Int32(strengthPct)
        l.limit_db = Int32(limitDb)
        l.extrapolate = extrapolate ? 1 : 0
        l.keep_level = keepLevel ? 1 : 0
        l.treble_mode = Int32(trebleMode)
        l.follow_volume = followVolume ? 1 : 0
        l.volume_db = volumeDb
        l.vinyl = vinyl ? 1 : 0
        l.vinyl_amount_pct = Int32(vinylAmountPct)
        l.vinyl_mono_hz = Int32(vinylMonoHz)
        l.vinyl_warmth_pct = Int32(vinylWarmthPct)
        l.vinyl_noise_pct = Int32(vinylNoisePct)
        l.vinyl_wow_pct = Int32(vinylWowPct)
        return l
    }
    var engine: PCLoudness { engine() }

    static func load(_ d: UserDefaults) -> LoudnessSettings {
        var s = LoudnessSettings()
        s.enabled = d.object(forKey: "loudnessEnabled") as? Bool ?? s.enabled
        s.listenDb = d.object(forKey: "loudnessListenDb") as? Int ?? s.listenDb
        s.refDb = d.object(forKey: "loudnessRefDb") as? Int ?? s.refDb
        s.strengthPct = d.object(forKey: "loudnessStrengthPct") as? Int ?? s.strengthPct
        s.limitDb = d.object(forKey: "loudnessLimitDb") as? Int ?? s.limitDb
        s.extrapolate = d.object(forKey: "loudnessExtrapolate") as? Bool ?? s.extrapolate
        s.keepLevel = d.object(forKey: "loudnessKeepLevel") as? Bool ?? s.keepLevel
        s.trebleMode = d.object(forKey: "loudnessTrebleMode") as? Int ?? s.trebleMode
        s.followVolume = d.object(forKey: "loudnessFollowVolume") as? Bool ?? s.followVolume
        s.vinyl = d.object(forKey: "vinylEnabled") as? Bool ?? s.vinyl
        s.vinylAmountPct = d.object(forKey: "vinylAmountPct") as? Int ?? s.vinylAmountPct
        s.vinylMonoHz = d.object(forKey: "vinylMonoHz") as? Int ?? s.vinylMonoHz
        s.vinylWarmthPct = d.object(forKey: "vinylWarmthPct") as? Int ?? s.vinylWarmthPct
        s.vinylNoisePct = d.object(forKey: "vinylNoisePct") as? Int ?? s.vinylNoisePct
        s.vinylWowPct = d.object(forKey: "vinylWowPct") as? Int ?? s.vinylWowPct
        s.preGainDb = min(0, max(-12, d.object(forKey: "preGainDb") as? Int ?? s.preGainDb))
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
        d.set(trebleMode, forKey: "loudnessTrebleMode")
        d.set(followVolume, forKey: "loudnessFollowVolume")
        d.set(vinyl, forKey: "vinylEnabled")
        d.set(vinylAmountPct, forKey: "vinylAmountPct")
        d.set(vinylMonoHz, forKey: "vinylMonoHz")
        d.set(vinylWarmthPct, forKey: "vinylWarmthPct")
        d.set(vinylNoisePct, forKey: "vinylNoisePct")
        d.set(vinylWowPct, forKey: "vinylWowPct")
        d.set(preGainDb, forKey: "preGainDb")
    }
}
