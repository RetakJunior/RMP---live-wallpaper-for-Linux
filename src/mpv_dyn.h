#ifndef RMP_MPV_DYN_H
#define RMP_MPV_DYN_H

#include "rmp.h"
#include <sys/types.h>

typedef struct RmpPlayer RmpPlayer;

typedef enum {
    RMP_BACKEND_NONE = 0,
    RMP_BACKEND_LIBMPV,
    RMP_BACKEND_CLI
} RmpBackendType;

/* Probe what playback backend is available without opening a window */
RmpBackendType rmp_mpv_probe(char *info, size_t info_len);

/* Create and start playback embedded into X11 window `wid` */
RmpPlayer *rmp_player_create(unsigned long wid, const RmpConfig *cfg, const char *video_path);

/* Live control operations (zero flicker, no restart when using libmpv) */
int rmp_player_load_file(RmpPlayer *p, const char *video_path);
int rmp_player_set_pause(RmpPlayer *p, bool paused);
int rmp_player_set_mute(RmpPlayer *p, bool mute);
int rmp_player_set_volume(RmpPlayer *p, int volume);
int rmp_player_set_scale(RmpPlayer *p, RmpScaleMode scale);
int rmp_player_apply_preset(RmpPlayer *p, const RmpConfig *cfg);

/* Non-blocking event pump; returns false if fatal playback error / exited */
bool rmp_player_poll(RmpPlayer *p);

/* Fetch current runtime stats (hwdec, width, height, fps) */
void rmp_player_get_stats(RmpPlayer *p, char *buf, size_t len);

/* Destroy player cleanly */
void rmp_player_destroy(RmpPlayer *p);

#endif /* RMP_MPV_DYN_H */
