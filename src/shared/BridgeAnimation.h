/* SteadfastPDF | Abendwind. License: GPLv3 */

#include "BridgeScene.h"

// One player per visible surface. Playback is driven by elapsed time, not
// paint count. A slow machine can skip frames without delaying installation.
struct BridgeAnimation {
    unsigned* background = nullptr;
    unsigned* pixels = nullptr;
    Burg::Scene scene;
    TimeStamp started{};
    int width = 0;
    int height = 0;
    int frame = -1;
    bool extended = false;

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
    }

    int LastFrame() const { return extended ? 168 : 63; }
    bool Running() const { return frame >= 0 && frame < LastFrame(); }

    int FrameAt(double elapsed) const {
        if (elapsed >= (extended ? 7000 : 4200)) {
            return LastFrame();
        }
        return (int)(elapsed * (extended ? 24 : 15) / 1000.0);
    }

    bool Due() const { return Running() && FrameAt(TimeSinceInMs(started)) > frame; }

    // Fit a 9:4 scene inside the available client area.
    static int FitWidth(int dx, int dy) { return Burg::hi(1, Burg::lo(dx / 9, dy / 4)) * 9; }

    bool Update(int targetWidth, bool full) {
        int dx = limitValue(targetWidth / 9, 10, full ? 160 : 100) * 9;
        if (width != dx || extended != full) {
            // Resizing or moving between monitors must not restart playback.
            bool resume = frame >= 0 && extended == full;
            int previous = frame;
            Reset();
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
                return DrawFrame(Burg::hi(previous, FrameAt(TimeSinceInMs(started))));
            }
            started = TimeGet();
        }
        return DrawFrame(frame < 0 ? 0 : FrameAt(TimeSinceInMs(started)));
    }

    bool DrawFrame(int next) {
        if (!background || next <= frame || next > LastFrame()) {
            return false;
        }
        frame = next;
        scene.draw(pixels, (double)frame / LastFrame());
        if (!Running()) {
            scene = {};
            free(background);
            background = nullptr;
        }
        return true;
    }
};
