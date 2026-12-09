/* settings.ini / controls.ini reader and writer. MIT licensed. */
#include "settings.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_set;
static char ini_path[600], ctl_path[600];

static void defaults(void) {
    memset(&g_set, 0, sizeof g_set);
    g_set.layout = LAYOUT_STACKED; g_set.window_scale = 2; g_set.integer_scaling = 0; g_set.smooth = 0;
    g_set.volume = 100; g_set.pause_unfocused = 0;
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s); while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

void settings_load(const char *dir) {
    defaults();
    snprintf(ini_path, sizeof ini_path, "%s/settings.ini", dir);
    FILE *f = fopen(ini_path, "r"); if (!f) return;
    char line[700];
    while (fgets(line, sizeof line, f)) {
        char *t = trim(line); if (!*t || *t == '#') continue;
        char *eq = strchr(t, '='); if (!eq) continue;
        *eq = 0; char *k = trim(t), *v = trim(eq + 1); int n = atoi(v);
        if (!strcmp(k, "layout")) g_set.layout = !strcmp(v, "side_by_side") ? LAYOUT_SIDE : LAYOUT_STACKED;
        else if (!strcmp(k, "window_scale")) g_set.window_scale = n < 1 ? 1 : n > 8 ? 8 : n;
        else if (!strcmp(k, "integer_scaling")) g_set.integer_scaling = n != 0;
        else if (!strcmp(k, "smooth")) g_set.smooth = n != 0;
        else if (!strcmp(k, "fullscreen")) g_set.fullscreen = n != 0;
        else if (!strcmp(k, "swap_screens")) g_set.swap_screens = n != 0;
        else if (!strcmp(k, "volume")) g_set.volume = n < 0 ? 0 : n > 100 ? 100 : n;
        else if (!strcmp(k, "mute")) g_set.mute = n != 0;
        else if (!strcmp(k, "show_fps")) g_set.show_fps = n != 0;
        else if (!strcmp(k, "pause_unfocused")) g_set.pause_unfocused = n != 0;
        else if (!strcmp(k, "rom")) snprintf(g_set.rom, sizeof g_set.rom, "%s", v);
    }
    fclose(f);
}

void settings_save(void) {
    if (!ini_path[0]) return;
    FILE *f = fopen(ini_path, "w"); if (!f) return;
    fprintf(f, "# Dragon Ball Z - Attack of the Saiyans Enhanced: settings. The game saves this when you change something in the menu.\n");
    fprintf(f, "# layout: stacked or side_by_side (F2)\nlayout = %s\n", g_set.layout == LAYOUT_SIDE ? "side_by_side" : "stacked");
    fprintf(f, "# window size: 1 to 8 times the DS screens (F3)\nwindow_scale = %d\n", g_set.window_scale);
    fprintf(f, "# only whole-number zoom steps (sharp pixels, black borders): 0 or 1\ninteger_scaling = %d\n", g_set.integer_scaling);
    fprintf(f, "# smooth (filtered) scaling instead of crisp pixels: 0 or 1\nsmooth = %d\n", g_set.smooth);
    fprintf(f, "# start in fullscreen (F11): 0 or 1\nfullscreen = %d\n", g_set.fullscreen);
    fprintf(f, "# the screens trade places (F9): 0 or 1\nswap_screens = %d\n", g_set.swap_screens);
    fprintf(f, "# volume 0 to 100, and mute (audio is not emulated yet)\nvolume = %d\nmute = %d\n", g_set.volume, g_set.mute);
    fprintf(f, "# show the frame rate in the window title: 0 or 1\nshow_fps = %d\n", g_set.show_fps);
    fprintf(f, "# pause while the window is in the background: 0 or 1\npause_unfocused = %d\n", g_set.pause_unfocused);
    fprintf(f, "# path of your ROM; empty = the first .nds in the rom folder next to game\nrom = %s\n", g_set.rom);
    fclose(f);
}

/* ---------------------------------------------------------------- controls ---- */
const char *const k_names[K_COUNT] = { "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L", "X", "Y" };
static const SDL_Scancode k_default[K_COUNT] = { SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RETURN, SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT,
                                                 SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_W, SDL_SCANCODE_Q, SDL_SCANCODE_S, SDL_SCANCODE_A };
int k_scancode[K_COUNT];

void controls_load(const char *dir) {
    for (int i = 0; i < K_COUNT; i++) k_scancode[i] = k_default[i];
    snprintf(ctl_path, sizeof ctl_path, "%s/controls.ini", dir);
    FILE *f = fopen(ctl_path, "r");
    if (!f) {                                                    /* write the defaults so they can be edited */
        f = fopen(ctl_path, "w"); if (!f) return;
        fprintf(f, "# Keyboard controls: DS button = key name (as in SDL: Return, Right Shift, Left, Q, ...). Mouse = touch screen.\n");
        for (int i = 0; i < K_COUNT; i++) fprintf(f, "%s = %s\n", k_names[i], SDL_GetScancodeName(k_default[i]));
        fclose(f); return;
    }
    char line[300];
    while (fgets(line, sizeof line, f)) {
        char *t = trim(line); if (!*t || *t == '#') continue;
        char *eq = strchr(t, '='); if (!eq) continue; *eq = 0; char *k = trim(t), *v = trim(eq + 1);
        for (int i = 0; i < K_COUNT; i++) if (!SDL_strcasecmp(k, k_names[i])) { SDL_Scancode sc = SDL_GetScancodeFromName(v); if (sc != SDL_SCANCODE_UNKNOWN) k_scancode[i] = sc; }
    }
    fclose(f);
}

const char *controls_describe(void) {
    static char buf[1400]; int n = 0;
    n += snprintf(buf + n, sizeof buf - n, "DS buttons (edit controls.ini to change):\n\n");
    for (int i = 0; i < K_COUNT; i++) n += snprintf(buf + n, sizeof buf - n, "  %-7s %s\n", k_names[i], SDL_GetScancodeName((SDL_Scancode)k_scancode[i]));
    n += snprintf(buf + n, sizeof buf - n, "\nMouse (left button): touch screen\n\nP pause   Tab fast forward   F2 layout   F3 window size\nF9 swap screens   F11 fullscreen   F12 screenshot   Ctrl+R reset");
    return buf;
}
