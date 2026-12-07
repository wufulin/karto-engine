// Route C shared shell glue contract (adapted from LNPANDY/NX2Apple, MIT).
// Exported by each game's DmGame<title ID>.framework for the Karto iOS shell to look up via dlsym() at launch.
#pragma once

#define DM_GLUE_VERSION 1

typedef const char *(*dm_glue_start_fn)(const char *const *argv, int argc, const void *game_image);
typedef void (*dm_glue_present_fn)(void *window);
typedef void (*dm_glue_focus_fn)(int ev);
