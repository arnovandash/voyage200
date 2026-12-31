#include "gui.h"
#include "keymap.h"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>

namespace v200 {
namespace {

constexpr int64_t FRAME_CYCLES = Asic::OSC1_HZ / 60;       // 200,000 cycles (~16.7 ms)
constexpr int64_t CHUNK_CYCLES = 20'000;                   // ~1.67 ms per input check
constexpr int64_t INJECT_HOLD_CYCLES = 288'000;            // 24 ms (>2 scans at 128 Hz)
constexpr int64_t INJECT_RELEASE_CYCLES = 192'000;         // 16 ms gap between keys

struct KeyStroke {
    KeyPos mod;
    bool hasMod = false;
    KeyPos key;
};

static bool mapAscii(char c, KeyStroke &out)
{
    out.hasMod = false;
    if (c >= 'a' && c <= 'z') {
        return findKey(std::string(1, char(c - 32)), out.key);
    }
    if (c >= 'A' && c <= 'Z') {
        out.hasMod = findKey("SHIFT", out.mod);
        return out.hasMod && findKey(std::string(1, c), out.key);
    }
    if (c >= '0' && c <= '9') {
        return findKey(std::string(1, c), out.key);
    }
    if (c == ' ') {
        return findKey("SPACE", out.key);
    }
    const char *direct = ",()/^*=+.-";
    if (std::strchr(direct, c)) {
        return findKey(std::string(1, c), out.key);
    }
    // 2ND layer matching os/src/kbd.c second()
    const char *mapped = nullptr;
    switch (c) {
        case '?': mapped = "Q"; break;
        case '!': mapped = "W"; break;
        case '@': mapped = "R"; break;
        case '#': mapped = "T"; break;
        case '$': mapped = "S"; break;
        case '%': mapped = "D"; break;
        case '&': mapped = "H"; break;
        case '\\': mapped = "X"; break;
        case '_': mapped = "P"; break;
        case '|': mapped = "K"; break;
        case ';': mapped = "M"; break;
        case '"': mapped = "L"; break;
        case '\'': mapped = "B"; break;
        case ':': mapped = "."; break;
        case '[': mapped = ","; break;
        case ']': mapped = "/"; break;
        case '{': mapped = "("; break;
        case '}': mapped = ")"; break;
        case '<': mapped = "="; break;
        case '>': mapped = "^"; break;
        case '~': mapped = "*"; break;
        case '`': mapped = "-"; break;
        default: return false;
    }
    out.hasMod = findKey("2ND", out.mod);
    return out.hasMod && findKey(mapped, out.key);
}

static bool mapDirectKey(SDL_Keycode sym, KeyPos &out)
{
    switch (sym) {
        case SDLK_UP:        return findKey("UP", out);
        case SDLK_DOWN:      return findKey("DOWN", out);
        case SDLK_LEFT:      return findKey("LEFT", out);
        case SDLK_RIGHT:     return findKey("RIGHT", out);
        case SDLK_RETURN:
        case SDLK_KP_ENTER:  return findKey("ENTER", out);
        case SDLK_BACKSPACE: return findKey("BACKSPACE", out);
        case SDLK_ESCAPE:    return findKey("ESC", out);
        case SDLK_F1:        return findKey("F1", out);
        case SDLK_F2:        return findKey("F2", out);
        case SDLK_F3:        return findKey("F3", out);
        case SDLK_F4:        return findKey("F4", out);
        case SDLK_F5:        return findKey("F5", out);
        case SDLK_F6:        return findKey("F6", out);
        case SDLK_F7:        return findKey("F7", out);
        case SDLK_F8:        return findKey("F8", out);
        default:             return false;
    }
}

static void updateTitle(SDL_Window *win, bool gray, bool sleeping)
{
    if (sleeping) {
        SDL_SetWindowTitle(win, "v200emu — TI Voyage 200 [SLEEP — F12 to wake]");
    } else if (gray) {
        SDL_SetWindowTitle(win, "v200emu — TI Voyage 200 [GRAY]");
    } else {
        SDL_SetWindowTitle(win, "v200emu — TI Voyage 200");
    }
}

} // namespace

int runGui(Machine &m, int scale, bool gray)
{
    if (scale < 1) scale = 1;

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    SDL_Window *win = SDL_CreateWindow(
        gray ? "v200emu — TI Voyage 200 [GRAY]" : "v200emu — TI Voyage 200",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        Lcd::WIDTH * scale,
        Lcd::HEIGHT * scale,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren) {
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!ren) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(ren, Lcd::WIDTH, Lcd::HEIGHT);

    SDL_Texture *tex = SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, Lcd::WIDTH, Lcd::HEIGHT);
    if (!tex) {
        std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    SDL_StartTextInput();

    std::array<uint8_t, 10> physDown {};
    std::array<uint8_t, 10> injectDown {};
    std::array<uint8_t, 10> applied {};
    std::array<uint8_t, 10> ctrlHeld {};

    KeyPos diamondPos {};
    findKey("DIAMOND", diamondPos);

    auto syncMatrix = [&]() {
        for (int r = 0; r < 10; r++) {
            uint8_t want = uint8_t(physDown[r] | injectDown[r]);
            uint8_t diff = uint8_t(want ^ applied[r]);
            if (!diff) continue;
            for (int b = 0; b < 8; b++) {
                if (diff & (1u << b)) {
                    m.bus.asic.setKey(r, b, ((want >> b) & 1) != 0);
                }
            }
            applied[r] = want;
        }
    };

    auto setMask = [](std::array<uint8_t, 10> &mask, const KeyPos &pos, bool down) {
        if (down) mask[pos.row] |= uint8_t(1u << pos.bit);
        else      mask[pos.row] &= uint8_t(~(1u << pos.bit));
    };

    std::deque<KeyStroke> queue;
    enum class InjectState { Idle, Holding, Releasing };
    InjectState injState = InjectState::Idle;
    KeyStroke injActive {};
    int64_t injUntil = 0;

    auto updateInject = [&]() {
        int64_t now = m.cpu.getClock();
        if (injState == InjectState::Holding && now >= injUntil) {
            setMask(injectDown, injActive.key, false);
            if (injActive.hasMod) setMask(injectDown, injActive.mod, false);
            syncMatrix();
            injState = InjectState::Releasing;
            injUntil = now + INJECT_RELEASE_CYCLES;
        }
        if (injState == InjectState::Releasing && now >= injUntil) {
            injState = InjectState::Idle;
        }
        if (injState == InjectState::Idle && !queue.empty()) {
            injActive = queue.front();
            queue.pop_front();
            if (injActive.hasMod) setMask(injectDown, injActive.mod, true);
            setMask(injectDown, injActive.key, true);
            syncMatrix();
            injState = InjectState::Holding;
            injUntil = now + INJECT_HOLD_CYCLES;
        }
    };

    auto clearCtrlKeys = [&]() {
        for (int r = 0; r < 10; r++) {
            physDown[r] &= uint8_t(~ctrlHeld[r]);
            ctrlHeld[r] = 0;
        }
        setMask(physDown, diamondPos, false);
        syncMatrix();
    };

    std::array<uint32_t, Lcd::WIDTH * Lcd::HEIGHT> pixels {};
    const uint8_t onRgb[3]  = { 0x22, 0x2A, 0x22 };
    const uint8_t offRgb[3] = { 0xB8, 0xC4, 0xA8 };
    const uint32_t onCol  = 0xFF222A22u;
    const uint32_t offCol = 0xFFB8C4A8u;

    const double perfFreq = double(SDL_GetPerformanceFrequency());
    const double frameDur = 1.0 / 60.0;
    uint64_t nextFrame = SDL_GetPerformanceCounter();

    bool running = true;
    bool wasSleeping = false;
    SDL_Event e;
    while (running) {
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                running = false;
                break;
            }
            if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
                bool down = (e.type == SDL_KEYDOWN);
                SDL_Keycode sym = e.key.keysym.sym;
                SDL_Keymod mod = SDL_Keymod(e.key.keysym.mod);

                // Cmd shortcuts (macOS)
                if (mod & KMOD_GUI) {
                    if (down && !e.key.repeat) {
                        if (sym == SDLK_q) {
                            running = false;
                            break;
                        }
                        if (sym == SDLK_g) {
                            gray = !gray;
                            updateTitle(win, gray, wasSleeping);
                        }
                        if (sym == SDLK_s) {
                            const char *out = "v200-shot.png";
                            if (m.savePng(out, scale, gray)) {
                                std::printf("screenshot saved to %s\n", out);
                            } else {
                                std::fprintf(stderr, "failed to save %s\n", out);
                            }
                        }
                    }
                    continue;
                }

                // Hardware ON key (IRQ6 abort)
                if (sym == SDLK_F12) {
                    if (!e.key.repeat) m.bus.asic.setOnKey(down);
                    continue;
                }

                // Release Ctrl-held letters when Ctrl is released
                if (!down && (sym == SDLK_LCTRL || sym == SDLK_RCTRL)) {
                    clearCtrlKeys();
                    continue;
                }

                // Ctrl + A..Z -> DIAMOND + letter
                if (sym >= SDLK_a && sym <= SDLK_z && (down ? (mod & KMOD_CTRL) != 0 : false)) {
                    KeyPos kp {};
                    if (findKey(std::string(1, char('A' + (sym - SDLK_a))), kp)) {
                        setMask(physDown, diamondPos, true);
                        setMask(physDown, kp, true);
                        setMask(ctrlHeld, kp, true);
                        syncMatrix();
                    }
                    continue;
                }
                if (!down && sym >= SDLK_a && sym <= SDLK_z) {
                    KeyPos kp {};
                    if (findKey(std::string(1, char('A' + (sym - SDLK_a))), kp) &&
                        ((ctrlHeld[kp.row] >> kp.bit) & 1)) {
                        setMask(ctrlHeld, kp, false);
                        setMask(physDown, kp, false);
                        bool anyCtrl = false;
                        for (uint8_t v : ctrlHeld) anyCtrl |= (v != 0);
                        if (!anyCtrl) setMask(physDown, diamondPos, false);
                        syncMatrix();
                    }
                    continue;
                }

                // Tab -> 2ND + SPACE via timed injection queue
                if (sym == SDLK_TAB) {
                    if (down) {
                        KeyStroke st {};
                        if (findKey("2ND", st.mod) && findKey("SPACE", st.key)) {
                            st.hasMod = true;
                            queue.push_back(st);
                        }
                    }
                    continue;
                }

                // Direct non-text keys
                KeyPos kp {};
                if (mapDirectKey(sym, kp)) {
                    setMask(physDown, kp, down);
                    syncMatrix();
                }
            } else if (e.type == SDL_TEXTINPUT) {
                if (SDL_GetModState() & (KMOD_CTRL | KMOD_GUI)) continue;
                for (const char *p = e.text.text; *p; ++p) {
                    unsigned char ch = static_cast<unsigned char>(*p);
                    if (ch < 0x20 || ch > 0x7E) continue;
                    KeyStroke st {};
                    if (mapAscii(char(ch), st)) queue.push_back(st);
                }
            }
        }
        if (!running) break;

        // Run one frame of emulated time in small chunks for responsive key injection.
        int64_t target = m.cpu.getClock() + FRAME_CYCLES;
        while (m.cpu.getClock() < target) {
            updateInject();
            int64_t sliceEnd = std::min(target, m.cpu.getClock() + CHUNK_CYCLES);
            while (m.cpu.getClock() < sliceEnd) {
                m.step();
            }
        }

        // Render LCD to texture.
        int stride = m.bus.lcdStride();
        bool blank = m.bus.lcdBlank();
        bool sleeping = m.bus.asic.sleeping || blank;
        if (sleeping != wasSleeping) {
            wasSleeping = sleeping;
            updateTitle(win, gray, sleeping);
        }
        for (int y = 0; y < Lcd::HEIGHT; y++) {
            uint32_t *row = pixels.data() + y * Lcd::WIDTH;
            for (int x = 0; x < Lcd::WIDTH; x++) {
                if (gray) {
                    int n = m.bus.lcd.shade(x, y);
                    uint8_t r = uint8_t(offRgb[0] + (onRgb[0] - offRgb[0]) * n / Lcd::FRAMES);
                    uint8_t g = uint8_t(offRgb[1] + (onRgb[1] - offRgb[1]) * n / Lcd::FRAMES);
                    uint8_t b = uint8_t(offRgb[2] + (onRgb[2] - offRgb[2]) * n / Lcd::FRAMES);
                    row[x] = 0xFF000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
                } else {
                    row[x] = (!blank && m.bus.lcd.pixel(x, y, stride)) ? onCol : offCol;
                }
            }
        }

        SDL_UpdateTexture(tex, nullptr, pixels.data(), Lcd::WIDTH * int(sizeof(uint32_t)));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, nullptr, nullptr);
        SDL_RenderPresent(ren);

        nextFrame += uint64_t(frameDur * perfFreq);
        uint64_t now = SDL_GetPerformanceCounter();
        if (nextFrame > now) {
            double ms = 1000.0 * double(nextFrame - now) / perfFreq;
            if (ms >= 1.0) SDL_Delay(uint32_t(ms));
        } else if (now - nextFrame > uint64_t(0.1 * perfFreq)) {
            nextFrame = now;
        }
    }

    // Release all keys cleanly on exit.
    physDown.fill(0);
    injectDown.fill(0);
    syncMatrix();
    m.bus.asic.setOnKey(false);

    SDL_StopTextInput();
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

} // namespace v200
