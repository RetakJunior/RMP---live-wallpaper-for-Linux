#define _POSIX_C_SOURCE 200809L

#include "ipc.h"
#include "mpv_dyn.h"
#include "rmp.h"
#include "x11_desktop.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    RmpMonitor mon;
    unsigned long win;
    RmpPlayer *player;
    char video[RMP_MAX_PATH];
    bool auto_paused;
} RmpSlot;

typedef struct {
    RmpConfig cfg;
    RmpX11 *x11;
    RmpSlot slots[RMP_MAX_MONITORS];
    int slot_count;
    bool running;
    bool manual_paused;
    bool on_battery;
    char exe_path[RMP_MAX_PATH];
    char sock_path[RMP_MAX_PATH];
    char pid_path[RMP_MAX_PATH];
    time_t last_battery_check;
    int sig_pipe[2];
} RmpApp;

static int g_sig_write_fd = -1;

static void on_signal(int sig) {
    if (g_sig_write_fd >= 0) {
        char c = (char)(sig & 0x7f);
        ssize_t r = write(g_sig_write_fd, &c, 1);
        (void)r;
    }
}

static void write_pid_file(const char *path) {
    FILE *fp = fopen(path, "w");
    if (fp) {
        fprintf(fp, "%ld\n", (long)getpid());
        fclose(fp);
    }
}

static bool is_on_battery(void) {
    DIR *dir = opendir("/sys/class/power_supply");
    if (!dir) return false;

    bool has_battery = false;
    bool discharging = false;
    struct dirent *de;

    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char tpath[RMP_MAX_PATH];
        snprintf(tpath, sizeof(tpath), "/sys/class/power_supply/%s/type", de->d_name);
        FILE *tf = fopen(tpath, "r");
        if (!tf) continue;
        char type[32] = "";
        if (fgets(type, sizeof(type), tf)) {
            if (strncmp(type, "Battery", 7) == 0) {
                has_battery = true;
                char spath[RMP_MAX_PATH];
                snprintf(spath, sizeof(spath), "/sys/class/power_supply/%s/status", de->d_name);
                FILE *sf = fopen(spath, "r");
                if (sf) {
                    char st[32] = "";
                    if (fgets(st, sizeof(st), sf)) {
                        if (strncmp(st, "Discharging", 11) == 0) discharging = true;
                    }
                    fclose(sf);
                }
            }
        }
        fclose(tf);
    }
    closedir(dir);
    return has_battery && discharging;
}

static void destroy_slots(RmpApp *app) {
    for (int i = 0; i < app->slot_count; i++) {
        if (app->slots[i].player) {
            rmp_player_destroy(app->slots[i].player);
            app->slots[i].player = NULL;
        }
        if (app->slots[i].win) {
            rmp_x11_destroy_window(app->x11, app->slots[i].win);
            app->slots[i].win = 0;
        }
    }
    app->slot_count = 0;
}

static void collect_own_wins(RmpApp *app, unsigned long *wins, int *count) {
    int n = 0;
    for (int i = 0; i < app->slot_count; i++) {
        if (app->slots[i].win) wins[n++] = app->slots[i].win;
    }
    *count = n;
}

static void rebuild_slots(RmpApp *app) {
    destroy_slots(app);

    if (app->cfg.mode == RMP_MODE_SPAN) {
        int vx = 0, vy = 0, vw = 0, vh = 0;
        rmp_x11_get_virtual_bounds(app->x11, &vx, &vy, &vw, &vh);
        RmpSlot *s = &app->slots[0];
        memset(s, 0, sizeof(*s));
        rmp_strlcpy(s->mon.name, "SPAN", sizeof(s->mon.name));
        s->mon.x = vx;
        s->mon.y = vy;
        s->mon.width = vw;
        s->mon.height = vh;
        s->mon.refresh_hz = 60.0;
        s->mon.primary = true;
        rmp_strlcpy(s->video, app->cfg.video, sizeof(s->video));

        s->win = rmp_x11_create_wallpaper_window(app->x11, vx, vy, vw, vh, app->cfg.layer);
        if (s->win) {
            s->player = rmp_player_create(s->win, &app->cfg, s->video);
            app->slot_count = 1;
            rmp_log(RMP_LOG_INFO, "SPAN window created: %dx%d+%d+%d (layer=%s, shell=%s)",
                    vw, vh, vx, vy, rmp_layer_to_str(app->cfg.layer),
                    rmp_x11_desktop_shell(app->x11));
        }
        return;
    }

    RmpMonitor mons[RMP_MAX_MONITORS];
    int nmons = rmp_x11_get_monitors(app->x11, mons, RMP_MAX_MONITORS);
    for (int i = 0; i < nmons && i < RMP_MAX_MONITORS; i++) {
        RmpSlot *s = &app->slots[app->slot_count];
        memset(s, 0, sizeof(*s));
        s->mon = mons[i];

        const char *vid = (app->cfg.mode == RMP_MODE_CLONE)
            ? app->cfg.video
            : rmp_config_video_for_monitor(&app->cfg, mons[i].name);
        rmp_strlcpy(s->video, vid, sizeof(s->video));

        s->win = rmp_x11_create_wallpaper_window(app->x11, mons[i].x, mons[i].y,
                                                 mons[i].width, mons[i].height,
                                                 app->cfg.layer);
        if (!s->win) continue;

        s->player = rmp_player_create(s->win, &app->cfg, s->video);
        app->slot_count++;

        rmp_log(RMP_LOG_INFO, "Monitor %s: %dx%d+%d+%d @ %.1fHz%s -> %s",
                mons[i].name, mons[i].width, mons[i].height, mons[i].x, mons[i].y,
                mons[i].refresh_hz, mons[i].primary ? " [primary]" : "",
                s->video[0] ? s->video : "(idle)");
    }

    unsigned long wins[RMP_MAX_MONITORS];
    int nw = 0;
    collect_own_wins(app, wins, &nw);
    rmp_x11_restack_all(app->x11, wins, nw, app->cfg.layer);
}

static void update_pause_states(RmpApp *app) {
    unsigned long wins[RMP_MAX_MONITORS];
    int nw = 0;
    collect_own_wins(app, wins, &nw);

    bool any_covered = false;
    bool covered[RMP_MAX_MONITORS];
    memset(covered, 0, sizeof(covered));

    if (app->cfg.pause_fullscreen || app->cfg.pause_maximized) {
        for (int i = 0; i < app->slot_count; i++) {
            covered[i] = rmp_x11_monitor_is_covered(
                app->x11, &app->slots[i].mon, wins, nw,
                app->cfg.pause_fullscreen, app->cfg.pause_maximized);
            if (covered[i]) any_covered = true;
        }
    }

    for (int i = 0; i < app->slot_count; i++) {
        RmpSlot *s = &app->slots[i];
        if (!s->player) continue;
        bool should_auto = (app->cfg.pause_battery && app->on_battery) ||
                           (app->cfg.pause_all_on_fullscreen ? any_covered : covered[i]);
        bool want_pause = app->manual_paused || should_auto;
        if (should_auto != s->auto_paused) {
            s->auto_paused = should_auto;
            rmp_log(RMP_LOG_DEBUG, "Monitor %s auto-pause=%s", s->mon.name, should_auto ? "on" : "off");
        }
        rmp_player_set_pause(s->player, want_pause);
    }
}

static void handle_ipc(const char *cmd, char *reply, size_t reply_len, void *userdata) {
    RmpApp *app = (RmpApp *)userdata;

    if (strcmp(cmd, "ping") == 0) {
        rmp_strlcpy(reply, "pong", reply_len);
    } else if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "stop") == 0) {
        app->running = false;
        rmp_strlcpy(reply, "ok stopping", reply_len);
    } else if (strcmp(cmd, "pause") == 0) {
        app->manual_paused = true;
        update_pause_states(app);
        rmp_strlcpy(reply, "ok paused", reply_len);
    } else if (strcmp(cmd, "resume") == 0) {
        app->manual_paused = false;
        update_pause_states(app);
        rmp_strlcpy(reply, "ok playing", reply_len);
    } else if (strcmp(cmd, "toggle") == 0) {
        app->manual_paused = !app->manual_paused;
        update_pause_states(app);
        snprintf(reply, reply_len, "ok %s", app->manual_paused ? "paused" : "playing");
    } else if (strcmp(cmd, "mute") == 0) {
        app->cfg.mute = true;
        for (int i = 0; i < app->slot_count; i++) rmp_player_set_mute(app->slots[i].player, true);
        rmp_config_save(&app->cfg, NULL);
        rmp_strlcpy(reply, "ok muted", reply_len);
    } else if (strcmp(cmd, "unmute") == 0) {
        app->cfg.mute = false;
        for (int i = 0; i < app->slot_count; i++) rmp_player_set_mute(app->slots[i].player, false);
        rmp_config_save(&app->cfg, NULL);
        rmp_strlcpy(reply, "ok unmuted", reply_len);
    } else if (strncmp(cmd, "volume ", 7) == 0) {
        int vol = atoi(cmd + 7);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        app->cfg.volume = vol;
        for (int i = 0; i < app->slot_count; i++) rmp_player_set_volume(app->slots[i].player, vol);
        rmp_config_save(&app->cfg, NULL);
        snprintf(reply, reply_len, "ok volume=%d", vol);
    } else if (strncmp(cmd, "scale ", 6) == 0) {
        app->cfg.scale = rmp_str_to_scale(cmd + 6);
        for (int i = 0; i < app->slot_count; i++) rmp_player_set_scale(app->slots[i].player, app->cfg.scale);
        rmp_config_save(&app->cfg, NULL);
        snprintf(reply, reply_len, "ok scale=%s", rmp_scale_to_str(app->cfg.scale));
    } else if (strncmp(cmd, "mode ", 5) == 0) {
        app->cfg.mode = rmp_str_to_mode(cmd + 5);
        rmp_config_save(&app->cfg, NULL);
        rebuild_slots(app);
        update_pause_states(app);
        snprintf(reply, reply_len, "ok mode=%s", rmp_mode_to_str(app->cfg.mode));
    } else if (strncmp(cmd, "preset ", 7) == 0) {
        app->cfg.preset = rmp_str_to_preset(cmd + 7);
        for (int i = 0; i < app->slot_count; i++) rmp_player_apply_preset(app->slots[i].player, &app->cfg);
        rmp_config_save(&app->cfg, NULL);
        snprintf(reply, reply_len, "ok preset=%s", rmp_preset_to_str(app->cfg.preset));
    } else if (strncmp(cmd, "layer ", 6) == 0) {
        app->cfg.layer = rmp_str_to_layer(cmd + 6);
        rmp_config_save(&app->cfg, NULL);
        rebuild_slots(app);
        update_pause_states(app);
        snprintf(reply, reply_len, "ok layer=%s", rmp_layer_to_str(app->cfg.layer));
    } else if (strncmp(cmd, "set ", 4) == 0) {
        /* Format: "set <path>" or "set-mon <name> <path>" */
        const char *vid = cmd + 4;
        if (access(vid, R_OK) != 0) {
            snprintf(reply, reply_len, "error file not readable: %s", vid);
            return;
        }
        char abs_vid[RMP_MAX_PATH];
        if (realpath(vid, abs_vid)) vid = abs_vid;
        rmp_strlcpy(app->cfg.video, vid, sizeof(app->cfg.video));
        rmp_config_save(&app->cfg, NULL);
        for (int i = 0; i < app->slot_count; i++) {
            if (app->cfg.mode == RMP_MODE_PER_MONITOR) {
                const char *v = rmp_config_video_for_monitor(&app->cfg, app->slots[i].mon.name);
                rmp_strlcpy(app->slots[i].video, v, sizeof(app->slots[i].video));
                rmp_player_load_file(app->slots[i].player, v);
            } else {
                rmp_strlcpy(app->slots[i].video, vid, sizeof(app->slots[i].video));
                rmp_player_load_file(app->slots[i].player, vid);
            }
        }
        snprintf(reply, reply_len, "ok video=%s", vid);
    } else if (strncmp(cmd, "set-mon ", 8) == 0) {
        char mon_name[RMP_MAX_NAME];
        const char *p = cmd + 8;
        const char *sp = strchr(p, ' ');
        if (!sp) {
            rmp_strlcpy(reply, "error usage: set-mon <name> <path>", reply_len);
            return;
        }
        size_t nlen = (size_t)(sp - p);
        if (nlen >= sizeof(mon_name)) nlen = sizeof(mon_name) - 1;
        memcpy(mon_name, p, nlen);
        mon_name[nlen] = '\0';
        const char *vid = sp + 1;
        if (access(vid, R_OK) != 0) {
            snprintf(reply, reply_len, "error file not readable: %s", vid);
            return;
        }
        char abs_vid[RMP_MAX_PATH];
        if (realpath(vid, abs_vid)) vid = abs_vid;
        rmp_config_set_monitor_video(&app->cfg, mon_name, vid);
        rmp_config_save(&app->cfg, NULL);
        for (int i = 0; i < app->slot_count; i++) {
            if (strcmp(app->slots[i].mon.name, mon_name) == 0) {
                rmp_strlcpy(app->slots[i].video, vid, sizeof(app->slots[i].video));
                rmp_player_load_file(app->slots[i].player, vid);
            }
        }
        snprintf(reply, reply_len, "ok monitor=%s video=%s", mon_name, vid);
    } else if (strcmp(cmd, "reload") == 0) {
        rmp_config_defaults(&app->cfg);
        rmp_config_load(&app->cfg, NULL);
        g_rmp_log_level = app->cfg.log_level;
        rebuild_slots(app);
        update_pause_states(app);
        rmp_strlcpy(reply, "ok reloaded", reply_len);
    } else if (strcmp(cmd, "status") == 0) {
        size_t off = 0;
        off += (size_t)snprintf(reply + off, reply_len - off,
            "state=%s version=%s mode=%s scale=%s preset=%s layer=%s mute=%s volume=%d "
            "shell=%s battery=%s monitors=%d\n",
            app->manual_paused ? "paused" : "running",
            RMP_VERSION,
            rmp_mode_to_str(app->cfg.mode),
            rmp_scale_to_str(app->cfg.scale),
            rmp_preset_to_str(app->cfg.preset),
            rmp_layer_to_str(app->cfg.layer),
            app->cfg.mute ? "true" : "false",
            app->cfg.volume,
            rmp_x11_desktop_shell(app->x11),
            app->on_battery ? "true" : "false",
            app->slot_count);
        for (int i = 0; i < app->slot_count && off + 64 < reply_len; i++) {
            char st[256];
            rmp_player_get_stats(app->slots[i].player, st, sizeof(st));
            off += (size_t)snprintf(reply + off, reply_len - off,
                "monitor[%d]=%s (%dx%d+%d+%d) %s video=%s\n",
                i, app->slots[i].mon.name,
                app->slots[i].mon.width, app->slots[i].mon.height,
                app->slots[i].mon.x, app->slots[i].mon.y,
                st, app->slots[i].video);
        }
    } else {
        snprintf(reply, reply_len, "error unknown command: %s", cmd);
    }
}

static int run_daemon(RmpConfig *cfg, const char *exe_path, bool foreground) {
    /* Try Wayland native layer-shell helper first if running on pure Wayland */
    if (rmp_is_wayland_session() && (!getenv("DISPLAY") || !*getenv("DISPLAY"))) {
        return rmp_wayland_run(cfg, exe_path);
    }

    char sock_path[RMP_MAX_PATH], pid_path[RMP_MAX_PATH];
    rmp_get_socket_path(sock_path, sizeof(sock_path));
    rmp_get_pid_path(pid_path, sizeof(pid_path));

    int ipc_fd = rmp_ipc_server_open(sock_path);
    if (ipc_fd == -2) {
        rmp_log(RMP_LOG_INFO, "RMP daemon is already running. Use 'rmp set <video>' or 'rmp restart'.");
        return 0;
    }
    if (ipc_fd < 0) {
        rmp_log(RMP_LOG_ERROR, "Failed to open IPC socket %s: %s", sock_path, strerror(errno));
        return 1;
    }

    if (!foreground) {
        pid_t pid = fork();
        if (pid < 0) {
            rmp_ipc_server_close(ipc_fd, sock_path);
            return 1;
        }
        if (pid > 0) {
            printf("RMP v%s started (pid %ld)\n", RMP_VERSION, (long)pid);
            return 0;
        }
        setsid();
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            if (g_rmp_log_level < RMP_LOG_DEBUG) dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
    }

    RmpApp app;
    memset(&app, 0, sizeof(app));
    app.cfg = *cfg;
    app.running = true;
    rmp_strlcpy(app.exe_path, exe_path ? exe_path : "rmp", sizeof(app.exe_path));
    rmp_strlcpy(app.sock_path, sock_path, sizeof(app.sock_path));
    rmp_strlcpy(app.pid_path, pid_path, sizeof(app.pid_path));

    if (pipe(app.sig_pipe) == 0) {
        fcntl(app.sig_pipe[0], F_SETFL, O_NONBLOCK);
        fcntl(app.sig_pipe[1], F_SETFL, O_NONBLOCK);
        g_sig_write_fd = app.sig_pipe[1];
    } else {
        app.sig_pipe[0] = app.sig_pipe[1] = -1;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGPIPE, SIG_IGN);

    app.x11 = rmp_x11_open();
    if (!app.x11) {
        rmp_log(RMP_LOG_ERROR, "Cannot open X11 display (DISPLAY=%s). "
                "On native Wayland without XWayland, install mpvpaper.",
                getenv("DISPLAY") ? getenv("DISPLAY") : "(unset)");
        rmp_ipc_server_close(ipc_fd, sock_path);
        return 1;
    }

    write_pid_file(pid_path);

    char backend_info[128] = "";
    rmp_mpv_probe(backend_info, sizeof(backend_info));
    rmp_log(RMP_LOG_INFO, "RMP v%s daemon active | backend=%s | shell=%s | preset=%s | scale=%s",
            RMP_VERSION, backend_info, rmp_x11_desktop_shell(app.x11),
            rmp_preset_to_str(app.cfg.preset), rmp_scale_to_str(app.cfg.scale));

    app.on_battery = is_on_battery();
    app.last_battery_check = time(NULL);

    rebuild_slots(&app);
    update_pause_states(&app);

    int xfd = rmp_x11_fd(app.x11);

    /* Ultra-low CPU event-driven loop */
    while (app.running) {
        struct pollfd pfds[3];
        int np = 0;

        if (xfd >= 0) {
            pfds[np].fd = xfd;
            pfds[np].events = POLLIN;
            np++;
        }
        pfds[np].fd = ipc_fd;
        pfds[np].events = POLLIN;
        int ipc_idx = np++;

        int sig_idx = -1;
        if (app.sig_pipe[0] >= 0) {
            pfds[np].fd = app.sig_pipe[0];
            pfds[np].events = POLLIN;
            sig_idx = np++;
        }

        int pr = poll(pfds, (nfds_t)np, 1500);
        if (pr < 0 && errno != EINTR) {
            break;
        }

        if (sig_idx >= 0 && (pfds[sig_idx].revents & POLLIN)) {
            char buf[32];
            ssize_t n = read(app.sig_pipe[0], buf, sizeof(buf));
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] == (char)SIGHUP) {
                    rmp_log(RMP_LOG_INFO, "SIGHUP received — reloading config");
                    rmp_config_defaults(&app.cfg);
                    rmp_config_load(&app.cfg, NULL);
                    rebuild_slots(&app);
                    update_pause_states(&app);
                } else {
                    app.running = false;
                }
            }
        }

        if (pfds[ipc_idx].revents & POLLIN) {
            rmp_ipc_server_handle(ipc_fd, handle_ipc, &app);
        }

        bool mon_chg = false, stack_chg = false, state_chg = false;
        rmp_x11_process_events(app.x11, &mon_chg, &stack_chg, &state_chg);

        if (mon_chg) {
            rmp_log(RMP_LOG_INFO, "Monitor layout changed — adapting wallpapers");
            rebuild_slots(&app);
            update_pause_states(&app);
        } else {
            if (stack_chg) {
                unsigned long wins[RMP_MAX_MONITORS];
                int nw = 0;
                collect_own_wins(&app, wins, &nw);
                rmp_x11_restack_all(app.x11, wins, nw, app.cfg.layer);
            }
            if (state_chg) {
                update_pause_states(&app);
            }
        }

        /* Pump player events */
        for (int i = 0; i < app.slot_count; i++) {
            if (app.slots[i].player) {
                rmp_player_poll(app.slots[i].player);
            }
        }

        /* Low-frequency battery check (every 10s) */
        if (app.cfg.pause_battery) {
            time_t now = time(NULL);
            if (now - app.last_battery_check >= 10) {
                app.last_battery_check = now;
                bool batt = is_on_battery();
                if (batt != app.on_battery) {
                    app.on_battery = batt;
                    update_pause_states(&app);
                }
            }
        }
    }

    rmp_log(RMP_LOG_INFO, "Shutting down RMP cleanly");
    destroy_slots(&app);
    rmp_x11_close(app.x11);
    rmp_ipc_server_close(ipc_fd, sock_path);
    unlink(pid_path);
    if (app.sig_pipe[0] >= 0) close(app.sig_pipe[0]);
    if (app.sig_pipe[1] >= 0) close(app.sig_pipe[1]);
    return 0;
}

static void launch_gui(const char *exe_path) {
    /* Look for rmp-gui next to executable, in $APPDIR/usr/bin, or in PATH */
    char candidate[RMP_MAX_PATH + 32];
    const char *appdir = getenv("APPDIR");
    if (appdir && *appdir) {
        int n = snprintf(candidate, sizeof(candidate), "%s/usr/bin/rmp-gui", appdir);
        if (n > 0 && n < (int)sizeof(candidate) && access(candidate, X_OK) == 0) {
            char *argv[] = { candidate, NULL };
            execv(candidate, argv);
        }
    }
    if (exe_path && *exe_path) {
        char dir[RMP_MAX_PATH];
        rmp_strlcpy(dir, exe_path, sizeof(dir));
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            int n = snprintf(candidate, sizeof(candidate), "%s/rmp-gui", dir);
            if (n > 0 && n < (int)sizeof(candidate) && access(candidate, X_OK) == 0) {
                char *argv[] = { candidate, NULL };
                execv(candidate, argv);
            }
            n = snprintf(candidate, sizeof(candidate), "%s/../gui/rmp-gui", dir);
            if (n > 0 && n < (int)sizeof(candidate) && access(candidate, X_OK) == 0) {
                char *argv[] = { candidate, NULL };
                execv(candidate, argv);
            }
        }
    }
    char *argv[] = { "rmp-gui", NULL };
    execvp("rmp-gui", argv);
    fprintf(stderr, "Error: rmp-gui not found. Install GTK3 Python bindings or run from AppImage.\n");
    exit(1);
}

static int cmd_monitors(void) {
    RmpX11 *x = rmp_x11_open();
    if (!x) {
        fprintf(stderr, "Error: Cannot connect to X11 display.\n");
        return 1;
    }
    RmpMonitor mons[RMP_MAX_MONITORS];
    int n = rmp_x11_get_monitors(x, mons, RMP_MAX_MONITORS);
    printf("Desktop shell: %s\n", rmp_x11_desktop_shell(x));
    printf("Connected monitors: %d\n", n);
    for (int i = 0; i < n; i++) {
        printf("  %s: %dx%d+%d+%d @ %.1f Hz%s\n",
               mons[i].name, mons[i].width, mons[i].height,
               mons[i].x, mons[i].y, mons[i].refresh_hz,
               mons[i].primary ? " [primary]" : "");
    }
    int vx, vy, vw, vh;
    rmp_x11_get_virtual_bounds(x, &vx, &vy, &vw, &vh);
    printf("Virtual span bounds: %dx%d+%d+%d\n", vw, vh, vx, vy);
    rmp_x11_close(x);
    return 0;
}

static int cmd_check(void) {
    char backend[128] = "";
    RmpBackendType bt = rmp_mpv_probe(backend, sizeof(backend));
    printf("RMP v%s System Check\n", RMP_VERSION);
    printf("  Playback backend : %s\n", backend);
    printf("  Session type     : %s\n",
           rmp_is_wayland_session() ? "Wayland" : "X11");
    printf("  DISPLAY          : %s\n", getenv("DISPLAY") ? getenv("DISPLAY") : "(unset)");
    printf("  Desktop          : %s\n",
           getenv("XDG_CURRENT_DESKTOP") ? getenv("XDG_CURRENT_DESKTOP") : "(unknown)");

    /* Check VA-API / NVDEC drivers */
    bool has_va = access("/usr/lib/x86_64-linux-gnu/dri/iHD_drv_video.so", F_OK) == 0 ||
                  access("/usr/lib/x86_64-linux-gnu/dri/i965_drv_video.so", F_OK) == 0 ||
                  access("/usr/lib/x86_64-linux-gnu/dri/radeonsi_drv_video.so", F_OK) == 0 ||
                  access("/usr/lib/dri/iHD_drv_video.so", F_OK) == 0 ||
                  access("/usr/lib/dri/radeonsi_drv_video.so", F_OK) == 0;
    bool has_nv = access("/usr/lib/x86_64-linux-gnu/libcuda.so.1", F_OK) == 0 ||
                  access("/usr/lib/libcuda.so.1", F_OK) == 0;
    printf("  VA-API drivers   : %s\n", has_va ? "detected" : "not found");
    printf("  CUDA/NVDEC       : %s\n", has_nv ? "detected" : "not detected");

    char cfg_path[RMP_MAX_PATH];
    rmp_get_config_path(cfg_path, sizeof(cfg_path));
    printf("  Config file      : %s\n", cfg_path);
    printf("  Autostart        : %s\n", rmp_autostart_enabled() ? "enabled" : "disabled");

    if (bt == RMP_BACKEND_NONE) {
        printf("\nInstall playback engine:\n");
        printf("  Linux Mint / Ubuntu / Debian: sudo apt install libmpv2\n");
        printf("  Arch / Manjaro / EndeavourOS: sudo pacman -S mpv\n");
        return 1;
    }
    return 0;
}

static void print_help(void) {
    printf(
        "RMP Live Wallpaper v%s — Ultra-lightweight 4K/8K Live Wallpaper for Linux\n"
        "%s\n\n"
        "Usage:\n"
        "  rmp                              Launch GUI control panel\n"
        "  rmp start [options] [video]      Start live wallpaper daemon\n"
        "  rmp stop                         Stop running daemon\n"
        "  rmp restart                      Restart daemon\n"
        "  rmp set <video>                  Change wallpaper live (all / default)\n"
        "  rmp set-mon <MONITOR> <video>    Assign wallpaper to a specific monitor\n"
        "  rmp pause | resume | toggle      Control playback\n"
        "  rmp mute | unmute                Mute/unmute audio (zero-overhead when muted)\n"
        "  rmp volume <0-100>               Set volume\n"
        "  rmp scale <fill|fit|stretch|center>\n"
        "  rmp mode <per-monitor|clone|span>\n"
        "  rmp preset <lossless|balanced|eco>\n"
        "  rmp layer <auto|above-desktop|desktop|below|root>\n"
        "  rmp reload                       Reload config & re-detect monitors\n"
        "  rmp status                       Show live daemon status\n"
        "  rmp monitors                     List connected monitors\n"
        "  rmp autostart <on|off|status>    Manage login autostart\n"
        "  rmp check                        Diagnose system & GPU acceleration\n"
        "  rmp gui                          Launch graphical control panel\n"
        "  rmp --version | --help           Show version / help\n\n"
        "Start options:\n"
        "  -f, --foreground                 Run in foreground (no fork)\n"
        "  --mode <per-monitor|clone|span>  Multi-monitor layout mode\n"
        "  --scale <fill|fit|stretch|center> Video scaling mode\n"
        "  --preset <lossless|balanced|eco> Quality/power preset\n"
        "  --layer <mode>                   Desktop window layer\n"
        "  --hwdec <driver>                 auto-safe, vaapi, nvdec, vdpau, vulkan, no\n"
        "  --vo <driver>                    auto, gpu, gpu-next, x11\n"
        "  --fps-limit <N>                  Cap FPS (0 = native full FPS)\n"
        "  --unmute                         Enable audio\n"
        "  --debug                          Verbose debug logging\n",
        RMP_VERSION, RMP_REPO_URL);
}

static int ipc_cmd_print(const char *cmd) {
    char reply[RMP_MAX_LINE * 2];
    if (rmp_ipc_send(cmd, reply, sizeof(reply)) != 0) {
        fprintf(stderr, "RMP daemon is not running.\n");
        return 1;
    }
    if (reply[0]) {
        fputs(reply, stdout);
        if (reply[strlen(reply) - 1] != '\n') putchar('\n');
    }
    return strncmp(reply, "error", 5) == 0 ? 1 : 0;
}

int main(int argc, char **argv) {
    const char *exe_path = argv[0];
    char resolved_exe[RMP_MAX_PATH];
    if (realpath(argv[0], resolved_exe)) exe_path = resolved_exe;

    RmpConfig cfg;
    rmp_config_defaults(&cfg);
    rmp_config_load(&cfg, NULL);
    g_rmp_log_level = cfg.log_level;

    if (argc < 2) {
        launch_gui(exe_path);
        return 0;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "help") == 0) {
        print_help();
        return 0;
    }
    if (strcmp(cmd, "-v") == 0 || strcmp(cmd, "--version") == 0 || strcmp(cmd, "version") == 0) {
        printf("RMP v%s\n", RMP_VERSION);
        return 0;
    }
    if (strcmp(cmd, "gui") == 0) {
        launch_gui(exe_path);
        return 0;
    }
    if (strcmp(cmd, "check") == 0) {
        return cmd_check();
    }
    if (strcmp(cmd, "monitors") == 0) {
        return cmd_monitors();
    }
    if (strcmp(cmd, "stop") == 0) {
        return ipc_cmd_print("quit");
    }
    if (strcmp(cmd, "status") == 0) {
        return ipc_cmd_print("status");
    }
    if (strcmp(cmd, "pause") == 0 || strcmp(cmd, "resume") == 0 ||
        strcmp(cmd, "toggle") == 0 || strcmp(cmd, "mute") == 0 ||
        strcmp(cmd, "unmute") == 0 || strcmp(cmd, "reload") == 0) {
        return ipc_cmd_print(cmd);
    }
    if (strcmp(cmd, "volume") == 0 || strcmp(cmd, "scale") == 0 ||
        strcmp(cmd, "mode") == 0 || strcmp(cmd, "preset") == 0 ||
        strcmp(cmd, "layer") == 0 || strcmp(cmd, "set") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: rmp %s <value>\n", cmd);
            return 1;
        }
        char buf[RMP_MAX_PATH + 64];
        snprintf(buf, sizeof(buf), "%s %s", cmd, argv[2]);
        return ipc_cmd_print(buf);
    }
    if (strcmp(cmd, "set-mon") == 0) {
        if (argc < 4) {
            fprintf(stderr, "Usage: rmp set-mon <MONITOR> <video>\n");
            return 1;
        }
        char buf[RMP_MAX_PATH + RMP_MAX_NAME + 32];
        snprintf(buf, sizeof(buf), "set-mon %s %s", argv[2], argv[3]);
        return ipc_cmd_print(buf);
    }
    if (strcmp(cmd, "autostart") == 0) {
        const char *sub = argc >= 3 ? argv[2] : "status";
        if (strcmp(sub, "on") == 0 || strcmp(sub, "enable") == 0) {
            if (rmp_autostart_set(true, exe_path) == 0) {
                cfg.autostart = true;
                rmp_config_save(&cfg, NULL);
                printf("Autostart enabled.\n");
                return 0;
            }
            fprintf(stderr, "Failed to enable autostart.\n");
            return 1;
        } else if (strcmp(sub, "off") == 0 || strcmp(sub, "disable") == 0) {
            rmp_autostart_set(false, exe_path);
            cfg.autostart = false;
            rmp_config_save(&cfg, NULL);
            printf("Autostart disabled.\n");
            return 0;
        } else {
            printf("Autostart: %s\n", rmp_autostart_enabled() ? "enabled" : "disabled");
            return 0;
        }
    }
    if (strcmp(cmd, "config") == 0) {
        char path[RMP_MAX_PATH];
        rmp_get_config_path(path, sizeof(path));
        if (argc >= 3 && strcmp(argv[2], "path") == 0) {
            printf("%s\n", path);
            return 0;
        }
        printf("Config: %s\n", path);
        printf("  video=%s\n  mode=%s\n  scale=%s\n  preset=%s\n  layer=%s\n"
               "  hwdec=%s\n  vo=%s\n  fps_limit=%d\n  mute=%s\n  volume=%d\n"
               "  pause_fullscreen=%s\n  pause_maximized=%s\n  pause_battery=%s\n",
               cfg.video, rmp_mode_to_str(cfg.mode), rmp_scale_to_str(cfg.scale),
               rmp_preset_to_str(cfg.preset), rmp_layer_to_str(cfg.layer),
               cfg.hwdec, cfg.vo, cfg.fps_limit,
               cfg.mute ? "true" : "false", cfg.volume,
               cfg.pause_fullscreen ? "true" : "false",
               cfg.pause_maximized ? "true" : "false",
               cfg.pause_battery ? "true" : "false");
        return 0;
    }
    if (strcmp(cmd, "restart") == 0) {
        char reply[128];
        rmp_ipc_send("quit", reply, sizeof(reply));
        struct timespec ts = { 0, 300000000L };
        nanosleep(&ts, NULL);
        return run_daemon(&cfg, exe_path, false);
    }

    if (strcmp(cmd, "start") == 0) {
        bool foreground = false;
        bool config_dirty = false;
        for (int i = 2; i < argc; i++) {
            const char *a = argv[i];
            if (strcmp(a, "-f") == 0 || strcmp(a, "--foreground") == 0) {
                foreground = true;
            } else if (strcmp(a, "--debug") == 0) {
                cfg.log_level = RMP_LOG_DEBUG;
                g_rmp_log_level = RMP_LOG_DEBUG;
            } else if (strcmp(a, "--unmute") == 0) {
                cfg.mute = false;
                config_dirty = true;
            } else if (strcmp(a, "--mute") == 0) {
                cfg.mute = true;
                config_dirty = true;
            } else if (strcmp(a, "--mode") == 0 && i + 1 < argc) {
                cfg.mode = rmp_str_to_mode(argv[++i]);
                config_dirty = true;
            } else if (strcmp(a, "--scale") == 0 && i + 1 < argc) {
                cfg.scale = rmp_str_to_scale(argv[++i]);
                config_dirty = true;
            } else if (strcmp(a, "--preset") == 0 && i + 1 < argc) {
                cfg.preset = rmp_str_to_preset(argv[++i]);
                config_dirty = true;
            } else if (strcmp(a, "--layer") == 0 && i + 1 < argc) {
                cfg.layer = rmp_str_to_layer(argv[++i]);
                config_dirty = true;
            } else if (strcmp(a, "--hwdec") == 0 && i + 1 < argc) {
                rmp_strlcpy(cfg.hwdec, argv[++i], sizeof(cfg.hwdec));
                config_dirty = true;
            } else if (strcmp(a, "--vo") == 0 && i + 1 < argc) {
                rmp_strlcpy(cfg.vo, argv[++i], sizeof(cfg.vo));
                config_dirty = true;
            } else if (strcmp(a, "--fps-limit") == 0 && i + 1 < argc) {
                cfg.fps_limit = atoi(argv[++i]);
                config_dirty = true;
            } else if (a[0] != '-') {
                char abs_vid[RMP_MAX_PATH];
                if (realpath(a, abs_vid)) {
                    rmp_strlcpy(cfg.video, abs_vid, sizeof(cfg.video));
                } else {
                    rmp_strlcpy(cfg.video, a, sizeof(cfg.video));
                }
                config_dirty = true;
            } else {
                fprintf(stderr, "Unknown option: %s\n", a);
                return 1;
            }
        }
        if (config_dirty) {
            rmp_config_save(&cfg, NULL);
        }
        return run_daemon(&cfg, exe_path, foreground);
    }

    /* Convenience: `rmp /path/to/video.mp4` starts directly */
    if (access(cmd, R_OK) == 0) {
        char abs_vid[RMP_MAX_PATH];
        if (realpath(cmd, abs_vid)) {
            rmp_strlcpy(cfg.video, abs_vid, sizeof(cfg.video));
        } else {
            rmp_strlcpy(cfg.video, cmd, sizeof(cfg.video));
        }
        rmp_config_save(&cfg, NULL);
        return run_daemon(&cfg, exe_path, false);
    }

    fprintf(stderr, "Unknown command: %s\nRun 'rmp --help' for usage.\n", cmd);
    return 1;
}
