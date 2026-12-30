// Simulated ELM327 OBD adapter: answers the bridge's OBD poller with believable, moving numbers, so the Energy page can be tried without an adapter
// or an awake car. Every value is INVENTED. Build: g++ -O2 -std=c++17 tools/obd-sim.cpp -o build/obd-sim   (tools/obd-sim.sh does this and runs it as a service)
//   obd-sim [--vehicle mache|lightning] [--mode demo|drive|charge] [--link PATH]
// demo = 3 minutes of driving, then 3 minutes plugged in, repeated.
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
static volatile sig_atomic_t g_stop = 0;

struct Car { const char* vin; double kwh, cap_ah, volts, mass_kg, cda; uint16_t throughput; uint32_t odo_km; };
static const Car kMachE{"3FMTK4SE0PMA00000", 91, 280, 352, 2300, 0.80, 900, 38000};
static const Car kLightning{"1FT6W1EV0PWG00000", 131, 401.4, 358, 3150, 1.35, 1100, 41000};

struct Sim {
    Car car; std::string mode;
    double t = 0, soc = 72, speed = 0, kw = 0, tpack = 24, odo = 0; bool plugged = false;

    void step(double dt) {
        t += dt;
        plugged = mode == "charge" || (mode == "demo" && std::fmod(t, 360.0) >= 180.0);
        if (plugged) {
            speed = 0; kw = soc < 90 ? -10.6 : 0; tpack += (29 - tpack) * dt / 600;
        } else {                                                       // 90 s cycle: pull away, cruise, brake with regen, wait
            const double c = std::fmod(t, 90.0);
            const double target = c < 14 ? c / 14 * 24.6 : c < 62 ? 24.6 + 1.2 * std::sin(c / 4) : c < 74 ? 24.6 * (74 - c) / 12 : 0;      // m/s
            const double prev = speed; speed = std::max(0.0, target);
            const double acc = std::clamp((speed - prev) / dt, -3.0, 3.0), v = (speed + prev) / 2;
            const double wheel = v * (car.mass_kg * acc + car.mass_kg * 9.81 * 0.009 + 0.5 * 1.2 * car.cda * v * v) / 1000;
            kw = (wheel > 0 ? wheel / 0.90 : wheel * 0.75) + 0.9;
            tpack += (27 - tpack) * dt / 900;
        }
        soc = std::clamp(soc - kw * dt / 3600 / car.kwh * 100, 5.0, 95.0); odo += speed * dt / 1000;
    }
    double volts() const { return car.volts + (soc - 50) * 0.55 - kw * 0.06; }

    // Payload after the 62 + DID echo, using the inverse of obd::decode(). Empty = this module does not know that DID.
    std::vector<uint8_t> answer(int mod, int did) const {
        auto b = [](double v) { return std::vector<uint8_t>{(uint8_t)std::clamp(std::lround(v), 0L, 255L)}; };
        auto w = [](double v) { const int x = (int)std::clamp(std::lround(v), -32768L, 65535L); return std::vector<uint8_t>{(uint8_t)(x >> 8), (uint8_t)x}; };
        const double amps = kw * 1000 / volts(); const bool chg = plugged && kw < 0; const double p = plugged ? 1 : 0;
        switch (mod << 16 | did) {
            case 0x7E4480D: return w(volts() * 100);      case 0x7E448F9: return w(amps * 10);          case 0x7E4480A: return w(amps * 50);
            case 0x7E44801: return w(soc * 500);          case 0x7E44845: return b(soc * 2);            case 0x7E44848: return w(car.kwh * soc / 100 * 500);
            case 0x7E4490C: return b(96.5 * 2);           case 0x7E4485C: return w(car.cap_ah * 10); case 0x7E4485D: return w(car.throughput);
            case 0x7E44840: return w(volts() / 94 * 1000 - 6); case 0x7E44841: return w(volts() / 94 * 1000);   case 0x7E4483E: return w(420);
            case 0x7E44800: return b(tpack + 50);
            case 0x7E44808: return {(uint8_t)std::lround(tpack + 52), (uint8_t)std::lround(tpack + 48), 54, (uint8_t)std::lround(tpack + 50)};
            case 0x7E44846: return b(tpack - 3 + 50);     case 0x7E4484F: return b(!plugged ? 0 : chg ? 5 : 6); case 0x7E4484D: return b(chg);
            case 0x7E448FB: return w(150 * 10);           case 0x7E405A1: return b(90);                 case 0x7E44842: return w(chg ? 3000 : 0);
            case 0x7E44844: return b(chg ? 200 : 0);      case 0x7E44850: return w(chg ? -amps * 100 : 0);
            case 0x7E648E0: return b(tpack > 26 ? 2 : 0); case 0x7E648DF: return b(0);                  case 0x7E648DE: return w(0);
            case 0x7E6481F: return w(42 + speed);         case 0x7E64824: return w(34 + speed / 2);
            case 0x726402A: return b((14.1 + 0.1 * std::sin(t / 7) - 6) * 20); case 0x726402B: return b(127 + 4 + 2 * std::sin(t / 5)); case 0x7264028: return b(88);
            case 0x7264027: return w(610);                case 0x7264025: return w(1980);               case 0x726420A: return b(0);
            case 0x7464836: return b(28);
            case 0x7E2DD05: return b(9 + 40);             case 0x7E2DD04: return b(21 + 40);
            case 0x7E2485E: return w(p * 24100);          case 0x7E2485F: return b(chg ? 48 : 0);       case 0x7E24860: return b(p * 120);
            case 0x7E24861: return b(p * 160);            case 0x7E2484A: return w(p * volts() * 100);  case 0x7E248C4: return w(11.3 * 20);
            case 0x7E2484E: return w(p * 11.5 * 200);     case 0x7E24888: return b(chg ? 71 : 49);      case 0x7E24897: return b(49);
            case 0x7E248A4: return b(49);                 case 0x7E2489E: return b(0);                  case 0x7E24862: return b(p); case 0x7E2484D: return b(chg);
            case 0x7E0DD01: { const uint32_t k = car.odo_km + (uint32_t)odo; return {(uint8_t)(k >> 16), (uint8_t)(k >> 8), (uint8_t)k}; }
            case 0x7E01505: return w(speed * 3.6 * 128);
            default: return {};
        }
    }
};

static std::string hex(const std::vector<uint8_t>& v) { std::string s; char b[4]; for (uint8_t x : v) { snprintf(b, sizeof b, "%02X", x); s += b; } return s; }

// The multi-frame VIN reply exactly as an ELM327 prints it with spaces and headers off.
static std::string vinReply(const std::string& vin) {
    std::vector<uint8_t> d{0x49, 0x02, 0x01}; d.insert(d.end(), vin.begin(), vin.end());
    std::string s = "014\r0:" + hex({d.begin(), d.begin() + 6}) + "\r";
    for (size_t i = 6, n = 1; i < d.size(); i += 7, ++n) s += std::to_string(n) + ":" + hex({d.begin() + i, d.begin() + std::min(d.size(), i + 7)}) + "\r";
    return s;
}

static std::string linkFromConfig() {                                  // where the bridge will look: obd_port, else the first /dev/serial/by-id entry
    std::ifstream f("/etc/aa-bridge/aa-bridge.conf"); std::string l, port;
    while (std::getline(f, l)) if (l.rfind("obd_port=", 0) == 0) { port = l.substr(9); while (!port.empty() && isspace((unsigned char)port.back())) port.pop_back(); }
    return port.empty() ? "/dev/serial/by-id/00-aa-obd-simulator" : port;
}

int main(int argc, char** argv) {
    std::string vehicle = "mache", mode = "demo", link;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i]; const bool more = i + 1 < argc;
        if (a == "--vehicle" && more) vehicle = argv[++i]; else if (a == "--mode" && more) mode = argv[++i]; else if (a == "--link" && more) link = argv[++i];
        else { std::cerr << "usage: obd-sim [--vehicle mache|lightning] [--mode demo|drive|charge] [--link PATH]\n"; return 2; }
    }
    if ((vehicle != "mache" && vehicle != "lightning") || (mode != "demo" && mode != "drive" && mode != "charge")) { std::cerr << "obd-sim: unknown vehicle or mode\n"; return 2; }
    if (link.empty()) link = linkFromConfig();
    signal(SIGINT, [](int) { g_stop = 1; }); signal(SIGTERM, [](int) { g_stop = 1; });

    int m = -1, s = -1; char name[128] = {0};
    if (openpty(&m, &s, name, nullptr, nullptr) != 0) { perror("openpty"); return 1; }        // s stays open here, so the bridge can close and reopen it
    termios tio{}; tcgetattr(s, &tio); cfmakeraw(&tio); tcsetattr(s, TCSANOW, &tio);
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(link, ec)) && !fs::exists(link, ec)) fs::remove(link, ec);      // left over from a stopped adapter script
    if (fs::exists(fs::symlink_status(link, ec))) { std::cerr << "obd-sim: " << link << " is in use by a real adapter (or its script): stop that first\n"; return 1; }
    fs::create_directories(fs::path(link).parent_path(), ec); fs::create_symlink(name, link, ec);
    if (ec) { std::cerr << "obd-sim: cannot create " << link << ": " << ec.message() << "\n"; return 1; }

    Sim sim{vehicle == "mache" ? kMachE : kLightning, mode};
    std::cout << "[obd-sim] SIMULATED " << vehicle << ", mode " << mode << ", on " << link << " -> " << name << " (every number is invented)" << std::endl;
    using clk = std::chrono::steady_clock; auto last = clk::now(); int mod = 0x7E0; std::string line;
    while (!g_stop) {
        pollfd p{m, POLLIN, 0}; const int r = ::poll(&p, 1, 100);
        const auto now = clk::now(); const double dt = std::chrono::duration<double>(now - last).count();
        if (dt >= 0.1) { sim.step(std::min(dt, 1.0)); last = now; }
        if (r <= 0 || !(p.revents & POLLIN)) continue;
        char buf[256]; const ssize_t n = ::read(m, buf, sizeof buf); if (n <= 0) continue;
        for (ssize_t i = 0; i < n; ++i) {
            if (buf[i] != '\r') { if (!isspace((unsigned char)buf[i])) line += (char)toupper((unsigned char)buf[i]); continue; }
            std::string out = "OK\r";
            if (line == "ATZ") out = "ELM327 v1.5\r";
            else if (line.rfind("ATSH", 0) == 0) mod = (int)strtol(line.c_str() + 4, nullptr, 16);
            else if (line == "0902") out = mod == 0x7E0 ? vinReply(sim.car.vin) : "NO DATA\r";
            else if (line.size() == 6 && line.rfind("22", 0) == 0) {
                const int did = (int)strtol(line.c_str() + 2, nullptr, 16); const std::vector<uint8_t> a = sim.answer(mod, did);
                if (a.empty()) out = "NO DATA\r";
                else { char h[16]; snprintf(h, sizeof h, "%03X%02X62%04X", mod + 8, (unsigned)a.size() + 3, did); out = h + hex(a) + "\r"; }
            }
            out += "\r>"; line.clear();
            for (size_t o = 0; o < out.size();) { const ssize_t k = ::write(m, out.data() + o, out.size() - o); if (k <= 0) break; o += (size_t)k; }
        }
    }
    if (fs::is_symlink(fs::symlink_status(link, ec)) && fs::read_symlink(link, ec) == name) fs::remove(link, ec);
    return 0;
}
