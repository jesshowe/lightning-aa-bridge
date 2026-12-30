// camera_enable=0: no camera controls anywhere, no camera branch in the pipeline, camera modes fall back to Android Auto, video still flows.
// Linked like aa-compositor-test. Usage: nocamera-test
#include <gst/gst.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <thread>
#include "compositor/Compositor.h"
#include "ui/UiController.h"
using namespace ui;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static bool has(const Menu& m, int id) { for (auto& b : m.buttons()) if (b.id == id) return true; return false; }
static void save(const char* n, const Canvas& c, int W, int H) {
    FILE* f = std::fopen((std::string("/tmp/nocam-") + n + ".ppm").c_str(), "wb"); if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; ++i) { const double a = c.data()[i * 4 + 3] / 255.0; uint8_t o[3]; for (int k = 0; k < 3; ++k) o[k] = (uint8_t)(c.data()[i * 4 + k] * a + 60 * (1 - a)); std::fwrite(o, 1, 3, f); }
    std::fclose(f);
}
int main(int argc, char** argv) {
    gst_init(&argc, &argv);
    { std::ofstream f("/tmp/nocam.conf"); f << "camera_enable=0\ncamera_rtsp=rtsp://192.168.50.2:8554/stream\nprecondition_button=1\nobd_enable=1\nvideo_width=1280\nvideo_height=720\nvideo_fps=15\n"; }
    Config cfg = Config::load("/tmp/nocam.conf");
    CHECK(!cfg.camera_enable && cfg.camera_rtsp.empty() && cfg.camera_device.empty());
    CHECK(Config::load("/nonexistent").camera_enable);                     // default: unchanged for everybody else

    const int W = 1042, H = 1080;
    for (bool cam : {true, false}) {
        Menu m(W, H); Canvas c(W, H); Model md; md.mode = Mode::FullAA; md.phone = true; md.energy_shown = md.precond_shown = true; md.camera_feature = cam;
        md.layout = compute(Mode::FullAA, md.prefs, W, H, 640, 480, true, false);
        m.noteActivity(1000); m.render(c, md, 1000);
        CHECK(has(m, ID_MODE_AA) && has(m, ID_MODE_ENERGY) && has(m, ID_PRECOND) && has(m, ID_SETTINGS));
        for (int id : {ID_MODE_CAM, ID_MODE_PIP, ID_MODE_SPLIT}) CHECK(has(m, id) == cam);
        if (!cam) save("bar", c, W, H);
        m.openSettings(); m.render(c, md, 1100);
        for (int id : {ID_START_CAM, ID_START_PIP, ID_START_SPLIT, ID_SPLIT_50, ID_ZONE_EDIT}) CHECK(has(m, id) == cam);
        CHECK(has(m, ID_START_AA) && has(m, ID_START_LAST) && has(m, ID_GPS_VEHICLE) && has(m, ID_THEME_AUTO));
        if (!cam) save("settings", c, W, H);
    }

    cfg.phone_test = true; cfg.prefs_path = "/tmp/nocam-prefs.conf"; cfg.control_fifo = "/tmp/nocam-ctl"; cfg.status_path = "/tmp/nocam-status.json";
    cfg.window_cache_path = ""; cfg.obd_enable = false;
    { std::ofstream f(cfg.prefs_path); f << "start_mode=pip\nauto_cam_reverse=1\n"; }
    auto comp = std::make_shared<Compositor>(cfg); std::atomic<int> frames{0};
    comp->setOutputCallback([&](const uint8_t*, size_t, uint64_t) { ++frames; });
    UiController ctl(cfg, comp); comp->start(); ctl.start();
    std::this_thread::sleep_for(std::chrono::seconds(3));
    CHECK(ctl.mode() == Mode::FullAA);                                     // the saved start mode was a camera one
    for (const char* mo : {"mode cam", "mode pip", "mode split"}) { ctl.command(mo); CHECK(ctl.mode() == Mode::FullAA); }
    ctl.command("reverse 1"); std::this_thread::sleep_for(std::chrono::milliseconds(300)); CHECK(ctl.mode() == Mode::FullAA); ctl.command("reverse 0");
    ctl.command("mode energy"); CHECK(ctl.mode() == Mode::Energy); ctl.command("mode aa");
    const int a = frames; std::this_thread::sleep_for(std::chrono::seconds(2)); CHECK(frames - a > 10);
    std::printf("frames %d\n", (int)frames);
    ctl.stop(); comp->stop();
    std::printf(fails ? "NOCAMERA TEST FAILED (%d)\n" : "NOCAMERA TEST PASSED\n", fails); std::fflush(stdout); std::_Exit(fails ? 1 : 0);
}
