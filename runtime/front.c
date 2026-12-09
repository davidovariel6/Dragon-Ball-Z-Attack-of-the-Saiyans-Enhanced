/* SDL3 front end: window, keyboard/mouse input, frame pacing around the dual-CPU machine. MIT licensed.
   usage: dbz <extracted-dir> <rom.nds> [save-file]      (Tab = fast forward, F12 = screenshot, Esc = quit) */
#include "machine.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t load(const char *dir, const char *name, uint8_t *dst, size_t max) {
    char path[600]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    size_t n = fread(dst, 1, max, f); fclose(f); return n;
}

static void run_frame(void) {
    for (int line = 0; line < 263; line++) {
        for (int k = 0; k < 16; k++) {                          /* fine interleaving: the CPUs poll each other */
            cpu_run_slice(&arm9_ctx, 50);
            cpu_run_slice(&arm7_ctx, 25);
        }
        machine_tick();
    }
}

static void poll_keys(void) {
    const bool *k = SDL_GetKeyboardState(NULL);
    uint16_t keys = 0, ext = 0;
    if (k[SDL_SCANCODE_X]) keys |= 1 << 0;                      /* A */
    if (k[SDL_SCANCODE_Z]) keys |= 1 << 1;                      /* B */
    if (k[SDL_SCANCODE_BACKSPACE] || k[SDL_SCANCODE_RSHIFT]) keys |= 1 << 2;   /* Select */
    if (k[SDL_SCANCODE_RETURN]) keys |= 1 << 3;                 /* Start */
    if (k[SDL_SCANCODE_RIGHT]) keys |= 1 << 4;
    if (k[SDL_SCANCODE_LEFT]) keys |= 1 << 5;
    if (k[SDL_SCANCODE_UP]) keys |= 1 << 6;
    if (k[SDL_SCANCODE_DOWN]) keys |= 1 << 7;
    if (k[SDL_SCANCODE_W]) keys |= 1 << 8;                      /* R */
    if (k[SDL_SCANCODE_Q]) keys |= 1 << 9;                      /* L */
    if (k[SDL_SCANCODE_S]) ext |= 1 << 0;                       /* X */
    if (k[SDL_SCANCODE_A]) ext |= 1 << 1;                       /* Y */
    host_keys = keys; host_ext = ext;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: dbz <extracted-dir> <rom.nds> [save-file]\n"); return 2; }
    const char *dir = argv[1];
    load(dir, "arm9.bin", ram, 0x400000);
    load(dir, "arm7.bin", ram + 0x380000, 0x80000);
    load(dir, "header.bin", ram + 0x3FFE00, 0x200);
    uint32_t chip = 0x00000FC2; memcpy(ram + 0x3FF800, &chip, 4); memcpy(ram + 0x3FFC00, &chip, 4);
    uint16_t boot = 1; memcpy(ram + 0x3FFC40, &boot, 2);
    FILE *rom = fopen(argv[2], "rb"); if (!rom) { perror("rom"); return 2; }
    rt_card_set_rom(rom);
    wramcnt = 3;
    rt_eeprom_init(argc > 3 ? argv[3] : "saves/dbz.sav");
    arm9_init(); arm7_init();

    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 3; }
    SDL_Window *win = SDL_CreateWindow("Dragon Ball Z - Attack of the Saiyans Enhanced", 512, 768, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, NULL) : NULL;
    if (!ren) { fprintf(stderr, "window/renderer: %s\n", SDL_GetError()); return 3; }
    SDL_SetRenderLogicalPresentation(ren, 256, 384, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 256, 384);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    static uint32_t fb[256 * 384];

    const Uint64 frame_ns = 1000000000ull * 263 * 355 * 6 / 33513982ull;   /* 59.8261 Hz: 263 lines x 355 dots x 6 cycles at 33.514 MHz */
    Uint64 next = SDL_GetTicksNS(), fps_t = next; unsigned fps_n = 0;
    int running = 1, mouse = 0; Uint64 t_emu = 0, t_ren = 0;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT || (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_ESCAPE)) running = 0;
            if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_F12) {
                extern void rt_dump_screens(const char *); rt_dump_screens("shot");
            }
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP || ev.type == SDL_EVENT_MOUSE_MOTION) {
                SDL_ConvertEventToRenderCoordinates(ren, &ev);
                float x = ev.type == SDL_EVENT_MOUSE_MOTION ? ev.motion.x : ev.button.x, y = ev.type == SDL_EVENT_MOUSE_MOTION ? ev.motion.y : ev.button.y;
                if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) mouse = 1;
                if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) mouse = 0;
                int tx = (int)x, ty = (int)y - 192;
                if (tx < 0) tx = 0; if (tx > 255) tx = 255; if (ty < 0) ty = 0; if (ty > 191) ty = 191;
                touch_x = tx; touch_y = ty;
            }
        }
        touch_down = mouse;
        poll_keys();
        Uint64 t0 = SDL_GetTicksNS(); run_frame(); Uint64 t1 = SDL_GetTicksNS();
        rt_render_screens(fb, fb + 256 * 192); Uint64 t2 = SDL_GetTicksNS(); t_emu += t1 - t0; t_ren += t2 - t1;
        SDL_UpdateTexture(tex, NULL, fb, 256 * 4);
        SDL_RenderClear(ren);
        SDL_RenderTexture(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        if (SDL_GetKeyboardState(NULL)[SDL_SCANCODE_TAB]) next = SDL_GetTicksNS();      /* fast forward: no pacing */
        else { next += frame_ns; Uint64 now = SDL_GetTicksNS(); if (next > now) SDL_DelayPrecise(next - now); else if (now - next > 4 * frame_ns) next = now; }
        fps_n++;
        if (SDL_GetTicksNS() - fps_t >= 1000000000ull) { char t[128]; snprintf(t, sizeof t, "Dragon Ball Z - Attack of the Saiyans Enhanced  [%u fps]", fps_n); SDL_SetWindowTitle(win, t); if (getenv("DBZ_PROF")) fprintf(stderr, "emu %.1f ms/frame, render %.1f ms/frame\n", t_emu / 1e6 / fps_n, t_ren / 1e6 / fps_n); t_emu = t_ren = 0; fps_n = 0; fps_t = SDL_GetTicksNS(); }
    }
    rt_eeprom_flush();
    SDL_Quit();
    return 0;
}
