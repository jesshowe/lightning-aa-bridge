#include "SplashGif.h"
#include "Placeholder.h"
#include "../compositor/UiBlend.h"
#include <algorithm>
#include <cmath>
#include <cstring>
// The stb_image *implementation* lives in Placeholder.cpp (with STBI_ONLY_GIF added). Here we use only
// the declarations.
#include "third_party/stb_image.h"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>

namespace ui {

// Walk a GIF's blocks to get the canvas size and frame count WITHOUT decoding pixels, so an oversized
// animation can be refused before stb allocates every frame at once. Returns false if it doesn't parse
// as a GIF. Counts image descriptors (0x2C) as frames.
static bool gifInfo(const std::vector<uint8_t>& b, int& w, int& h, int& frames) {
    if (b.size() < 13 || std::memcmp(b.data(), "GIF", 3) != 0) return false;
    w = b[6] | (b[7] << 8);
    h = b[8] | (b[9] << 8);
    size_t p = 13;
    if (b[10] & 0x80) p += (size_t)(2 << (b[10] & 7)) * 3;      // skip Global Color Table
    frames = 0;
    auto skipSub = [&](size_t& q) {                            // skip a chain of sub-blocks (len byte + data), 0-terminated
        while (q < b.size() && b[q] != 0) q += 1 + (size_t)b[q];
        if (q < b.size()) ++q;
    };
    while (p < b.size()) {
        const uint8_t blk = b[p++];
        if (blk == 0x3B) break;                                // trailer
        if (blk == 0x21) { if (p >= b.size()) break; ++p; skipSub(p); }        // extension: label + sub-blocks
        else if (blk == 0x2C) {                                // image descriptor
            ++frames;
            if (p + 9 > b.size()) break;
            const uint8_t fl = b[p + 8]; p += 9;
            if (fl & 0x80) p += (size_t)(2 << (fl & 7)) * 3;   // local color table
            if (p >= b.size()) break; ++p;                     // LZW min code size
            skipSub(p);                                        // image data sub-blocks
        } else break;                                          // unexpected -> stop counting
    }
    return frames > 0 && w > 0 && h > 0;
}

SplashGif::~SplashGif() { if (data_) stbi_image_free(data_); }

bool SplashGif::load(const std::string& path) {
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;                                  // no splash file -> silent, use the built-in art
        std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (buf.empty()) return false;

        int gw = 0, gh = 0, gframes = 0;
        if (!gifInfo(buf, gw, gh, gframes)) {
            std::cerr << "[Splash] " << path << ": not a readable GIF; ignoring\n" << std::flush;
            return false;
        }

        // stb decodes ALL frames in one allocation, so bound it up front. A splash is a few seconds, not a video.
        const long long kFrameBytes = (long long)gw * gh * 4;
        const long long kBudget = 2048LL * 1024 * 1024;        // 2 GB of decoded RGBA, total (held for the whole session; safe on an 8 GB Pi)
        if (kFrameBytes > 32LL * 1024 * 1024 || kFrameBytes * gframes > kBudget) {
            std::cerr << "[Splash] " << path << ": " << gframes << " frames x " << gw << "x" << gh
                      << " = " << ((kFrameBytes * gframes) >> 20) << " MB decoded, over the "
                      << (kBudget >> 20) << " MB budget. Use a shorter/smaller GIF (a few seconds). Ignoring.\n"
                      << std::flush;
            return false;
        }

        int* delays = nullptr; int x = 0, y = 0, z = 0, comp = 0;
        stbi_uc* data = stbi_load_gif_from_memory(buf.data(), (int)buf.size(), &delays, &x, &y, &z, &comp, 4);
        if (!data || x <= 0 || y <= 0 || z < 1) {
            if (data) stbi_image_free(data);
            if (delays) std::free(delays);
            std::cerr << "[Splash] " << path << ": decode failed; ignoring\n" << std::flush;
            return false;
        }

        data_ = data; w_ = x; h_ = y; z_ = z;                  // take ownership; no per-frame copy
        delays_ms_.reserve(z);
        for (int i = 0; i < z; ++i) {
            const int d = (delays && delays[i] > 0) ? delays[i] : 100;   // GIFs often report 0 -> 100 ms
            delays_ms_.push_back(d);
            total_ms_ += d;
        }
        if (delays) std::free(delays);
        if (total_ms_ <= 0) total_ms_ = 1;
        std::cerr << "[Splash] loaded " << path << ": " << z << " frames " << x << "x" << y
                  << " (" << ((kFrameBytes * z) >> 20) << " MB), loop " << total_ms_ << " ms\n" << std::flush;
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[Splash] load failed (" << e.what() << "); splash disabled\n" << std::flush;
    } catch (...) {
        std::cerr << "[Splash] load failed (unknown); splash disabled\n" << std::flush;
    }
    if (data_) { stbi_image_free(data_); data_ = nullptr; }
    w_ = h_ = z_ = 0; total_ms_ = 0; delays_ms_.clear();
    return false;
}

int SplashGif::indexAt(int64_t now_ms) const {
    if (!data_ || z_ < 1) return 0;
    int64_t t = ((now_ms % total_ms_) + total_ms_) % total_ms_;
    int64_t acc = 0;
    for (int i = 0; i < z_; ++i) { acc += delays_ms_[i]; if (t < acc) return i; }
    return z_ - 1;
}

const uint8_t* SplashGif::frameByIndex(int idx) const {
    if (!data_ || idx < 0 || idx >= z_) return nullptr;
    return data_ + (size_t)idx * w_ * h_ * 4;
}

int SplashGif::msToNext(int64_t now_ms) const {
    if (!data_ || z_ < 1) return 1000;
    const int64_t t = ((now_ms % total_ms_) + total_ms_) % total_ms_;
    int64_t acc = 0;
    for (int i = 0; i < z_; ++i) { acc += delays_ms_[i]; if (t < acc) return (int)std::max<int64_t>(1, acc - t); }
    return 1;
}

bool SplashGif::renderI420(int idx, int x, int y, int w, int h, int W, int H, uint8_t* out) const {
    const uint8_t* src = frameByIndex(idx);
    if (!src || !out || w <= 0 || h <= 0) return false;
    std::vector<uint8_t> px;
    const double s = std::max((double)w / w_, (double)h / h_);              // source -> pane scale (cover)
    if (s < 0.6) {                                                         // strong shrink: average the source box
        Bitmap bm; bm.w = w_; bm.h = h_; bm.rgba.assign(src, src + (size_t)w_ * h_ * 4);
        px = scaleCover(bm, w, h);
    } else {                                                               // bilinear, 8-bit fixed-point weights
        px.resize((size_t)w * h * 4);
        const double sx0 = (w_ - w / s) / 2.0, sy0 = (h_ - h / s) / 2.0;
        struct Tap { int a, b, t; };
        auto taps = [s](int n, double o, int lim) {
            std::vector<Tap> v((size_t)n);
            for (int i = 0; i < n; ++i) {
                const double f = o + (i + 0.5) / s - 0.5; const int k = (int)std::floor(f);
                v[(size_t)i] = {std::clamp(k, 0, lim - 1), std::clamp(k + 1, 0, lim - 1), (int)std::lround((f - k) * 256)};
            }
            return v;
        };
        const std::vector<Tap> cx = taps(w, sx0, w_), cy = taps(h, sy0, h_);
        for (int j = 0; j < h; ++j) {
            const Tap& r = cy[(size_t)j];
            const uint8_t* p0 = src + (size_t)r.a * w_ * 4; const uint8_t* p1 = src + (size_t)r.b * w_ * 4;
            uint8_t* o = &px[(size_t)j * w * 4];
            for (int i = 0; i < w; ++i, o += 4) {
                const Tap& c = cx[(size_t)i]; const int a = c.a * 4, b = c.b * 4;
                for (int k = 0; k < 3; ++k) {
                    const int top = p0[a + k] * (256 - c.t) + p0[b + k] * c.t, bot = p1[a + k] * (256 - c.t) + p1[b + k] * c.t;
                    o[k] = (uint8_t)((top * (256 - r.t) + bot * r.t + 32768) >> 16);
                }
                o[3] = 255;
            }
        }
    }
    const size_t n = (size_t)W * H;
    std::memset(out, 16, n); std::memset(out + n, 128, n / 2);             // black, limited range
    YuvaLayer::fromRgba(px.data(), w, h, x, y).blendInto(out, W, out + n, W / 2, out + n + (size_t)(W / 2) * (H / 2), W / 2, W, H);
    return true;
}

const uint8_t* SplashGif::frameAt(int64_t now_ms) const {
    return frameByIndex(indexAt(now_ms));
}

}  // namespace ui
