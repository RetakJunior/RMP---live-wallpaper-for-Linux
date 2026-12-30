#define _POSIX_C_SOURCE 200809L

#include "rmp.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

RmpLogLevel g_rmp_log_level = RMP_LOG_INFO;

void rmp_strlcpy(char *dst, const char *src, size_t dst_size) {
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) len = dst_size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

char *rmp_trim(char *s) {
    if (!s) return s;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

void rmp_log(RmpLogLevel level, const char *fmt, ...) {
    if (level > g_rmp_log_level) return;

    const char *tag = "INFO";
    switch (level) {
        case RMP_LOG_ERROR: tag = "ERROR"; break;
        case RMP_LOG_WARN:  tag = "WARN";  break;
        case RMP_LOG_INFO:  tag = "INFO";  break;
        case RMP_LOG_DEBUG: tag = "DEBUG"; break;
    }

    time_t now = time(NULL);
    struct tm tmbuf;
    localtime_r(&now, &tmbuf);
    char ts[32];
    strftime(ts, sizeof(ts), "%H:%M:%S", &tmbuf);

    fprintf(stderr, "[%s] [RMP %s] ", ts, tag);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

int rmp_ensure_dir(const char *path) {
    if (!path || !*path) return -1;
    char tmp[RMP_MAX_PATH];
    rmp_strlcpy(tmp, path, sizeof(tmp));
    size_t len = strlen(tmp);
    if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

int rmp_get_config_dir(char *buf, size_t len) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        return snprintf(buf, len, "%s/rmp", xdg) < (int)len ? 0 : -1;
    }
    const char *home = getenv("HOME");
    if (!home || !*home) home = "/tmp";
    return snprintf(buf, len, "%s/.config/rmp", home) < (int)len ? 0 : -1;
}

int rmp_get_config_path(char *buf, size_t len) {
    char dir[RMP_MAX_PATH];
    if (rmp_get_config_dir(dir, sizeof(dir)) != 0) return -1;
    return snprintf(buf, len, "%s/config.ini", dir) < (int)len ? 0 : -1;
}

int rmp_get_socket_path(char *buf, size_t len) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && *rt) {
        return snprintf(buf, len, "%s/rmp.sock", rt) < (int)len ? 0 : -1;
    }
    return snprintf(buf, len, "/tmp/rmp-%u.sock", (unsigned)getuid()) < (int)len ? 0 : -1;
}

int rmp_get_pid_path(char *buf, size_t len) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && *rt) {
        return snprintf(buf, len, "%s/rmp.pid", rt) < (int)len ? 0 : -1;
    }
    return snprintf(buf, len, "/tmp/rmp-%u.pid", (unsigned)getuid()) < (int)len ? 0 : -1;
}

int rmp_get_autostart_path(char *buf, size_t len) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        return snprintf(buf, len, "%s/autostart/rmp.desktop", xdg) < (int)len ? 0 : -1;
    }
    const char *home = getenv("HOME");
    if (!home || !*home) home = "/tmp";
    return snprintf(buf, len, "%s/.config/autostart/rmp.desktop", home) < (int)len ? 0 : -1;
}

const char *rmp_mode_to_str(RmpMonitorMode m) {
    switch (m) {
        case RMP_MODE_CLONE: return "clone";
        case RMP_MODE_SPAN:  return "span";
        default:             return "per-monitor";
    }
}

RmpMonitorMode rmp_str_to_mode(const char *s) {
    if (!s) return RMP_MODE_PER_MONITOR;
    if (strcasecmp(s, "clone") == 0 || strcasecmp(s, "mirror") == 0) return RMP_MODE_CLONE;
    if (strcasecmp(s, "span") == 0 || strcasecmp(s, "extend") == 0) return RMP_MODE_SPAN;
    return RMP_MODE_PER_MONITOR;
}

const char *rmp_scale_to_str(RmpScaleMode s) {
    switch (s) {
        case RMP_SCALE_FIT:     return "fit";
        case RMP_SCALE_STRETCH: return "stretch";
        case RMP_SCALE_CENTER:  return "center";
        default:                return "fill";
    }
}

RmpScaleMode rmp_str_to_scale(const char *s) {
    if (!s) return RMP_SCALE_FILL;
    if (strcasecmp(s, "fit") == 0 || strcasecmp(s, "contain") == 0) return RMP_SCALE_FIT;
    if (strcasecmp(s, "stretch") == 0) return RMP_SCALE_STRETCH;
    if (strcasecmp(s, "center") == 0 || strcasecmp(s, "unscaled") == 0) return RMP_SCALE_CENTER;
    return RMP_SCALE_FILL;
}

const char *rmp_preset_to_str(RmpPreset p) {
    switch (p) {
        case RMP_PRESET_LOSSLESS: return "lossless";
        case RMP_PRESET_ECO:      return "eco";
        default:                  return "balanced";
    }
}

RmpPreset rmp_str_to_preset(const char *s) {
    if (!s) return RMP_PRESET_BALANCED;
    if (strcasecmp(s, "lossless") == 0 || strcasecmp(s, "ultra") == 0 || strcasecmp(s, "8k") == 0) return RMP_PRESET_LOSSLESS;
    if (strcasecmp(s, "eco") == 0 || strcasecmp(s, "low") == 0 || strcasecmp(s, "power") == 0) return RMP_PRESET_ECO;
    return RMP_PRESET_BALANCED;
}

const char *rmp_layer_to_str(RmpLayerMode l) {
    switch (l) {
        case RMP_LAYER_ABOVE_DESKTOP: return "above-desktop";
        case RMP_LAYER_DESKTOP:       return "desktop";
        case RMP_LAYER_BELOW:         return "below";
        case RMP_LAYER_ROOT:          return "root";
        default:                      return "auto";
    }
}

RmpLayerMode rmp_str_to_layer(const char *s) {
    if (!s) return RMP_LAYER_AUTO;
    if (strcasecmp(s, "above-desktop") == 0 || strcasecmp(s, "above") == 0) return RMP_LAYER_ABOVE_DESKTOP;
    if (strcasecmp(s, "desktop") == 0) return RMP_LAYER_DESKTOP;
    if (strcasecmp(s, "below") == 0) return RMP_LAYER_BELOW;
    if (strcasecmp(s, "root") == 0) return RMP_LAYER_ROOT;
    return RMP_LAYER_AUTO;
}

const char *rmp_loglevel_to_str(RmpLogLevel l) {
    switch (l) {
        case RMP_LOG_ERROR: return "error";
        case RMP_LOG_WARN:  return "warn";
        case RMP_LOG_DEBUG: return "debug";
        default:            return "info";
    }
}

RmpLogLevel rmp_str_to_loglevel(const char *s) {
    if (!s) return RMP_LOG_INFO;
    if (strcasecmp(s, "error") == 0) return RMP_LOG_ERROR;
    if (strcasecmp(s, "warn") == 0 || strcasecmp(s, "warning") == 0) return RMP_LOG_WARN;
    if (strcasecmp(s, "debug") == 0) return RMP_LOG_DEBUG;
    return RMP_LOG_INFO;
}

static bool parse_bool(const char *s, bool fallback) {
    if (!s || !*s) return fallback;
    if (strcasecmp(s, "true") == 0 || strcasecmp(s, "yes") == 0 ||
        strcasecmp(s, "on") == 0 || strcmp(s, "1") == 0) return true;
    if (strcasecmp(s, "false") == 0 || strcasecmp(s, "no") == 0 ||
        strcasecmp(s, "off") == 0 || strcmp(s, "0") == 0) return false;
    return fallback;
}

void rmp_config_defaults(RmpConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = RMP_MODE_PER_MONITOR;
    cfg->scale = RMP_SCALE_FILL;
    cfg->preset = RMP_PRESET_BALANCED;
    cfg->layer = RMP_LAYER_AUTO;
    rmp_strlcpy(cfg->hwdec, "auto-safe", sizeof(cfg->hwdec));
    rmp_strlcpy(cfg->vo, "auto", sizeof(cfg->vo));
    cfg->fps_limit = 0;
    cfg->mute = true;
    cfg->volume = 100;
    cfg->pause_fullscreen = true;
    cfg->pause_maximized = false;
    cfg->pause_battery = false;
    cfg->pause_all_on_fullscreen = false;
    rmp_strlcpy(cfg->language, "auto", sizeof(cfg->language));
    cfg->autostart = false;
    cfg->log_level = RMP_LOG_INFO;
    cfg->override_count = 0;
}

void rmp_config_set_monitor_video(RmpConfig *cfg, const char *mon_name, const char *video) {
    if (!cfg || !mon_name || !*mon_name) return;
    for (int i = 0; i < cfg->override_count; i++) {
        if (strcmp(cfg->overrides[i].name, mon_name) == 0) {
            if (!video || !*video) {
                /* remove entry */
                for (int j = i; j < cfg->override_count - 1; j++) {
                    cfg->overrides[j] = cfg->overrides[j + 1];
                }
                cfg->override_count--;
            } else {
                rmp_strlcpy(cfg->overrides[i].video, video, sizeof(cfg->overrides[i].video));
            }
            return;
        }
    }
    if (video && *video && cfg->override_count < RMP_MAX_MONITORS) {
        rmp_strlcpy(cfg->overrides[cfg->override_count].name, mon_name,
                    sizeof(cfg->overrides[cfg->override_count].name));
        rmp_strlcpy(cfg->overrides[cfg->override_count].video, video,
                    sizeof(cfg->overrides[cfg->override_count].video));
        cfg->override_count++;
    }
}

const char *rmp_config_video_for_monitor(const RmpConfig *cfg, const char *mon_name) {
    if (!cfg) return "";
    if (cfg->mode == RMP_MODE_PER_MONITOR && mon_name && *mon_name) {
        for (int i = 0; i < cfg->override_count; i++) {
            if (strcmp(cfg->overrides[i].name, mon_name) == 0 && cfg->overrides[i].video[0]) {
                return cfg->overrides[i].video;
            }
        }
    }
    return cfg->video;
}

int rmp_config_load(RmpConfig *cfg, const char *path) {
    char default_path[RMP_MAX_PATH];
    if (!path || !*path) {
        if (rmp_get_config_path(default_path, sizeof(default_path)) != 0) return -1;
        path = default_path;
    }

    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    char section[64] = "general";
    char line[RMP_MAX_LINE];
    while (fgets(line, sizeof(line), fp)) {
        char *s = rmp_trim(line);
        if (!*s || *s == '#' || *s == ';') continue;

        if (*s == '[') {
            char *end = strchr(s, ']');
            if (end) {
                *end = '\0';
                rmp_strlcpy(section, rmp_trim(s + 1), sizeof(section));
            }
            continue;
        }

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = rmp_trim(s);
        char *val = rmp_trim(eq + 1);

        if (strcasecmp(section, "monitors") == 0) {
            if (*key && *val) {
                rmp_config_set_monitor_video(cfg, key, val);
            }
            continue;
        }

        if (strcmp(key, "video") == 0) {
            rmp_strlcpy(cfg->video, val, sizeof(cfg->video));
        } else if (strcmp(key, "mode") == 0) {
            cfg->mode = rmp_str_to_mode(val);
        } else if (strcmp(key, "scale") == 0) {
            cfg->scale = rmp_str_to_scale(val);
        } else if (strcmp(key, "preset") == 0) {
            cfg->preset = rmp_str_to_preset(val);
        } else if (strcmp(key, "layer") == 0) {
            cfg->layer = rmp_str_to_layer(val);
        } else if (strcmp(key, "hwdec") == 0) {
            rmp_strlcpy(cfg->hwdec, val, sizeof(cfg->hwdec));
        } else if (strcmp(key, "vo") == 0) {
            rmp_strlcpy(cfg->vo, val, sizeof(cfg->vo));
        } else if (strcmp(key, "fps_limit") == 0) {
            int f = atoi(val);
            cfg->fps_limit = (f < 0) ? 0 : (f > 360 ? 360 : f);
        } else if (strcmp(key, "mute") == 0) {
            cfg->mute = parse_bool(val, cfg->mute);
        } else if (strcmp(key, "volume") == 0) {
            int v = atoi(val);
            cfg->volume = (v < 0) ? 0 : (v > 100 ? 100 : v);
        } else if (strcmp(key, "pause_fullscreen") == 0) {
            cfg->pause_fullscreen = parse_bool(val, cfg->pause_fullscreen);
        } else if (strcmp(key, "pause_maximized") == 0) {
            cfg->pause_maximized = parse_bool(val, cfg->pause_maximized);
        } else if (strcmp(key, "pause_battery") == 0) {
            cfg->pause_battery = parse_bool(val, cfg->pause_battery);
        } else if (strcmp(key, "pause_all_on_fullscreen") == 0) {
            cfg->pause_all_on_fullscreen = parse_bool(val, cfg->pause_all_on_fullscreen);
        } else if (strcmp(key, "language") == 0) {
            rmp_strlcpy(cfg->language, val, sizeof(cfg->language));
        } else if (strcmp(key, "autostart") == 0) {
            cfg->autostart = parse_bool(val, cfg->autostart);
        } else if (strcmp(key, "log_level") == 0) {
            cfg->log_level = rmp_str_to_loglevel(val);
        }
    }

    fclose(fp);
    return 0;
}

int rmp_config_save(const RmpConfig *cfg, const char *path) {
    char default_path[RMP_MAX_PATH];
    char dir[RMP_MAX_PATH];

    if (!path || !*path) {
        if (rmp_get_config_dir(dir, sizeof(dir)) != 0) return -1;
        rmp_ensure_dir(dir);
        if (rmp_get_config_path(default_path, sizeof(default_path)) != 0) return -1;
        path = default_path;
    } else {
        rmp_strlcpy(dir, path, sizeof(dir));
        char *slash = strrchr(dir, '/');
        if (slash && slash != dir) {
            *slash = '\0';
            rmp_ensure_dir(dir);
        }
    }

    char tmp_path[RMP_MAX_PATH + 8];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) return -1;

    fprintf(fp, "# RMP Live Wallpaper v%s Configuration\n", RMP_VERSION);
    fprintf(fp, "[general]\n");
    fprintf(fp, "video=%s\n", cfg->video);
    fprintf(fp, "mode=%s\n", rmp_mode_to_str(cfg->mode));
    fprintf(fp, "scale=%s\n", rmp_scale_to_str(cfg->scale));
    fprintf(fp, "preset=%s\n", rmp_preset_to_str(cfg->preset));
    fprintf(fp, "layer=%s\n", rmp_layer_to_str(cfg->layer));
    fprintf(fp, "hwdec=%s\n", cfg->hwdec);
    fprintf(fp, "vo=%s\n", cfg->vo);
    fprintf(fp, "fps_limit=%d\n", cfg->fps_limit);
    fprintf(fp, "mute=%s\n", cfg->mute ? "true" : "false");
    fprintf(fp, "volume=%d\n", cfg->volume);
    fprintf(fp, "pause_fullscreen=%s\n", cfg->pause_fullscreen ? "true" : "false");
    fprintf(fp, "pause_maximized=%s\n", cfg->pause_maximized ? "true" : "false");
    fprintf(fp, "pause_battery=%s\n", cfg->pause_battery ? "true" : "false");
    fprintf(fp, "pause_all_on_fullscreen=%s\n", cfg->pause_all_on_fullscreen ? "true" : "false");
    fprintf(fp, "language=%s\n", cfg->language);
    fprintf(fp, "autostart=%s\n", cfg->autostart ? "true" : "false");
    fprintf(fp, "log_level=%s\n", rmp_loglevel_to_str(cfg->log_level));

    fprintf(fp, "\n[monitors]\n");
    for (int i = 0; i < cfg->override_count; i++) {
        if (cfg->overrides[i].name[0] && cfg->overrides[i].video[0]) {
            fprintf(fp, "%s=%s\n", cfg->overrides[i].name, cfg->overrides[i].video);
        }
    }

    if (fclose(fp) != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

bool rmp_autostart_enabled(void) {
    char path[RMP_MAX_PATH];
    if (rmp_get_autostart_path(path, sizeof(path)) != 0) return false;
    return access(path, F_OK) == 0;
}

int rmp_autostart_set(bool enable, const char *exe_path) {
    char path[RMP_MAX_PATH];
    if (rmp_get_autostart_path(path, sizeof(path)) != 0) return -1;

    if (!enable) {
        if (unlink(path) != 0 && errno != ENOENT) return -1;
        return 0;
    }

    char dir[RMP_MAX_PATH];
    rmp_strlcpy(dir, path, sizeof(dir));
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        rmp_ensure_dir(dir);
    }

    const char *appimage = getenv("APPIMAGE");
    const char *cmd = (appimage && *appimage) ? appimage : (exe_path && *exe_path ? exe_path : "rmp");

    FILE *fp = fopen(path, "w");
    if (!fp) return -1;
    fprintf(fp,
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=RMP Live Wallpaper\n"
        "Comment=Ultra-lightweight 4K/8K Live Wallpaper Engine for Linux\n"
        "Exec=\"%s\" start\n"
        "Icon=rmp\n"
        "Terminal=false\n"
        "Categories=Utility;Graphics;\n"
        "X-GNOME-Autostart-enabled=true\n"
        "X-GNOME-Autostart-Delay=2\n",
        cmd);
    fclose(fp);
    return 0;
}
