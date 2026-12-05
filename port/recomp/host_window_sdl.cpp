// Desktop window for the POSIX host: an SDL2 window with a Vulkan surface for renderer_vk.cpp, keyboard and mouse as
// DirectInput sees them (pal_input.cpp), a game controller as XInput (pal_user.cpp pal_gamepad_set), and the
// DirectSound mix (pal_dsound.cpp's ring) played through SDL audio. The Switch 2 host replaces this file.
#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <algorithm>

#include <vector>

#include "pal.h"
#include "pal_d3d9.h"
#include "pal_sound.h"
#include "renderer_vk.h"

namespace {
SDL_Window* g_win;
bool g_captured;

// SDL scancode -> DirectInput scan code (DIK_*); 0 = not mapped
int dik_of(SDL_Scancode s)
{
    switch (s)
    {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_1: return 0x02; case SDL_SCANCODE_2: return 0x03; case SDL_SCANCODE_3: return 0x04;
    case SDL_SCANCODE_4: return 0x05; case SDL_SCANCODE_5: return 0x06; case SDL_SCANCODE_6: return 0x07;
    case SDL_SCANCODE_7: return 0x08; case SDL_SCANCODE_8: return 0x09; case SDL_SCANCODE_9: return 0x0A;
    case SDL_SCANCODE_0: return 0x0B; case SDL_SCANCODE_MINUS: return 0x0C; case SDL_SCANCODE_EQUALS: return 0x0D;
    case SDL_SCANCODE_BACKSPACE: return 0x0E; case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_Q: return 0x10; case SDL_SCANCODE_W: return 0x11; case SDL_SCANCODE_E: return 0x12;
    case SDL_SCANCODE_R: return 0x13; case SDL_SCANCODE_T: return 0x14; case SDL_SCANCODE_Y: return 0x15;
    case SDL_SCANCODE_U: return 0x16; case SDL_SCANCODE_I: return 0x17; case SDL_SCANCODE_O: return 0x18;
    case SDL_SCANCODE_P: return 0x19; case SDL_SCANCODE_LEFTBRACKET: return 0x1A; case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
    case SDL_SCANCODE_RETURN: return 0x1C; case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_A: return 0x1E; case SDL_SCANCODE_S: return 0x1F; case SDL_SCANCODE_D: return 0x20;
    case SDL_SCANCODE_F: return 0x21; case SDL_SCANCODE_G: return 0x22; case SDL_SCANCODE_H: return 0x23;
    case SDL_SCANCODE_J: return 0x24; case SDL_SCANCODE_K: return 0x25; case SDL_SCANCODE_L: return 0x26;
    case SDL_SCANCODE_SEMICOLON: return 0x27; case SDL_SCANCODE_APOSTROPHE: return 0x28; case SDL_SCANCODE_GRAVE: return 0x29;
    case SDL_SCANCODE_LSHIFT: return 0x2A; case SDL_SCANCODE_BACKSLASH: return 0x2B;
    case SDL_SCANCODE_Z: return 0x2C; case SDL_SCANCODE_X: return 0x2D; case SDL_SCANCODE_C: return 0x2E;
    case SDL_SCANCODE_V: return 0x2F; case SDL_SCANCODE_B: return 0x30; case SDL_SCANCODE_N: return 0x31;
    case SDL_SCANCODE_M: return 0x32; case SDL_SCANCODE_COMMA: return 0x33; case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35; case SDL_SCANCODE_RSHIFT: return 0x36; case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
    case SDL_SCANCODE_LALT: return 0x38; case SDL_SCANCODE_SPACE: return 0x39; case SDL_SCANCODE_CAPSLOCK: return 0x3A;
    case SDL_SCANCODE_F1: return 0x3B; case SDL_SCANCODE_F2: return 0x3C; case SDL_SCANCODE_F3: return 0x3D;
    case SDL_SCANCODE_F4: return 0x3E; case SDL_SCANCODE_F5: return 0x3F; case SDL_SCANCODE_F6: return 0x40;
    case SDL_SCANCODE_F7: return 0x41; case SDL_SCANCODE_F8: return 0x42; case SDL_SCANCODE_F9: return 0x43;
    case SDL_SCANCODE_F10: return 0x44; case SDL_SCANCODE_F11: return 0x57;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_MINUS: return 0x4A; case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C;
    case SDL_SCANCODE_KP_6: return 0x4D; case SDL_SCANCODE_KP_PLUS: return 0x4E; case SDL_SCANCODE_KP_1: return 0x4F;
    case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51; case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_KP_PERIOD: return 0x53; case SDL_SCANCODE_KP_ENTER: return 0x9C; case SDL_SCANCODE_RCTRL: return 0x9D;
    case SDL_SCANCODE_KP_DIVIDE: return 0xB5; case SDL_SCANCODE_RALT: return 0xB8;
    case SDL_SCANCODE_HOME: return 0xC7; case SDL_SCANCODE_UP: return 0xC8; case SDL_SCANCODE_PAGEUP: return 0xC9;
    case SDL_SCANCODE_LEFT: return 0xCB; case SDL_SCANCODE_RIGHT: return 0xCD; case SDL_SCANCODE_END: return 0xCF;
    case SDL_SCANCODE_DOWN: return 0xD0; case SDL_SCANCODE_PAGEDOWN: return 0xD1; case SDL_SCANCODE_INSERT: return 0xD2;
    case SDL_SCANCODE_DELETE: return 0xD3;
    default: return 0;
    }
}

VkSurfaceKHR make_surface(VkInstance inst, void*)
{
    VkSurfaceKHR s = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(g_win, inst, &s)) return VK_NULL_HANDLE;
    return s;
}

void capture(bool on)
{
    g_captured = on;
    SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
}

void renderer_thread(void*) { rvk_run(); }

// ---- audio: the mixer's ring (48 kHz stereo float), drained by SDL's callback --------------------------------------
void audio_cb(void*, Uint8* out, int bytes)
{
    PalAudioRing* r = pal_sound_ring();
    float* dst = (float*)out;
    uint32_t want = (uint32_t)bytes / 8;
    uint32_t rd = __atomic_load_n(&r->read, __ATOMIC_ACQUIRE), w = __atomic_load_n(&r->write, __ATOMIC_ACQUIRE);
    uint32_t have = w - rd < want ? w - rd : want;
    const float* ring = (const float*)gptr(r->data);
    for (uint32_t i = 0; i < have; ++i)
    {
        uint32_t at = (rd + i) % r->frames;
        dst[2 * i] = ring[2 * at];
        dst[2 * i + 1] = ring[2 * at + 1];
    }
    for (uint32_t i = have; i < want; ++i) dst[2 * i] = dst[2 * i + 1] = 0;   // underrun: silence
    __atomic_store_n(&r->read, rd + have, __ATOMIC_RELEASE);
    // FNV_AUDIO_LOG=1: the level of what was played, every ~5 s (checking audio without listening)
    static const bool log = getenv("FNV_AUDIO_LOG") != nullptr;
    static double sum, peak;
    static uint32_t frames, underruns;
    if (!log) return;
    for (uint32_t i = 0; i < 2 * want; ++i) { sum += (double)dst[i] * dst[i]; peak = std::max(peak, (double)fabsf(dst[i])); }
    frames += want;
    if (have < want) ++underruns;
    if (frames >= 5 * PAL_AUDIO_RATE)
    {
        char m[160];
        uint32_t tm[3];
        pal_sound_timing(tm);
        snprintf(m, sizeof m, "[sdl] audio: rms %.4f peak %.3f, %u short callbacks; max lock wait %.1f ms, mix %.1f ms, gap %.1f ms\n",
                 sqrt(sum / (2.0 * frames)), peak, underruns, tm[0] / 1e3, tm[1] / 1e3, tm[2] / 1e3);
        fnv_host_log(m);
        sum = peak = 0;
        frames = underruns = 0;
    }
}
void open_audio()
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { fnv_host_log("[sdl] no audio\n"); return; }
    SDL_AudioSpec want{}, have{};
    want.freq = PAL_AUDIO_RATE;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_cb;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!dev) { fnv_host_log("[sdl] cannot open the audio device\n"); return; }
    pal_sound_enable(16384, 4096);              // ~85 ms of mix ahead of the device
    SDL_PauseAudioDevice(dev, 0);
    char m[128];
    snprintf(m, sizeof m, "[sdl] audio %d Hz, %d-frame device buffer\n", have.freq, have.samples);
    fnv_host_log(m);
}

// ---- controller: the first SDL game controller as XInput pad 0 ----------------------------------------------------
SDL_GameController* g_pad;
void open_pad(int index)
{
    if (g_pad || !SDL_IsGameController(index)) return;
    g_pad = SDL_GameControllerOpen(index);
    if (g_pad)
    {
        char m[256];
        snprintf(m, sizeof m, "[sdl] controller: %s\n", SDL_GameControllerName(g_pad));
        fnv_host_log(m);
    }
}
void poll_pad()
{
    if (!g_pad) { pal_gamepad_set(false, 0, 0, 0, 0, 0, 0, 0); return; }
    auto btn = [](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(g_pad, b) != 0; };
    auto axis = [](SDL_GameControllerAxis a) { return (int)SDL_GameControllerGetAxis(g_pad, a); };
    auto up = [](int v) { return (int16_t)(v <= -32768 ? 32767 : -v); };      // XInput's y points up
    uint16_t b = 0;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_UP)) b |= 0x0001;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) b |= 0x0002;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) b |= 0x0004;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) b |= 0x0008;
    if (btn(SDL_CONTROLLER_BUTTON_START)) b |= 0x0010;
    if (btn(SDL_CONTROLLER_BUTTON_BACK)) b |= 0x0020;
    if (btn(SDL_CONTROLLER_BUTTON_LEFTSTICK)) b |= 0x0040;
    if (btn(SDL_CONTROLLER_BUTTON_RIGHTSTICK)) b |= 0x0080;
    if (btn(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= 0x0100;
    if (btn(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= 0x0200;
    if (btn(SDL_CONTROLLER_BUTTON_A)) b |= 0x1000;
    if (btn(SDL_CONTROLLER_BUTTON_B)) b |= 0x2000;
    if (btn(SDL_CONTROLLER_BUTTON_X)) b |= 0x4000;
    if (btn(SDL_CONTROLLER_BUTTON_Y)) b |= 0x8000;
    pal_gamepad_set(true, b, (uint8_t)(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7),
                    (uint8_t)(axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7), (int16_t)axis(SDL_CONTROLLER_AXIS_LEFTX),
                    up(axis(SDL_CONTROLLER_AXIS_LEFTY)), (int16_t)axis(SDL_CONTROLLER_AXIS_RIGHTX), up(axis(SDL_CONTROLLER_AXIS_RIGHTY)));
}
} // namespace

// Opens the window and starts the renderer on a thread of its own. Called before the game starts (the ring must be
// enabled before the game creates its device). false: no window or no usable Vulkan (the host then runs headless).
bool host_window_open()
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0)
    {
        fnv_host_log("[sdl] cannot initialise video\n");
        return false;
    }
    g_win = SDL_CreateWindow("Fallout: New Vegas (recompiled)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
                             SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!g_win)
    {
        fnv_host_log("[sdl] cannot create the window\n");
        return false;
    }
    unsigned n = 0;
    SDL_Vulkan_GetInstanceExtensions(g_win, &n, nullptr);
    std::vector<const char*> exts(n);
    SDL_Vulkan_GetInstanceExtensions(g_win, &n, exts.data());
    int w, h;
    SDL_Vulkan_GetDrawableSize(g_win, &w, &h);
    RvkWindow rw{exts.data(), n, make_surface, nullptr, (uint32_t)w, (uint32_t)h};
    if (!rvk_init(rw)) return false;
    if (getenv("FNV_SHOW_FPS")) rvk_show_fps(atoi(getenv("FNV_SHOW_FPS")) != 0);   // the console reads fnv_settings.ini
    pal_d3d_enable_ring(128u << 20);
    fnv_host_spawn(renderer_thread, nullptr);
    if (!getenv("FNV_NO_AUDIO")) open_audio();
    for (int i = 0; i < SDL_NumJoysticks(); ++i) open_pad(i);
    return true;
}

// The window's event loop (the process's main thread: SDL wants its events there). Never returns.
// F12 releases or takes the mouse.
[[noreturn]] void host_window_loop()
{
    capture(true);
    for (;;)
    {
        SDL_Event e;
        poll_pad();                             // XInput is polled by the game: keep the state current (~200 Hz)
        if (!SDL_WaitEventTimeout(&e, 5)) continue;
        switch (e.type)
        {
        case SDL_CONTROLLERDEVICEADDED: open_pad(e.cdevice.which); break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (g_pad && e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad)))
            { SDL_GameControllerClose(g_pad); g_pad = nullptr; }
            break;
        case SDL_QUIT: _exit(0);
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
            {
                int w, h;
                SDL_Vulkan_GetDrawableSize(g_win, &w, &h);
                rvk_window_resized((uint32_t)w, (uint32_t)h);
            }
            else if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) capture(false);
            break;
        case SDL_KEYDOWN: case SDL_KEYUP:
            if (e.key.keysym.scancode == SDL_SCANCODE_F12) { if (e.type == SDL_KEYDOWN) capture(!g_captured); break; }
            if (e.key.repeat) break;
            if (int d = dik_of(e.key.keysym.scancode)) pal_input_key(d, e.type == SDL_KEYDOWN);
            break;
        case SDL_MOUSEMOTION:
            if (g_captured) pal_input_mouse(e.motion.xrel, e.motion.yrel, 0, -1, false);
            break;
        case SDL_MOUSEWHEEL:
            if (g_captured) pal_input_mouse(0, 0, e.wheel.y * 120, -1, false);
            break;
        case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
        {
            if (!g_captured) { if (e.type == SDL_MOUSEBUTTONDOWN) capture(true); break; }
            int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : e.button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
            if (b >= 0) pal_input_mouse(0, 0, 0, b, e.type == SDL_MOUSEBUTTONDOWN);
            break;
        }
        }
    }
}
