/* SteadfastPDF | Abendwind. License: GPLv3 */

#include "BridgeScene.h"

// One player per visible surface. Playback follows elapsed time, not paint count.
struct BridgeAnimation {
    static constexpr int kInstallLastFrame = 63;
    unsigned* background = nullptr;
    unsigned* pixels = nullptr;
    Burg::Scene scene;
    TimeStamp started{};
    int width = 0;
    int height = 0;
    long long frame = -1;
    bool extended = false;
    bool paused = false;
    double pausedMs = 0;

    BridgeAnimation() = default;
    BridgeAnimation(const BridgeAnimation&) = delete;
    BridgeAnimation& operator=(const BridgeAnimation&) = delete;
    ~BridgeAnimation() { Reset(); }

    void Reset() {
        free(background);
        free(pixels);
        background = nullptr;
        pixels = nullptr;
        scene = {};
        frame = -1;
        width = height = 0;
        paused = false;
        pausedMs = 0;
    }

    bool Running() const { return frame >= 0 && (extended || frame < kInstallLastFrame); }
    int Fps() const { return extended ? 24 : 15; }
    long long FrameAt(double elapsed) const {
        if (!extended && elapsed >= 4200) {
            return kInstallLastFrame;
        }
        return (long long)(elapsed * Fps() / 1000.0);
    }

    // Only the visible intervals count towards playback. The same subtraction
    // converts a pause offset to a frozen position and back on resume.
    void SetPaused(bool value) {
        if (paused != value && Running()) {
            pausedMs = TimeSinceInMs(started) - pausedMs;
            paused = value;
        }
    }

    double ElapsedMs() const { return paused ? pausedMs : TimeSinceInMs(started) - pausedMs; }
    double DelayMs() const { return (frame + 1) * (1000.0 / Fps()) - ElapsedMs(); }
    bool Due() const { return !paused && Running() && FrameAt(ElapsedMs()) > frame; }

    // Fit a 9:4 scene inside the available client area.
    static int FitWidth(int dx, int dy) { return Burg::hi(1, Burg::lo(dx / 9, dy / 4)) * 9; }

    bool Update(int targetWidth, bool full) {
        int dx = limitValue(targetWidth / 9, 10, full ? 160 : 100) * 9;
        if (width == dx && extended == full) {
            return Running() && !paused && DrawFrame(FrameAt(ElapsedMs()));
        }
        // Keep the clock and the entire itinerary when resizing or changing DPI.
        bool resume = frame >= 0 && extended == full;
        auto previous = frame;
        auto journey = scene.journey;
        if (!resume) {
            Reset();
            started = TimeGet();
        } else {
            free(pixels);
            free(background);
            frame = -1;
        }
        extended = full;
        width = dx;
        height = dx * 4 / 9;
        int n = width * height;
        pixels = AllocArray<unsigned>(n);
        background = AllocArray<unsigned>(n);
        if (!pixels || !background) {
            Reset();
            return false;
        }
        scene = Burg::Scene(width, extended, background);
        if (resume) {
            scene.journey = journey;
            return DrawFrame(Burg::hi(previous, FrameAt(ElapsedMs())));
        }
        if (full) {
            // Vary the route per opening without consuming the app's random sequence.
            auto ticks = (unsigned long long)(TimeSinceInMs({}) * 1000.);
            scene.journey = Burg::Journey((unsigned)ticks);
        }
        return DrawFrame(0);
    }

    bool DrawFrame(long long next) {
        if (!background || next <= frame || (!extended && next > kInstallLastFrame)) {
            return false;
        }
        frame = next;
        scene.drawRetained(pixels, (double)frame / Fps());
        if (!Running()) {
            scene = {};
            free(background);
            background = nullptr;
        }
        return true;
    }
};
