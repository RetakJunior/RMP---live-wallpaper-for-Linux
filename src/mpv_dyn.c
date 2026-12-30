#define _POSIX_C_SOURCE 200809L

#include "mpv_dyn.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Minimal ABI-stable subset of mpv/client.h (compatible with libmpv 1.x & 2.x) */
typedef struct mpv_handle mpv_handle;

typedef struct {
    int event_id;
    int error;
    uint64_t reply_userdata;
    void *data;
} rmp_mpv_event;

enum {
    RMP_MPV_EVENT_NONE = 0,
    RMP_MPV_EVENT_SHUTDOWN = 1,
    RMP_MPV_EVENT_LOG_MESSAGE = 2,
    RMP_MPV_EVENT_END_FILE = 7,
    RMP_MPV_EVENT_FILE_LOADED = 8
};

typedef struct {
    void *dl;
    unsigned long (*client_api_version)(void);
    mpv_handle *(*create)(void);
    int (*initialize)(mpv_handle *);
    void (*terminate_destroy)(mpv_handle *);
    int (*set_option_string)(mpv_handle *, const char *, const char *);
    int (*set_property_string)(mpv_handle *, const char *, const char *);
    char *(*get_property_string)(mpv_handle *, const char *);
    void (*free_ptr)(void *);
    int (*command)(mpv_handle *, const char **);
    rmp_mpv_event *(*wait_event)(mpv_handle *, double);
    const char *(*error_string)(int);
} MpvApi;

static MpvApi g_mpv;
static bool g_mpv_tried = false;
static bool g_mpv_loaded = false;
static char g_mpv_soname[64] = "";

static bool load_libmpv(void) {
    if (g_mpv_tried) return g_mpv_loaded;
    g_mpv_tried = true;

    const char *candidates[] = {
        "libmpv.so.2",
        "libmpv.so.1",
        "libmpv.so",
        NULL
    };

    for (int i = 0; candidates[i]; i++) {
        void *dl = dlopen(candidates[i], RTLD_NOW | RTLD_LOCAL);
        if (!dl) continue;

        memset(&g_mpv, 0, sizeof(g_mpv));
        g_mpv.dl = dl;
        g_mpv.client_api_version = dlsym(dl, "mpv_client_api_version");
        g_mpv.create = dlsym(dl, "mpv_create");
        g_mpv.initialize = dlsym(dl, "mpv_initialize");
        g_mpv.terminate_destroy = dlsym(dl, "mpv_terminate_destroy");
        g_mpv.set_option_string = dlsym(dl, "mpv_set_option_string");
        g_mpv.set_property_string = dlsym(dl, "mpv_set_property_string");
        g_mpv.get_property_string = dlsym(dl, "mpv_get_property_string");
        g_mpv.free_ptr = dlsym(dl, "mpv_free");
        g_mpv.command = dlsym(dl, "mpv_command");
        g_mpv.wait_event = dlsym(dl, "mpv_wait_event");
        g_mpv.error_string = dlsym(dl, "mpv_error_string");

        if (g_mpv.create && g_mpv.initialize && g_mpv.terminate_destroy &&
            g_mpv.set_option_string && g_mpv.set_property_string &&
            g_mpv.get_property_string && g_mpv.free_ptr &&
            g_mpv.command && g_mpv.wait_event) {
            rmp_strlcpy(g_mpv_soname, candidates[i], sizeof(g_mpv_soname));
            g_mpv_loaded = true;
            if (g_mpv.client_api_version) {
                unsigned long v = g_mpv.client_api_version();
                rmp_log(RMP_LOG_DEBUG, "Loaded %s (API %lu.%lu)", g_mpv_soname, v >> 16, v & 0xffff);
            }
            return true;
        }
        dlclose(dl);
    }

    rmp_log(RMP_LOG_WARN, "libmpv not found; will try mpv CLI fallback");
    return false;
}

static bool has_mpv_cli(void) {
    const char *path = getenv("PATH");
    if (!path) return false;
    char buf[RMP_MAX_PATH];
    rmp_strlcpy(buf, path, sizeof(buf));
    char *save = NULL;
    for (char *dir = strtok_r(buf, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char candidate[RMP_MAX_PATH];
        if (snprintf(candidate, sizeof(candidate), "%s/mpv", dir) < (int)sizeof(candidate)) {
            if (access(candidate, X_OK) == 0) return true;
        }
    }
    return false;
}

RmpBackendType rmp_mpv_probe(char *info, size_t info_len) {
    if (load_libmpv()) {
        if (info && info_len) {
            unsigned long v = g_mpv.client_api_version ? g_mpv.client_api_version() : 0;
            snprintf(info, info_len, "libmpv (%s, API %lu.%lu)", g_mpv_soname, v >> 16, v & 0xffff);
        }
        return RMP_BACKEND_LIBMPV;
    }
    if (has_mpv_cli()) {
        if (info && info_len) snprintf(info, info_len, "mpv CLI fallback");
        return RMP_BACKEND_CLI;
    }
    if (info && info_len) snprintf(info, info_len, "none (install libmpv2/mpv)");
    return RMP_BACKEND_NONE;
}

struct RmpPlayer {
    RmpBackendType backend;
    unsigned long wid;
    mpv_handle *ctx;
    pid_t child_pid;
    char child_sock[RMP_MAX_PATH];
    bool paused;
    bool mute;
    int volume;
    char current_video[RMP_MAX_PATH];
};

static void mpv_set_opt(mpv_handle *ctx, const char *k, const char *v) {
    int rc = g_mpv.set_option_string(ctx, k, v);
    if (rc < 0) {
        const char *es = g_mpv.error_string ? g_mpv.error_string(rc) : "error";
        rmp_log(RMP_LOG_DEBUG, "mpv option %s=%s ignored: %s", k, v, es);
    }
}

static void mpv_set_prop(mpv_handle *ctx, const char *k, const char *v) {
    int rc = g_mpv.set_property_string(ctx, k, v);
    if (rc < 0) {
        const char *es = g_mpv.error_string ? g_mpv.error_string(rc) : "error";
        rmp_log(RMP_LOG_DEBUG, "mpv prop %s=%s failed: %s", k, v, es);
    }
}

static int cli_send_json(RmpPlayer *p, const char *json_cmd) {
    if (!p->child_sock[0]) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    rmp_strlcpy(addr.sun_path, p->child_sock, sizeof(addr.sun_path));
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    ssize_t n = write(fd, json_cmd, strlen(json_cmd));
    (void)n;
    close(fd);
    return (n > 0) ? 0 : -1;
}

static const char *scale_keepaspect(RmpScaleMode s) {
    return (s == RMP_SCALE_STRETCH) ? "no" : "yes";
}

static const char *scale_panscan(RmpScaleMode s) {
    return (s == RMP_SCALE_FILL) ? "1.0" : "0.0";
}

static const char *scale_unscaled(RmpScaleMode s) {
    return (s == RMP_SCALE_CENTER) ? "yes" : "no";
}

static void apply_preset_opts(mpv_handle *ctx, const RmpConfig *cfg, bool is_option) {
    void (*fn)(mpv_handle *, const char *, const char *) = is_option ? mpv_set_opt : mpv_set_prop;

    if (cfg->hwdec[0]) fn(ctx, "hwdec", cfg->hwdec);
    fn(ctx, "hwdec-codecs", "all");

    switch (cfg->preset) {
        case RMP_PRESET_LOSSLESS:
            fn(ctx, "scale", "lanczos");
            fn(ctx, "dscale", "mitchell");
            fn(ctx, "cscale", "lanczos");
            fn(ctx, "correct-downscaling", "yes");
            fn(ctx, "linear-downscaling", "no");
            fn(ctx, "sigmoid-upscaling", "yes");
            fn(ctx, "dither", "fruit");
            fn(ctx, "deband", "no");
            fn(ctx, "vd-lavc-fast", "no");
            fn(ctx, "framedrop", "no");
            fn(ctx, "video-sync", "display-resample");
            break;
        case RMP_PRESET_ECO:
            fn(ctx, "scale", "bilinear");
            fn(ctx, "dscale", "bilinear");
            fn(ctx, "cscale", "bilinear");
            fn(ctx, "correct-downscaling", "no");
            fn(ctx, "linear-downscaling", "no");
            fn(ctx, "sigmoid-upscaling", "no");
            fn(ctx, "dither", "no");
            fn(ctx, "deband", "no");
            fn(ctx, "vd-lavc-fast", "yes");
            fn(ctx, "framedrop", "vo");
            fn(ctx, "video-sync", "audio");
            break;
        case RMP_PRESET_BALANCED:
        default:
            fn(ctx, "scale", "lanczos");
            fn(ctx, "dscale", "mitchell");
            fn(ctx, "cscale", "bilinear");
            fn(ctx, "correct-downscaling", "yes");
            fn(ctx, "linear-downscaling", "no");
            fn(ctx, "sigmoid-upscaling", "no");
            fn(ctx, "dither", "fruit");
            fn(ctx, "deband", "no");
            fn(ctx, "vd-lavc-fast", "no");
            fn(ctx, "framedrop", "vo");
            fn(ctx, "video-sync", "audio");
            break;
    }

    if (cfg->fps_limit > 0) {
        char vf[64];
        snprintf(vf, sizeof(vf), "fps=%d", cfg->fps_limit);
        fn(ctx, "vf", vf);
    } else {
        fn(ctx, "vf", "");
    }
}

static RmpPlayer *create_libmpv_player(unsigned long wid, const RmpConfig *cfg, const char *video_path) {
    mpv_handle *ctx = g_mpv.create();
    if (!ctx) {
        rmp_log(RMP_LOG_ERROR, "mpv_create() failed");
        return NULL;
    }

    char wid_str[32];
    snprintf(wid_str, sizeof(wid_str), "%lu", wid);
    mpv_set_opt(ctx, "wid", wid_str);

    /* Video output: auto picks gpu (EGL/GLX/Vulkan zero-copy) */
    if (cfg->vo[0] && strcmp(cfg->vo, "auto") != 0) {
        mpv_set_opt(ctx, "vo", cfg->vo);
    } else if (cfg->preset == RMP_PRESET_LOSSLESS) {
        mpv_set_opt(ctx, "vo", "gpu-next,gpu,x11");
    } else {
        mpv_set_opt(ctx, "vo", "gpu,x11");
    }
    mpv_set_opt(ctx, "gpu-context", "auto");

    /* Minimal RAM & zero idle UI overhead */
    mpv_set_opt(ctx, "terminal", "no");
    mpv_set_opt(ctx, "msg-level", "all=error");
    mpv_set_opt(ctx, "osc", "no");
    mpv_set_opt(ctx, "osd-level", "0");
    mpv_set_opt(ctx, "input-default-bindings", "no");
    mpv_set_opt(ctx, "input-vo-keyboard", "no");
    mpv_set_opt(ctx, "input-cursor", "no");
    mpv_set_opt(ctx, "cursor-autohide", "no");
    mpv_set_opt(ctx, "border", "no");
    mpv_set_opt(ctx, "cache", "no");
    mpv_set_opt(ctx, "demuxer-max-bytes", "16M");
    mpv_set_opt(ctx, "demuxer-max-back-bytes", "4M");
    mpv_set_opt(ctx, "demuxer-readahead-secs", "2");
    mpv_set_opt(ctx, "demuxer-thread", "yes");
    mpv_set_opt(ctx, "vd-lavc-threads", "0");
    mpv_set_opt(ctx, "loop-file", "inf");
    mpv_set_opt(ctx, "image-display-duration", "inf");
    mpv_set_opt(ctx, "keep-open", "yes");
    mpv_set_opt(ctx, "idle", "yes");

    /* Zero-overhead audio when muted: don't even open PipeWire/PulseAudio */
    if (cfg->mute) {
        mpv_set_opt(ctx, "ao", "null");
        mpv_set_opt(ctx, "mute", "yes");
    } else {
        mpv_set_opt(ctx, "mute", "no");
    }
    char vol[16];
    snprintf(vol, sizeof(vol), "%d", cfg->volume);
    mpv_set_opt(ctx, "volume", vol);

    /* Lossless aspect-ratio / scaling */
    mpv_set_opt(ctx, "keepaspect", scale_keepaspect(cfg->scale));
    mpv_set_opt(ctx, "panscan", scale_panscan(cfg->scale));
    mpv_set_opt(ctx, "video-unscaled", scale_unscaled(cfg->scale));

    apply_preset_opts(ctx, cfg, true);

    int rc = g_mpv.initialize(ctx);
    if (rc < 0) {
        const char *es = g_mpv.error_string ? g_mpv.error_string(rc) : "error";
        rmp_log(RMP_LOG_ERROR, "mpv_initialize() failed: %s", es);
        g_mpv.terminate_destroy(ctx);
        return NULL;
    }

    RmpPlayer *p = calloc(1, sizeof(*p));
    if (!p) {
        g_mpv.terminate_destroy(ctx);
        return NULL;
    }
    p->backend = RMP_BACKEND_LIBMPV;
    p->wid = wid;
    p->ctx = ctx;
    p->mute = cfg->mute;
    p->volume = cfg->volume;

    if (video_path && *video_path) {
        rmp_player_load_file(p, video_path);
    }
    return p;
}

static RmpPlayer *create_cli_player(unsigned long wid, const RmpConfig *cfg, const char *video_path) {
    if (!has_mpv_cli()) return NULL;

    RmpPlayer *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->backend = RMP_BACKEND_CLI;
    p->wid = wid;
    p->mute = cfg->mute;
    p->volume = cfg->volume;

    const char *rt = getenv("XDG_RUNTIME_DIR");
    snprintf(p->child_sock, sizeof(p->child_sock), "%s/rmp-mpv-%lu-%ld.sock",
             (rt && *rt) ? rt : "/tmp", wid, (long)getpid());
    unlink(p->child_sock);

    char wid_arg[64], ipc_arg[RMP_MAX_PATH + 32], vol_arg[32], panscan_arg[32], keep_arg[32], fps_arg[64];
    char hwdec_arg[96], vo_arg[96], scale_arg[32], dscale_arg[32];
    snprintf(wid_arg, sizeof(wid_arg), "--wid=%lu", wid);
    snprintf(ipc_arg, sizeof(ipc_arg), "--input-ipc-server=%s", p->child_sock);
    snprintf(vol_arg, sizeof(vol_arg), "--volume=%d", cfg->volume);
    snprintf(panscan_arg, sizeof(panscan_arg), "--panscan=%s", scale_panscan(cfg->scale));
    snprintf(keep_arg, sizeof(keep_arg), "--keepaspect=%s", scale_keepaspect(cfg->scale));
    snprintf(hwdec_arg, sizeof(hwdec_arg), "--hwdec=%s", cfg->hwdec[0] ? cfg->hwdec : "auto-safe");
    snprintf(vo_arg, sizeof(vo_arg), "--vo=%s",
             (cfg->vo[0] && strcmp(cfg->vo, "auto") != 0) ? cfg->vo : "gpu,x11");
    snprintf(scale_arg, sizeof(scale_arg), "--scale=%s",
             cfg->preset == RMP_PRESET_ECO ? "bilinear" : "lanczos");
    snprintf(dscale_arg, sizeof(dscale_arg), "--dscale=%s",
             cfg->preset == RMP_PRESET_ECO ? "bilinear" : "mitchell");
    snprintf(fps_arg, sizeof(fps_arg), "--vf=fps=%d", cfg->fps_limit);

    const char *argv[48];
    int n = 0;
    argv[n++] = "mpv";
    argv[n++] = wid_arg;
    argv[n++] = ipc_arg;
    argv[n++] = vo_arg;
    argv[n++] = hwdec_arg;
    argv[n++] = "--hwdec-codecs=all";
    argv[n++] = scale_arg;
    argv[n++] = dscale_arg;
    argv[n++] = keep_arg;
    argv[n++] = panscan_arg;
    argv[n++] = vol_arg;
    argv[n++] = cfg->mute ? "--mute=yes" : "--mute=no";
    if (cfg->mute) argv[n++] = "--ao=null";
    argv[n++] = "--loop-file=inf";
    argv[n++] = "--image-display-duration=inf";
    argv[n++] = "--keep-open=yes";
    argv[n++] = "--idle=yes";
    argv[n++] = "--osc=no";
    argv[n++] = "--osd-level=0";
    argv[n++] = "--no-input-default-bindings";
    argv[n++] = "--no-input-vo-keyboard";
    argv[n++] = "--no-terminal";
    argv[n++] = "--cache=no";
    argv[n++] = "--demuxer-max-bytes=16M";
    argv[n++] = "--demuxer-readahead-secs=2";
    argv[n++] = "--no-border";
    if (cfg->fps_limit > 0) argv[n++] = fps_arg;
    if (video_path && *video_path) {
        argv[n++] = "--";
        argv[n++] = video_path;
        rmp_strlcpy(p->current_video, video_path, sizeof(p->current_video));
    }
    argv[n++] = NULL;

    pid_t pid = fork();
    if (pid < 0) {
        free(p);
        return NULL;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            if (g_rmp_log_level < RMP_LOG_DEBUG) dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp("mpv", (char *const *)argv);
        _exit(127);
    }
    p->child_pid = pid;
    return p;
}

RmpPlayer *rmp_player_create(unsigned long wid, const RmpConfig *cfg, const char *video_path) {
    if (load_libmpv()) {
        RmpPlayer *p = create_libmpv_player(wid, cfg, video_path);
        if (p) return p;
    }
    return create_cli_player(wid, cfg, video_path);
}

static void json_escape(const char *src, char *dst, size_t dst_len) {
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < dst_len; i++) {
        char c = src[i];
        if (c == '"' || c == '\\') {
            if (j + 3 >= dst_len) break;
            dst[j++] = '\\';
            dst[j++] = c;
        } else if (c == '\n' || c == '\r') {
            continue;
        } else {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

int rmp_player_load_file(RmpPlayer *p, const char *video_path) {
    if (!p || !video_path || !*video_path) return -1;
    rmp_strlcpy(p->current_video, video_path, sizeof(p->current_video));
    if (p->backend == RMP_BACKEND_LIBMPV) {
        const char *cmd[] = { "loadfile", video_path, "replace", NULL };
        int rc = g_mpv.command(p->ctx, cmd);
        if (rc < 0) {
            rmp_log(RMP_LOG_ERROR, "Failed to load %s", video_path);
            return -1;
        }
        return 0;
    }
    if (p->backend == RMP_BACKEND_CLI) {
        char esc[RMP_MAX_PATH * 2];
        json_escape(video_path, esc, sizeof(esc));
        char buf[RMP_MAX_PATH * 2 + 128];
        snprintf(buf, sizeof(buf), "{ \"command\": [\"loadfile\", \"%s\", \"replace\"] }\n", esc);
        return cli_send_json(p, buf);
    }
    return -1;
}

int rmp_player_set_pause(RmpPlayer *p, bool paused) {
    if (!p || p->paused == paused) return 0;
    p->paused = paused;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        mpv_set_prop(p->ctx, "pause", paused ? "yes" : "no");
        return 0;
    }
    if (p->backend == RMP_BACKEND_CLI) {
        return cli_send_json(p, paused ?
            "{ \"command\": [\"set_property\", \"pause\", true] }\n" :
            "{ \"command\": [\"set_property\", \"pause\", false] }\n");
    }
    return -1;
}

int rmp_player_set_mute(RmpPlayer *p, bool mute) {
    if (!p) return -1;
    p->mute = mute;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        mpv_set_prop(p->ctx, "mute", mute ? "yes" : "no");
        return 0;
    }
    if (p->backend == RMP_BACKEND_CLI) {
        return cli_send_json(p, mute ?
            "{ \"command\": [\"set_property\", \"mute\", true] }\n" :
            "{ \"command\": [\"set_property\", \"mute\", false] }\n");
    }
    return -1;
}

int rmp_player_set_volume(RmpPlayer *p, int volume) {
    if (!p) return -1;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    p->volume = volume;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d", volume);
        mpv_set_prop(p->ctx, "volume", buf);
        return 0;
    }
    if (p->backend == RMP_BACKEND_CLI) {
        char buf[128];
        snprintf(buf, sizeof(buf), "{ \"command\": [\"set_property\", \"volume\", %d] }\n", volume);
        return cli_send_json(p, buf);
    }
    return -1;
}

int rmp_player_set_scale(RmpPlayer *p, RmpScaleMode scale) {
    if (!p) return -1;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        mpv_set_prop(p->ctx, "keepaspect", scale_keepaspect(scale));
        mpv_set_prop(p->ctx, "panscan", scale_panscan(scale));
        mpv_set_prop(p->ctx, "video-unscaled", scale_unscaled(scale));
        return 0;
    }
    if (p->backend == RMP_BACKEND_CLI) {
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "{ \"command\": [\"set_property\", \"keepaspect\", %s] }\n"
                 "{ \"command\": [\"set_property\", \"panscan\", %s] }\n"
                 "{ \"command\": [\"set_property\", \"video-unscaled\", %s] }\n",
                 scale == RMP_SCALE_STRETCH ? "false" : "true",
                 scale_panscan(scale),
                 scale == RMP_SCALE_CENTER ? "true" : "false");
        return cli_send_json(p, buf);
    }
    return -1;
}

int rmp_player_apply_preset(RmpPlayer *p, const RmpConfig *cfg) {
    if (!p || !cfg) return -1;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        apply_preset_opts(p->ctx, cfg, false);
        return 0;
    }
    return 0;
}

bool rmp_player_poll(RmpPlayer *p) {
    if (!p) return false;
    if (p->backend == RMP_BACKEND_LIBMPV) {
        for (;;) {
            rmp_mpv_event *ev = g_mpv.wait_event(p->ctx, 0.0);
            if (!ev || ev->event_id == RMP_MPV_EVENT_NONE) break;
            if (ev->event_id == RMP_MPV_EVENT_SHUTDOWN) return false;
            if (ev->event_id == RMP_MPV_EVENT_FILE_LOADED) {
                rmp_log(RMP_LOG_INFO, "Loaded video: %s", p->current_video);
            } else if (ev->event_id == RMP_MPV_EVENT_END_FILE && ev->error < 0) {
                const char *es = g_mpv.error_string ? g_mpv.error_string(ev->error) : "error";
                rmp_log(RMP_LOG_WARN, "Playback error (%s): %s", es, p->current_video);
            }
        }
        return true;
    }
    if (p->backend == RMP_BACKEND_CLI && p->child_pid > 0) {
        int status = 0;
        pid_t r = waitpid(p->child_pid, &status, WNOHANG);
        if (r == p->child_pid) {
            p->child_pid = 0;
            return false;
        }
        return true;
    }
    return false;
}

void rmp_player_get_stats(RmpPlayer *p, char *buf, size_t len) {
    if (!buf || len == 0) return;
    if (!p || p->backend != RMP_BACKEND_LIBMPV) {
        snprintf(buf, len, "backend=%s paused=%s video=%s",
                 p && p->backend == RMP_BACKEND_CLI ? "mpv-cli" : "none",
                 p && p->paused ? "yes" : "no",
                 p ? p->current_video : "");
        return;
    }

    char *w = g_mpv.get_property_string(p->ctx, "video-params/w");
    char *h = g_mpv.get_property_string(p->ctx, "video-params/h");
    char *fps = g_mpv.get_property_string(p->ctx, "estimated-vf-fps");
    char *hw = g_mpv.get_property_string(p->ctx, "hwdec-current");
    char *codec = g_mpv.get_property_string(p->ctx, "video-codec");

    snprintf(buf, len,
             "res=%sx%s fps=%s hwdec=%s codec=%s paused=%s mute=%s vol=%d",
             w ? w : "?", h ? h : "?",
             fps ? fps : "?",
             (hw && *hw) ? hw : "sw",
             codec ? codec : "?",
             p->paused ? "yes" : "no",
             p->mute ? "yes" : "no",
             p->volume);

    if (w) g_mpv.free_ptr(w);
    if (h) g_mpv.free_ptr(h);
    if (fps) g_mpv.free_ptr(fps);
    if (hw) g_mpv.free_ptr(hw);
    if (codec) g_mpv.free_ptr(codec);
}

void rmp_player_destroy(RmpPlayer *p) {
    if (!p) return;
    if (p->backend == RMP_BACKEND_LIBMPV && p->ctx) {
        g_mpv.terminate_destroy(p->ctx);
        p->ctx = NULL;
    } else if (p->backend == RMP_BACKEND_CLI) {
        if (p->child_pid > 0) {
            kill(p->child_pid, SIGTERM);
            for (int i = 0; i < 15; i++) {
                if (waitpid(p->child_pid, NULL, WNOHANG) == p->child_pid) {
                    p->child_pid = 0;
                    break;
                }
                struct timespec ts = { 0, 20000000L };
                nanosleep(&ts, NULL);
            }
            if (p->child_pid > 0) {
                kill(p->child_pid, SIGKILL);
                waitpid(p->child_pid, NULL, 0);
            }
        }
        if (p->child_sock[0]) unlink(p->child_sock);
    }
    free(p);
}
