/* SteadfastPDF | Abendwind. License: GPLv3 */
#include "BridgeAnimation.h"

// ImageSource callbacks borrow the handle. GPUI holds its own reference
// while drawing, so a frame can be replaced without editing its pixels.
struct BridgeView {
    BridgeAnimation animation;
    bool dirty = false;
    gp::RenderImage* image = nullptr;

    void Reset() {
        if (image) {
            gp::RenderImageRelease(image);
            image = nullptr;
        }
        dirty = false;
        animation.Reset();
    }

    static gp::ImageLoadState Load(gp::PaintApp* pa, void* user, gp::RenderImage** out) {
        auto* view = (BridgeView*)user;
        auto& a = view->animation;
        if (view->dirty && a.pixels) {
            // Keep the last complete frame until its replacement is available.
            auto* next = gp::RenderImageFromBgra(pa, (u8*)a.pixels, a.width, a.height);
            if (next) {
                if (view->image) {
                    gp::RenderImageRelease(view->image);
                }
                view->image = next;
                view->dirty = false;
            }
        }
        *out = view->image;
        return *out ? gp::ImageLoadState::Ready : gp::ImageLoadState::Failed;
    }

    gp::El* Build(gp::Ctx* cx, int dx, bool extended) {
        gp::WinSize ws = gp::WindowSize(cx->win);
        float scale = ws.dipW > 0 ? (float)ws.pxW / ws.dipW : 1.f;
        if (extended) {
            animation.SetPaused(gp::AppIsMinimized(cx->win));
        }
        if (animation.Update((int)(dx * scale + 0.5f), extended)) {
            dirty = true;
        }
        if (extended && animation.Running() && !animation.paused) {
            double dueMs = animation.DelayMs();
            if (dueMs > 0) {
                gp::WindowRequestAnimationFrameAt(cx->win, gp::TimeNow() + dueMs / 1000.0);
            } else {
                gp::WindowRequestAnimationFrame(cx->win);
            }
        }
        auto src = gp::ImageSource::FromCustom(Load, this);
        return gp::ImageEl(cx->a, src, GStrL("SteadfastPDF"))->W((float)dx)->H((float)(dx * 4 / 9))->Shrink0();
    }
};
