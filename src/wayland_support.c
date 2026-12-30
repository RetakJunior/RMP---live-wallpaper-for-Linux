#define _POSIX_C_SOURCE 200809L

#include "rmp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

bool rmp_is_wayland_session(void) {
    const char *wl = getenv("WAYLAND_DISPLAY");
    const char *st = getenv("XDG_SESSION_TYPE");
    if (wl && *wl) return true;
    if (st && strcasecmp(st, "wayland") == 0) return true;
    return false;
}

static bool has_tool(const char *name) {
    const char *path = getenv("PATH");
    if (!path) return false;
    char buf[RMP_MAX_PATH];
    rmp_strlcpy(buf, path, sizeof(buf));
    char *save = NULL;
    for (char *dir = strtok_r(buf, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char p[RMP_MAX_PATH];
        if (snprintf(p, sizeof(p), "%s/%s", dir, name) < (int)sizeof(p)) {
            if (access(p, X_OK) == 0) return true;
        }
    }
    return false;
}

int rmp_wayland_run(const RmpConfig *cfg, const char *exe_path) {
    (void)exe_path;
    if (!cfg->video[0]) {
        rmp_log(RMP_LOG_ERROR, "No video configured. Use: rmp start /path/to/video.mp4");
        return 1;
    }

    if (has_tool("mpvpaper")) {
        char opts[512];
        snprintf(opts, sizeof(opts),
                 "loop-file=inf hwdec=%s hwdec-codecs=all panscan=%s keepaspect=%s %s",
                 cfg->hwdec[0] ? cfg->hwdec : "auto-safe",
                 cfg->scale == RMP_SCALE_FILL ? "1.0" : "0.0",
                 cfg->scale == RMP_SCALE_STRETCH ? "no" : "yes",
                 cfg->mute ? "mute=yes ao=null" : "mute=no");

        rmp_log(RMP_LOG_INFO, "Wayland session detected — launching via mpvpaper (layer-shell)");
        char *argv[] = {
            "mpvpaper",
            "-o", opts,
            "*",
            (char *)cfg->video,
            NULL
        };
        execvp("mpvpaper", argv);
        return 127;
    }

    rmp_log(RMP_LOG_WARN,
            "Native Wayland session detected. For layer-shell wallpapers on Hyprland/Sway/wlroots, "
            "install 'mpvpaper' (Arch: yay -S mpvpaper). Attempting XWayland fallback...");
    return -1; /* Caller can fall back to XWayland if DISPLAY is set */
}
