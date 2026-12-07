// The DmGame framework's marker symbol for Route C shared shell (adapted from LNPANDY/NX2Apple, MIT).
// The framework carries the game's rewritten modules in Mach-O sections (Gen/embed.S); dlopen()ing it maps
// those sections and the shell finds this marker with dlsym() + dladdr() to hand the framework's mach header
// to dm_set_game_image_header().
#include <stdint.h>

__attribute__((used, visibility("default")))
const char dmgame_image_marker[] = "DmGame";
