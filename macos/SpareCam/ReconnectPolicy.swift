import Foundation

/// Backoff for desktop auto-reconnect after an unintentional drop.
enum ReconnectPolicy {
    static let minDelayMs = 1_000
    static let maxDelayMs = 5_000

    /// Attempt 1 → 1s, 2 → 2s, 3 → 4s, then capped at 5s.
    static func delayMs(_ attempt: Int) -> Int {
        let n = max(1, attempt)
        let shift = min(n - 1, 16)
        let delay = Int64(minDelayMs) << shift
        return Int(min(delay, Int64(maxDelayMs)))
    }

    static func statusText(_ attempt: Int) -> String {
        "Reconnecting… attempt \(max(1, attempt))"
    }
}
