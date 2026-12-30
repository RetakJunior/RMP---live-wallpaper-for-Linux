#ifndef RMP_H
#define RMP_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>

#define RMP_NAME       "RMP"
#define RMP_FULL_NAME  "RMP Live Wallpaper"
#define RMP_VERSION    "1.0"
#define RMP_REPO_URL   "https://github.com/RetakJunior/RMP---live-wallpaper-for-Linux"

#define RMP_MAX_MONITORS 16
#define RMP_MAX_PATH     PATH_MAX
#define RMP_MAX_NAME     128
#define RMP_MAX_LINE     4096

typedef enum {
    RMP_MODE_PER_MONITOR = 0,
    RMP_MODE_CLONE,
    RMP_MODE_SPAN
} RmpMonitorMode;

typedef enum {
    RMP_SCALE_FILL = 0,   /* cover / crop to fill monitor (no black bars) */
    RMP_SCALE_FIT,        /* contain / lossless full frame */
    RMP_SCALE_STRETCH,    /* stretch ignoring aspect ratio */
    RMP_SCALE_CENTER      /* 1:1 unscaled centered */
} RmpScaleMode;

typedef enum {
    RMP_PRESET_BALANCED = 0,
    RMP_PRESET_LOSSLESS,
    RMP_PRESET_ECO
} RmpPreset;

typedef enum {
    RMP_LAYER_AUTO = 0,
    RMP_LAYER_ABOVE_DESKTOP,
    RMP_LAYER_DESKTOP,
    RMP_LAYER_BELOW,
    RMP_LAYER_ROOT
} RmpLayerMode;

typedef enum {
    RMP_LOG_ERROR = 0,
    RMP_LOG_WARN,
    RMP_LOG_INFO,
    RMP_LOG_DEBUG
} RmpLogLevel;

typedef struct {
    char name[RMP_MAX_NAME];
    char video[RMP_MAX_PATH];
} RmpMonitorOverride;

typedef struct {
    char video[RMP_MAX_PATH];
    RmpMonitorMode mode;
    RmpScaleMode scale;
    RmpPreset preset;
    RmpLayerMode layer;
    char hwdec[64];
    char vo[64];
    int fps_limit;
    bool mute;
    int volume;
    bool pause_fullscreen;
    bool pause_maximized;
    bool pause_battery;
    bool pause_all_on_fullscreen;
    char language[16];
    bool autostart;
    RmpLogLevel log_level;

    RmpMonitorOverride overrides[RMP_MAX_MONITORS];
    int override_count;
} RmpConfig;

typedef struct {
    char name[RMP_MAX_NAME];
    int x;
    int y;
    int width;
    int height;
    double refresh_hz;
    bool primary;
} RmpMonitor;

/* Logging */
extern RmpLogLevel g_rmp_log_level;
void rmp_log(RmpLogLevel level, const char *fmt, ...);

/* Paths */
int rmp_get_config_dir(char *buf, size_t len);
int rmp_get_config_path(char *buf, size_t len);
int rmp_get_socket_path(char *buf, size_t len);
int rmp_get_pid_path(char *buf, size_t len);
int rmp_get_autostart_path(char *buf, size_t len);
int rmp_ensure_dir(const char *path);

/* Config helpers */
void rmp_config_defaults(RmpConfig *cfg);
int rmp_config_load(RmpConfig *cfg, const char *path);
int rmp_config_save(const RmpConfig *cfg, const char *path);
const char *rmp_config_video_for_monitor(const RmpConfig *cfg, const char *mon_name);
void rmp_config_set_monitor_video(RmpConfig *cfg, const char *mon_name, const char *video);

/* Enum <-> string conversions */
const char *rmp_mode_to_str(RmpMonitorMode m);
RmpMonitorMode rmp_str_to_mode(const char *s);
const char *rmp_scale_to_str(RmpScaleMode s);
RmpScaleMode rmp_str_to_scale(const char *s);
const char *rmp_preset_to_str(RmpPreset p);
RmpPreset rmp_str_to_preset(const char *s);
const char *rmp_layer_to_str(RmpLayerMode l);
RmpLayerMode rmp_str_to_layer(const char *s);
const char *rmp_loglevel_to_str(RmpLogLevel l);
RmpLogLevel rmp_str_to_loglevel(const char *s);

/* String helpers */
void rmp_strlcpy(char *dst, const char *src, size_t dst_size);
char *rmp_trim(char *s);

/* Autostart */
int rmp_autostart_set(bool enable, const char *exe_path);
bool rmp_autostart_enabled(void);

/* Wayland helper */
bool rmp_is_wayland_session(void);
int rmp_wayland_run(const RmpConfig *cfg, const char *exe_path);

#endif /* RMP_H */
