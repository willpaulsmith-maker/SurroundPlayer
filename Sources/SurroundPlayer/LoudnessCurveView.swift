// The loudness filter's frequency response, drawn under the sliders in Settings ▸ Loudness. The
// curve comes from the engine itself (pc_loudness_curve: the fitted biquads plus the preamp), so it
// shows exactly what the filter does with the current settings. Redrawn on every change.
import SwiftUI
import PlayerCore

struct LoudnessCurveView: View {
    let settings: LoudnessSettings
    var volumeDb: Float = 0       // the followed volume, when Follow the volume is on
    private static let n = 160
    private static let ticks: [Double] = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]

    private var curve: (f: [Double], g: [Double])? {
        var l = settings.engine(volumeDb: volumeDb)
        l.enabled = 1   // as if switched on, so the sliders' effect shows while it's off (drawn as a preview)
        var f = [Double](repeating: 0, count: Self.n), g = [Double](repeating: 0, count: Self.n)
        let got = f.withUnsafeMutableBufferPointer { fp in
            g.withUnsafeMutableBufferPointer { gp in
                pc_loudness_curve(&l, 48000, Int32(Self.n), fp.baseAddress, gp.baseAddress)
            }
        }
        return got == Int32(Self.n) ? (f, g) : nil
    }

    /// The Vinyl feel's tone (pc_vinyl_curve), drawn dashed beside the loudness curve when it's on.
    private var vinylCurve: (f: [Double], g: [Double])? {
        guard settings.vinyl else { return nil }
        var l = settings.engine(volumeDb: volumeDb)
        var f = [Double](repeating: 0, count: Self.n), g = [Double](repeating: 0, count: Self.n)
        let got = f.withUnsafeMutableBufferPointer { fp in
            g.withUnsafeMutableBufferPointer { gp in
                pc_vinyl_curve(&l, 48000, Int32(Self.n), fp.baseAddress, gp.baseAddress)
            }
        }
        return got == Int32(Self.n) ? (f, g) : nil
    }

    var body: some View {
        let c = curve
        let v = vinylCurve
        let on = settings.enabled
        Canvas { ctx, size in
            var lo = -6.0, hi = 6.0
            if let c { lo = min(lo, c.g.min() ?? 0); hi = max(hi, c.g.max() ?? 0) }
            if let v { lo = min(lo, v.g.min() ?? 0); hi = max(hi, v.g.max() ?? 0) }
            lo = (lo / 5).rounded(.down) * 5
            hi = (hi / 5).rounded(.up) * 5
            let left = 36.0, right = 6.0, top = 6.0, bottom = 20.0
            let pw = size.width - left - right, ph = size.height - top - bottom
            guard pw > 40, ph > 40 else { return }
            func x(_ f: Double) -> Double { left + pw * log(f / 20) / log(1000) }
            func y(_ db: Double) -> Double { top + ph * (hi - db) / (hi - lo) }
            let grid = GraphicsContext.Shading.color(.secondary.opacity(0.25))
            func rule(_ a: CGPoint, _ b: CGPoint) {
                var p = Path(); p.move(to: a); p.addLine(to: b)
                ctx.stroke(p, with: grid, lineWidth: 1)
            }
            let step = hi - lo > 30 ? 10.0 : 5.0
            var db = lo
            while db <= hi + 0.01 {
                rule(CGPoint(x: left, y: y(db)), CGPoint(x: left + pw, y: y(db)))
                ctx.draw(Text(db > 0 ? "+\(Int(db))" : "\(Int(db))").font(.caption2).foregroundColor(.secondary),
                         at: CGPoint(x: left - 4, y: y(db)), anchor: .trailing)
                db += step
            }
            for f in Self.ticks {
                rule(CGPoint(x: x(f), y: top), CGPoint(x: x(f), y: top + ph))
                if [20.0, 100, 1000, 10000, 20000].contains(f) {
                    let anchor: UnitPoint = f == 20 ? .topLeading : f == 20000 ? .topTrailing : .top
                    ctx.draw(Text(f >= 1000 ? "\(Int(f / 1000))k" : "\(Int(f))").font(.caption2).foregroundColor(.secondary),
                             at: CGPoint(x: x(f), y: top + ph + 3), anchor: anchor)
                }
            }
            var zero = Path(); zero.move(to: CGPoint(x: left, y: y(0))); zero.addLine(to: CGPoint(x: left + pw, y: y(0)))
            ctx.stroke(zero, with: .color(.secondary), style: StrokeStyle(lineWidth: 1, dash: [3, 3]))
            guard let c else {
                ctx.draw(Text("Curve unavailable (the engine returned nothing)").font(.caption2).foregroundColor(.secondary),
                         at: CGPoint(x: left + pw / 2, y: y(0) - 4), anchor: .bottom)
                return
            }
            var p = Path()
            for i in 0..<Self.n {
                let pt = CGPoint(x: x(c.f[i]), y: y(c.g[i]))
                if i == 0 { p.move(to: pt) } else { p.addLine(to: pt) }
            }
            ctx.stroke(p, with: .color(on ? .accentColor : .secondary), style: StrokeStyle(lineWidth: 2, lineJoin: .round, dash: on ? [] : [2, 2]))
            ctx.draw(Text(on ? "dB, as the filter runs now" : "Off: a preview. Turn on Loudness compensation to apply it").font(.caption2).foregroundColor(.secondary),
                     at: CGPoint(x: left + pw - 2, y: top), anchor: .topTrailing)
            if let v {
                var vp = Path()
                for i in 0..<Self.n {
                    let pt = CGPoint(x: x(v.f[i]), y: y(v.g[i]))
                    if i == 0 { vp.move(to: pt) } else { vp.addLine(to: pt) }
                }
                ctx.stroke(vp, with: .color(.orange), style: StrokeStyle(lineWidth: 1.5, lineJoin: .round, dash: [4, 2]))
                ctx.draw(Text("- - Vinyl feel tone").font(.caption2).foregroundColor(.orange),
                         at: CGPoint(x: left + pw - 2, y: top + 13), anchor: .topTrailing)
            }
        }
        .frame(height: 150)
        .accessibilityLabel("Loudness filter frequency response")
    }
}
