/* PC: the videos (platform.h plat_movie_*) are not played yet - the PC has no H.264 decoder
 * in the build (the Vita uses its own, movie_vita.c). Callers skip the video. */
#include "platform.h"

int      plat_movie_open(const char *rel_path) { (void)rel_path; return -1; }
int      plat_movie_update(void) { return 0; }
unsigned plat_movie_texture(int *w, int *h) { (void)w; (void)h; return 0; }
void     plat_movie_loop(int on) { (void)on; }
uint64_t plat_movie_time_ms(void) { return 0; }
void     plat_movie_close(void) {}
