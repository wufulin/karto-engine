// Route C shared shell glue (adapted from LNPANDY/NX2Apple, MIT).
// Compiled into each game's DmGame<title ID>.framework (project-framework.yml DmShellGame) alongside dm/host,
// front_ios.m and Gen/embed.S. ShellMain.m sets environment variables, dlopens this framework, resolves
// dmgame_image_marker via dladdr(), and calls dm_glue_start_game / dm_glue_present_game / dm_glue_focus_event.
#import <UIKit/UIKit.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "front.h"
#include "ShellGlue.h"
#include <dlfcn.h>
#include <game_profile.h>

int dm_main(int argc, char **argv);   // dm/host/main.c compiled with -Dmain=dm_main
UIViewController *front_ios_root(void);
void front_ios_focus_event(int ev);
void front_ios_audio_session(void);

__attribute__((used, visibility("default"))) const int dm_glue_version = DM_GLUE_VERSION;

static char **g_argv;
static int g_argc;
static int g_boot_ok;

__attribute__((used, visibility("default")))
const char *dm_glue_start_game(const char *const *argv, int argc, const void *game_image) {
    if (argc < 2 || !game_image) return "The game's start arguments are incomplete.";
    Dl_info image;
    if (!dladdr(game_image, &image)) return "Cannot locate the game framework.";
    NSString *root = [NSString stringWithUTF8String:image.dli_fname].stringByDeletingLastPathComponent;
    NSString *profile = [root stringByAppendingPathComponent:@"dm/game_profile.tsv"];
    if (!dm_game_load_file(profile.fileSystemRepresentation)) return "Cannot load the game profile.";
    front_hud_env();
    dm_set_game_image_header(game_image);
    g_argc = argc;
    g_argv = calloc((size_t)argc + 1, sizeof(char *));
    if (!g_argv) return "Out of memory allocating launch arguments.";
    for (int i = 0; i < argc; i++) g_argv[i] = strdup(argv[i]);
    dm_host_preload_start(g_argc, g_argv);
    g_boot_ok = 1;
    return NULL;
}

__attribute__((used, visibility("default")))
void dm_glue_present_game(void *win) {
    UIWindow *window = (__bridge UIWindow *)win;
    if (!window) {
        fprintf(stderr, "[RED] shell: no window for the game view\n");
        return;
    }
    UIViewController *game = front_ios_root();
    window.rootViewController = game;
    [window makeKeyAndVisible];
}

__attribute__((used, visibility("default")))
void dm_glue_focus_event(int ev) {
    front_ios_focus_event(ev);
}

// ---- Symbols front_ios.m takes from main.m and Launcher.swift in single-game builds ----
static void *boot_thread(void *p) {
    (void)p;
    static char alt[65536];
    stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt};
    sigaltstack(&ss, 0);
    int rc = dm_main(g_argc, g_argv);
    fprintf(stderr, "boot: dm_main returned %d\n", rc);
    return NULL;
}

void front_ios_boot(void) {
    static int once;
    if (once++ || !g_boot_ok) return;
    front_ios_audio_session();
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 64u << 20);
    pthread_t t;
    pthread_create(&t, &a, boot_thread, NULL);
    pthread_detach(t);
}

// The shared shell controls the per-layer HUD. It has no standalone launcher preferences.
bool front_ios_hud_enabled_from_saved_choice(void) { return false; }
int front_ios_boot_ok(void) { return g_boot_ok; }
const char *front_ios_boot_message(void) { return NULL; }
const char *front_ios_device_check(void) { return NULL; }

// The shell already showed its own settings UI before Play; start the game immediately.
bool dm_show_launcher(void *view_controller, void (*done)(void)) {
    (void)view_controller;
    (void)done;
    return false;
}
