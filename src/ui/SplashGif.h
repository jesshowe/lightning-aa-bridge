#pragma once
// Optional animated splash for the "waiting for the phone" screen. Loaded once from a GIF on disk
// (default /etc/aa-bridge/splash.gif) and decoded into RGBA frames via stb_image's GIF path. The GIF's
// size is checked BEFORE decoding and refused if it would blow up RAM (stb decodes every frame at once),
// and the whole load is exception-guarded, so a missing/huge/corrupt GIF can never crash the bridge -
// it just falls back to the built-in Android Auto placeholder. Frames are kept in stb's single contiguous
// buffer (no per-frame copy); the caller scales each one to cover the phone pane (ui::scaleCover).
#include <cstdint>
#include <string>
#include <vector>

namespace ui {

class SplashGif {
public:
    ~SplashGif();
    SplashGif() = default;
    SplashGif(const SplashGif&) = delete;             // owns a raw buffer; non-copyable
    SplashGif& operator=(const SplashGif&) = delete;

    // Returns true if at least one frame decoded within the size budget. Safe to call once at startup;
    // never throws.
    bool load(const std::string& path);
    bool loaded() const { return data_ != nullptr && z_ > 0; }
    int w() const { return w_; }
    int h() const { return h_; }
    int frameCount() const { return z_; }

    // RGBA (w()*h()*4) of the frame to show at wall-clock now_ms, looping. Pointer is owned by this
    // object and valid for its lifetime; nullptr if nothing is loaded.
    const uint8_t* frameAt(int64_t now_ms) const;

    // Looped frame index for a wall-clock time, and the RGBA of a specific frame. Used by the caller's
    // pre-render cache so the heavy scale+convert happens once per frame, not once per displayed tick.
    int indexAt(int64_t now_ms) const;
    const uint8_t* frameByIndex(int idx) const;
    // Milliseconds from now_ms until the next frame is due (>= 1).
    int msToNext(int64_t now_ms) const;
    // Frame idx scaled to cover the w*h pane at (x,y) of a W*H I420 picture, black elsewhere. out must hold W*H*3/2 bytes.
    // Thread-safe (reads only). x, y, w, h even and inside the picture. false if there is no such frame.
    bool renderI420(int idx, int x, int y, int w, int h, int W, int H, uint8_t* out) const;

private:
    unsigned char* data_ = nullptr;   // all z_ frames, contiguous straight-RGBA (owned; freed with stbi_image_free)
    int w_ = 0, h_ = 0, z_ = 0;
    int64_t total_ms_ = 0;
    std::vector<int> delays_ms_;       // per-frame display time (ms)
};

}  // namespace ui
