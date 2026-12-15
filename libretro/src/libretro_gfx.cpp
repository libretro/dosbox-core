#include "libretro_gfx.h"
#include "dosbox.h"
#include "emu_thread.h"
#include "libretro-vkbd.h"
#include "libretro.h"
#include "libretro_dosbox.h"
#include "log.h"
#include "vga.h"
#include "video.h"
#include <algorithm>
#include <cstring>

namespace gfx {

std::array<std::vector<Bit8u>, 2> framebuffers;
std::vector<Bit8u>* frontbuffer = &framebuffers[0];
static std::vector<Bit8u>* backbuffer = &framebuffers[1];
bool frontbuffer_uploaded = false;
Bitu width;
Bitu height;
Bitu pitch;
float aspect_ratio = 0;
unsigned pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;
static GFX_CallBack_t dosbox_cb = nullptr;
bool fixed_4_3 = false;
bool layout_requested = false;
bool layout_changed = false;
// The picture as DOSBox draws it, and where it starts in the output frame
static Bitu src_width = 0;
Bitu src_height = 0;
static double src_aspect_ratio = 0;
static Bitu src_offset = 0;
#ifdef WITH_PINHACK
bool request_VGA_SetupDrawing = false;
#endif

} // namespace gfx

auto GFX_GetBestMode(const Bitu /*flags*/) -> Bitu
{
    return GFX_CAN_32 | GFX_RGBONLY;
}

auto GFX_GetRGB(const Bit8u red, const Bit8u green, const Bit8u blue) -> Bitu
{
    return (red << 16) | (green << 8) | (blue << 0);
}

// The output frame for the picture DOSBox draws: the picture itself, or with
// "Fixed 4:3 frame" on, the picture centered in a frame that is 4:3 when shown
// at the picture's own aspect ratio, black bars above and below a wider
// picture (or left and right of a narrower one), so the frontend is always
// given the same aspect ratio (realnc/dosbox-core#56).
static void layout_frame()
{
    using namespace gfx;
    constexpr double four_thirds = 4.0 / 3.0;

    Bitu out_width = src_width;
    Bitu out_height = src_height;
    double out_aspect = src_aspect_ratio;
    Bitu x = 0;
    Bitu y = 0;
    if (fixed_4_3 && src_width && src_height && src_aspect_ratio > 0) {
        if (src_aspect_ratio > four_thirds + 0.001) {
            const auto h = static_cast<Bitu>(src_height * src_aspect_ratio / four_thirds + 0.5);
            if (h <= max_height) {
                out_height = h;
                y = (h - src_height) / 2;
                out_aspect = four_thirds;
            }
        } else if (src_aspect_ratio < four_thirds - 0.001) {
            const auto w = static_cast<Bitu>(src_width * four_thirds / src_aspect_ratio + 0.5);
            if (w <= max_width) {
                out_width = w;
                x = (w - src_width) / 2;
                out_aspect = four_thirds;
            }
        } else {
            out_aspect = four_thirds;
        }
    }

    width = out_width;
    height = out_height;
    pitch = out_width * 4;
    aspect_ratio = out_aspect;
    src_offset = y * pitch + x * 4;

    const auto fb_size = width * height * 4;
    if (fb_size > framebuffers[0].size()) {
        retro::logDebug("Increasing max framebuffer size to {}x{}", width, height);
        for (auto& buf : framebuffers) {
            buf.resize(fb_size);
        }
    }
    for (auto& buf : framebuffers) {
        std::fill(buf.begin(), buf.end(), 0);
    }
}

auto GFX_SetSize(
    const Bitu width, const Bitu height, const Bitu /*flags*/, const double scalex,
    const double scaley, const GFX_CallBack_t cb) -> Bitu
{
    gfx::dosbox_cb = cb;
    gfx::src_width = width;
    gfx::src_height = height;
    gfx::src_aspect_ratio = (width * scalex) / (height * scaley);

    if (width > gfx::max_width || height > gfx::max_height) {
        gfx::width = width;
        gfx::height = height;
        gfx::pitch = width * 4;
        gfx::aspect_ratio = gfx::src_aspect_ratio;
        return 0;
    }

    gfx::layout_requested = false;
    layout_frame();
    switchThread(ThreadSwitchReason::VideoModeChange);
    return GFX_GetBestMode(0);
}

auto GFX_StartUpdate(Bit8u*& pixels, Bitu& pitch) -> bool
{
    // "Fixed 4:3 frame" changed: the new frame takes effect here, between two
    // frames DOSBox draws, and retro_run then tells the frontend
    if (gfx::layout_requested && gfx::src_width) {
        gfx::layout_requested = false;
        layout_frame();
        gfx::layout_changed = true;
    }
    pixels = (run_synced ? gfx::framebuffers[0].data() : gfx::backbuffer->data()) + gfx::src_offset;
    pitch = gfx::pitch;
    return true;
}

void GFX_EndUpdate(const Bit16u* const changedLines)
{
    if (retro_vkbd) {
        gfx::frontbuffer_uploaded = false;
        gfx::dosbox_cb(GFX_CallBackRedraw);

        if (!run_synced) {
            std::swap(gfx::frontbuffer, gfx::backbuffer);
        }
        return;
    }

#ifdef WITH_PINHACK
    if (gfx::request_VGA_SetupDrawing) {
        gfx::request_VGA_SetupDrawing = false;
        VGA_SetupDrawing(0);
    }
#endif

    if (run_synced) {
        gfx::frontbuffer_uploaded = !changedLines;
    } else if (gfx::frontbuffer_uploaded && changedLines) {
        std::swap(gfx::frontbuffer, gfx::backbuffer);
        gfx::frontbuffer_uploaded = false;
        // Tell dosbox to draw the next frame completely, not just the scanlines that changed.
        gfx::dosbox_cb(GFX_CallBackRedraw);
    }
}

// Stubs
void GFX_SetTitle(Bit32s /*cycles*/, int /*frameskip*/, bool /*paused*/)
{ }

void GFX_Events()
{ }

void GFX_SetPalette(Bitu /*start*/, Bitu /*count*/, GFX_PalEntry* /*entries*/)
{ }

auto GFX_LazyFullscreenRequested() -> bool
{
    return false;
}

void GFX_TearDown()
{ }

auto GFX_IsFullscreen() -> bool
{
    return false;
}

void GFX_UpdateSDLCaptureState()
{ }

void GFX_RestoreMode()
{ }

void GFX_SwitchLazyFullscreen(bool /*lazy*/)
{ }

void GFX_SwitchFullscreenNoReset()
{ }

void GFX_SetShader(const char* /*src*/)
{ }
