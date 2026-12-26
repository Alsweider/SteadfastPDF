/* SteadfastPDF | Abendwind. License: GPLv3 */
#include "BridgeAnimation.h"

// ImageSource callbacks borrow the handle. GPUI holds its own reference
// while drawing, so a frame can be replaced without editing its pixels.
struct BridgeView {
    BridgeAnimation animation;
    gp::RenderImage* image = nullptr;

    void Reset() {
        if (image) {
            gp::RenderImageRelease(image);
            image = nullptr;
        }
        animation.Reset();
    }

    static gp::ImageLoadState Load(gp::PaintApp* pa, void* user, gp::RenderImage** out) {
        auto* view = (BridgeView*)user;
        auto& a = view->animation;
        if (!view->image && a.pixels) {
            view->image = gp::RenderImageFromBgra(pa, (u8*)a.pixels, a.width, a.height);
        }
        *out = view->image;
        return *out ? gp::ImageLoadState::Ready : gp::ImageLoadState::Failed;
    }

    gp::El* Build(gp::Ctx* cx, int dx, bool extended) {
        gp::WinSize ws = gp::WindowSize(cx->win);
        float scale = ws.dipW > 0 ? (float)ws.pxW / ws.dipW : 1.f;
        if (animation.Update((int)(dx * scale + 0.5f), extended) && image) {
            gp::RenderImageRelease(image);
            image = nullptr;
        }
        if (extended && animation.Running()) {
            double dueMs = (animation.frame + 1) * (1000.0 / 24) - TimeSinceInMs(animation.started);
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
