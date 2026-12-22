// C interface of the iOS engine library (see KofuBridge.cpp). Every call must
// come from the same thread.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Once, on the main thread, before krkr2_ios_start (SDL's video system
// needs it). Null on success, else an error message to free.
char *krkr2_ios_prepare(void);
// Start a game (folder with startup.tjs, or .xp3). Null on success, else an
// error message to free with krkr2_ios_free.
char *krkr2_ios_start(const char *resources, const char *writable,
                      const char *game);
// A control command; returns {"result":...} or {"error":"..."} (free it).
char *krkr2_ios_command(const char *method, const char *params);
// Advance game time by `frames` frames.
void krkr2_ios_step(int frames);
// Last presented frame (RGBA, top row first) or null; valid until next call.
const void *krkr2_ios_frame(unsigned *width, unsigned *height,
                            uint64_t *serial);
int krkr2_ios_live(void);
// Why the game ended when an error ended it, else null (free it).
char *krkr2_ios_error(void);
void krkr2_ios_stop(void);
void krkr2_ios_free(char *text);

#ifdef __cplusplus
}
#endif
