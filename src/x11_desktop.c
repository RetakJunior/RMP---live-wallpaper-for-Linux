#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "x11_desktop.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/shape.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct RmpX11 {
    Display *dpy;
    int screen;
    Window root;

    int rr_event_base;
    int rr_error_base;
    bool has_randr;
    bool has_xfixes;

    Atom atom_wm_type;
    Atom atom_wm_type_desktop;
    Atom atom_wm_type_dock;
    Atom atom_wm_state;
    Atom atom_wm_state_below;
    Atom atom_wm_state_sticky;
    Atom atom_wm_state_skip_taskbar;
    Atom atom_wm_state_skip_pager;
    Atom atom_wm_state_fullscreen;
    Atom atom_wm_state_max_h;
    Atom atom_wm_state_max_v;
    Atom atom_wm_state_hidden;
    Atom atom_wm_desktop;
    Atom atom_current_desktop;
    Atom atom_client_list;
    Atom atom_client_list_stacking;
    Atom atom_active_window;
    Atom atom_motif_hints;
    Atom atom_opacity;

    char desktop_shell[64];
};

static int g_x_error_ignored = 0;
static int rmp_x_error_handler(Display *dpy, XErrorEvent *ev) {
    (void)dpy;
    (void)ev;
    g_x_error_ignored++;
    return 0;
}

static void detect_desktop_shell(RmpX11 *x) {
    rmp_strlcpy(x->desktop_shell, "none", sizeof(x->desktop_shell));

    Window root_ret = None, parent_ret = None;
    Window *children = NULL;
    unsigned int nchildren = 0;

    if (!XQueryTree(x->dpy, x->root, &root_ret, &parent_ret, &children, &nchildren)) {
        return;
    }

    for (unsigned int i = 0; i < nchildren; i++) {
        Window w = children[i];
        Atom type = None;
        int format = 0;
        unsigned long nitems = 0, after = 0;
        unsigned char *data = NULL;
        bool is_desktop = false;

        if (XGetWindowProperty(x->dpy, w, x->atom_wm_type, 0, 16, False, XA_ATOM,
                               &type, &format, &nitems, &after, &data) == Success && data) {
            Atom *atoms = (Atom *)data;
            for (unsigned long k = 0; k < nitems; k++) {
                if (atoms[k] == x->atom_wm_type_desktop) {
                    is_desktop = true;
                    break;
                }
            }
            XFree(data);
        }

        if (!is_desktop) continue;

        XClassHint ch;
        if (XGetClassHint(x->dpy, w, &ch)) {
            if (ch.res_name && strcasestr(ch.res_name, "rmp") == NULL) {
                rmp_strlcpy(x->desktop_shell, ch.res_name, sizeof(x->desktop_shell));
                if (ch.res_name) XFree(ch.res_name);
                if (ch.res_class) XFree(ch.res_class);
                break;
            }
            if (ch.res_name) XFree(ch.res_name);
            if (ch.res_class) XFree(ch.res_class);
        }
    }

    if (children) XFree(children);
}

RmpX11 *rmp_x11_open(void) {
    XSetErrorHandler(rmp_x_error_handler);

    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        return NULL;
    }

    RmpX11 *x = calloc(1, sizeof(*x));
    if (!x) {
        XCloseDisplay(dpy);
        return NULL;
    }

    x->dpy = dpy;
    x->screen = DefaultScreen(dpy);
    x->root = RootWindow(dpy, x->screen);

    x->atom_wm_type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
    x->atom_wm_type_desktop = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DESKTOP", False);
    x->atom_wm_type_dock = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
    x->atom_wm_state = XInternAtom(dpy, "_NET_WM_STATE", False);
    x->atom_wm_state_below = XInternAtom(dpy, "_NET_WM_STATE_BELOW", False);
    x->atom_wm_state_sticky = XInternAtom(dpy, "_NET_WM_STATE_STICKY", False);
    x->atom_wm_state_skip_taskbar = XInternAtom(dpy, "_NET_WM_STATE_SKIP_TASKBAR", False);
    x->atom_wm_state_skip_pager = XInternAtom(dpy, "_NET_WM_STATE_SKIP_PAGER", False);
    x->atom_wm_state_fullscreen = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
    x->atom_wm_state_max_h = XInternAtom(dpy, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    x->atom_wm_state_max_v = XInternAtom(dpy, "_NET_WM_STATE_MAXIMIZED_VERT", False);
    x->atom_wm_state_hidden = XInternAtom(dpy, "_NET_WM_STATE_HIDDEN", False);
    x->atom_wm_desktop = XInternAtom(dpy, "_NET_WM_DESKTOP", False);
    x->atom_current_desktop = XInternAtom(dpy, "_NET_CURRENT_DESKTOP", False);
    x->atom_client_list = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
    x->atom_client_list_stacking = XInternAtom(dpy, "_NET_CLIENT_LIST_STACKING", False);
    x->atom_active_window = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
    x->atom_motif_hints = XInternAtom(dpy, "_MOTIF_WM_HINTS", False);
    x->atom_opacity = XInternAtom(dpy, "_NET_WM_WINDOW_OPACITY", False);

    if (XRRQueryExtension(dpy, &x->rr_event_base, &x->rr_error_base)) {
        x->has_randr = true;
        XRRSelectInput(dpy, x->root, RRScreenChangeNotifyMask | RRCrtcChangeNotifyMask | RROutputChangeNotifyMask);
    }

    int xf_ev = 0, xf_err = 0;
    if (XFixesQueryExtension(dpy, &xf_ev, &xf_err)) {
        x->has_xfixes = true;
    }

    /* Event-driven: zero polling CPU! */
    XSelectInput(dpy, x->root, SubstructureNotifyMask | PropertyChangeMask | StructureNotifyMask);

    detect_desktop_shell(x);
    return x;
}

void rmp_x11_close(RmpX11 *x) {
    if (!x) return;
    if (x->dpy) XCloseDisplay(x->dpy);
    free(x);
}

int rmp_x11_fd(RmpX11 *x) {
    return x && x->dpy ? ConnectionNumber(x->dpy) : -1;
}

const char *rmp_x11_desktop_shell(RmpX11 *x) {
    return x ? x->desktop_shell : "none";
}

bool rmp_x11_has_desktop_window(RmpX11 *x) {
    return x && strcmp(x->desktop_shell, "none") != 0;
}

static int monitor_cmp(const void *a, const void *b) {
    const RmpMonitor *ma = (const RmpMonitor *)a;
    const RmpMonitor *mb = (const RmpMonitor *)b;
    if (ma->primary != mb->primary) return mb->primary - ma->primary;
    if (ma->x != mb->x) return ma->x - mb->x;
    return ma->y - mb->y;
}

static double crtc_refresh_hz(XRRScreenResources *res, RRMode mode_id) {
    if (!res) return 60.0;
    for (int i = 0; i < res->nmode; i++) {
        XRRModeInfo *m = &res->modes[i];
        if (m->id == mode_id) {
            double denom = (double)m->hTotal * (double)m->vTotal;
            if (denom > 0.0 && m->dotClock > 0) {
                return (double)m->dotClock / denom;
            }
            break;
        }
    }
    return 60.0;
}

int rmp_x11_get_monitors(RmpX11 *x, RmpMonitor *out, int max_count) {
    if (!x || !out || max_count <= 0) return 0;

    int count = 0;
    if (x->has_randr) {
        XRRScreenResources *res = XRRGetScreenResourcesCurrent(x->dpy, x->root);
        if (!res) res = XRRGetScreenResources(x->dpy, x->root);

        if (res) {
            RROutput primary_out = XRRGetOutputPrimary(x->dpy, x->root);

            for (int i = 0; i < res->noutput && count < max_count; i++) {
                XRROutputInfo *oi = XRRGetOutputInfo(x->dpy, res, res->outputs[i]);
                if (!oi) continue;
                if (oi->connection == RR_Connected && oi->crtc != None) {
                    XRRCrtcInfo *ci = XRRGetCrtcInfo(x->dpy, res, oi->crtc);
                    if (ci && ci->width > 0 && ci->height > 0) {
                        RmpMonitor *m = &out[count++];
                        memset(m, 0, sizeof(*m));
                        rmp_strlcpy(m->name, oi->name ? oi->name : "DISPLAY", sizeof(m->name));
                        m->x = ci->x;
                        m->y = ci->y;
                        m->width = (int)ci->width;
                        m->height = (int)ci->height;
                        m->refresh_hz = crtc_refresh_hz(res, ci->mode);
                        m->primary = (res->outputs[i] == primary_out);
                    }
                    if (ci) XRRFreeCrtcInfo(ci);
                }
                XRRFreeOutputInfo(oi);
            }
            XRRFreeScreenResources(res);
        }
    }

    if (count == 0) {
        /* Fallback to full X11 root dimensions */
        RmpMonitor *m = &out[0];
        memset(m, 0, sizeof(*m));
        rmp_strlcpy(m->name, "SCREEN-0", sizeof(m->name));
        m->x = 0;
        m->y = 0;
        m->width = DisplayWidth(x->dpy, x->screen);
        m->height = DisplayHeight(x->dpy, x->screen);
        m->refresh_hz = 60.0;
        m->primary = true;
        count = 1;
    }

    if (count > 1) {
        qsort(out, (size_t)count, sizeof(RmpMonitor), monitor_cmp);
    }
    return count;
}

void rmp_x11_get_virtual_bounds(RmpX11 *x, int *out_x, int *out_y, int *out_w, int *out_h) {
    RmpMonitor mons[RMP_MAX_MONITORS];
    int n = rmp_x11_get_monitors(x, mons, RMP_MAX_MONITORS);
    if (n <= 0) {
        *out_x = 0; *out_y = 0;
        *out_w = DisplayWidth(x->dpy, x->screen);
        *out_h = DisplayHeight(x->dpy, x->screen);
        return;
    }
    int min_x = mons[0].x, min_y = mons[0].y;
    int max_x = mons[0].x + mons[0].width, max_y = mons[0].y + mons[0].height;
    for (int i = 1; i < n; i++) {
        if (mons[i].x < min_x) min_x = mons[i].x;
        if (mons[i].y < min_y) min_y = mons[i].y;
        if (mons[i].x + mons[i].width > max_x) max_x = mons[i].x + mons[i].width;
        if (mons[i].y + mons[i].height > max_y) max_y = mons[i].y + mons[i].height;
    }
    *out_x = min_x;
    *out_y = min_y;
    *out_w = max_x - min_x;
    *out_h = max_y - min_y;
}

static void make_click_through(RmpX11 *x, Window w) {
    if (x->has_xfixes) {
        XserverRegion region = XFixesCreateRegion(x->dpy, NULL, 0);
        XFixesSetWindowShapeRegion(x->dpy, w, ShapeInput, 0, 0, region);
        XFixesDestroyRegion(x->dpy, region);
    } else {
        XRectangle empty = { 0, 0, 0, 0 };
        XShapeCombineRectangles(x->dpy, w, ShapeInput, 0, 0, &empty, 0, ShapeSet, Unsorted);
    }
}

static RmpLayerMode resolve_layer(RmpX11 *x, RmpLayerMode layer) {
    if (layer != RMP_LAYER_AUTO) return layer;
    detect_desktop_shell(x);
    /* Linux Mint Cinnamon (nemo-desktop), MATE (caja), XFCE (xfdesktop):
     * place wallpaper right above the opaque static desktop window and
     * strictly below every panel (DOCK) and normal application window. */
    if (rmp_x11_has_desktop_window(x)) {
        return RMP_LAYER_ABOVE_DESKTOP;
    }
    return RMP_LAYER_DESKTOP;
}

void rmp_x11_apply_layer(RmpX11 *x, unsigned long win_id, RmpLayerMode layer) {
    if (!x || !win_id) return;
    Window w = (Window)win_id;
    RmpLayerMode eff = resolve_layer(x, layer);

    /* Always mark borderless via Motif hints */
    unsigned long motif[5] = { 2, 0, 0, 0, 0 };
    XChangeProperty(x->dpy, w, x->atom_motif_hints, x->atom_motif_hints,
                    32, PropModeReplace, (unsigned char *)motif, 5);

    /* Show on all virtual workspaces */
    unsigned long all_ws = 0xFFFFFFFFUL;
    XChangeProperty(x->dpy, w, x->atom_wm_desktop, XA_CARDINAL,
                    32, PropModeReplace, (unsigned char *)&all_ws, 1);

    /* Window states */
    Atom states[4];
    int ns = 0;
    states[ns++] = x->atom_wm_state_below;
    states[ns++] = x->atom_wm_state_sticky;
    states[ns++] = x->atom_wm_state_skip_taskbar;
    states[ns++] = x->atom_wm_state_skip_pager;
    XChangeProperty(x->dpy, w, x->atom_wm_state, XA_ATOM,
                    32, PropModeReplace, (unsigned char *)states, ns);

    if (eff == RMP_LAYER_DESKTOP || eff == RMP_LAYER_ABOVE_DESKTOP) {
        Atom wt = x->atom_wm_type_desktop;
        XChangeProperty(x->dpy, w, x->atom_wm_type, XA_ATOM,
                        32, PropModeReplace, (unsigned char *)&wt, 1);
    } else {
        XDeleteProperty(x->dpy, w, x->atom_wm_type);
    }

    make_click_through(x, w);
    XFlush(x->dpy);
}

unsigned long rmp_x11_create_wallpaper_window(RmpX11 *x, int gx, int gy, int gw, int gh, RmpLayerMode layer) {
    if (!x) return 0;

    RmpLayerMode eff = resolve_layer(x, layer);

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.background_pixel = BlackPixel(x->dpy, x->screen);
    attrs.border_pixel = 0;
    attrs.backing_store = NotUseful;
    attrs.save_under = False;
    attrs.event_mask = StructureNotifyMask | ExposureMask;
    attrs.override_redirect = (eff == RMP_LAYER_ROOT) ? True : False;

    unsigned long mask = CWBackPixel | CWBorderPixel | CWEventMask | CWOverrideRedirect | CWBackingStore | CWSaveUnder;

    Window w = XCreateWindow(x->dpy, x->root, gx, gy,
                             (unsigned int)(gw > 0 ? gw : 1),
                             (unsigned int)(gh > 0 ? gh : 1),
                             0, CopyFromParent, InputOutput, CopyFromParent,
                             mask, &attrs);
    if (!w) return 0;

    XClassHint *ch = XAllocClassHint();
    if (ch) {
        ch->res_name = "rmp";
        ch->res_class = "RMP";
        XSetClassHint(x->dpy, w, ch);
        XFree(ch);
    }
    XStoreName(x->dpy, w, "RMP Live Wallpaper");

    rmp_x11_apply_layer(x, (unsigned long)w, layer);
    XMapWindow(x->dpy, w);
    XMoveResizeWindow(x->dpy, w, gx, gy, (unsigned int)gw, (unsigned int)gh);

    unsigned long wl = (unsigned long)w;
    rmp_x11_restack_all(x, &wl, 1, layer);
    XFlush(x->dpy);
    return wl;
}

void rmp_x11_destroy_window(RmpX11 *x, unsigned long win) {
    if (!x || !win) return;
    XDestroyWindow(x->dpy, (Window)win);
    XFlush(x->dpy);
}

void rmp_x11_move_resize_window(RmpX11 *x, unsigned long win, int gx, int gy, int gw, int gh) {
    if (!x || !win) return;
    XMoveResizeWindow(x->dpy, (Window)win, gx, gy,
                      (unsigned int)(gw > 0 ? gw : 1),
                      (unsigned int)(gh > 0 ? gh : 1));
    XFlush(x->dpy);
}

static bool window_is_in_list(Window w, unsigned long *wins, int count) {
    for (int i = 0; i < count; i++) {
        if (wins[i] == (unsigned long)w) return true;
    }
    return false;
}

static bool window_has_type(RmpX11 *x, Window w, Atom want) {
    Atom type = None;
    int format = 0;
    unsigned long nitems = 0, after = 0;
    unsigned char *data = NULL;
    bool found = false;
    if (XGetWindowProperty(x->dpy, w, x->atom_wm_type, 0, 16, False, XA_ATOM,
                           &type, &format, &nitems, &after, &data) == Success && data) {
        Atom *atoms = (Atom *)data;
        for (unsigned long i = 0; i < nitems; i++) {
            if (atoms[i] == want) { found = true; break; }
        }
        XFree(data);
    }
    return found;
}

static bool window_has_state(RmpX11 *x, Window w, Atom want) {
    Atom type = None;
    int format = 0;
    unsigned long nitems = 0, after = 0;
    unsigned char *data = NULL;
    bool found = false;
    if (XGetWindowProperty(x->dpy, w, x->atom_wm_state, 0, 32, False, XA_ATOM,
                           &type, &format, &nitems, &after, &data) == Success && data) {
        Atom *atoms = (Atom *)data;
        for (unsigned long i = 0; i < nitems; i++) {
            if (atoms[i] == want) { found = true; break; }
        }
        XFree(data);
    }
    return found;
}

void rmp_x11_restack_all(RmpX11 *x, unsigned long *wins, int count, RmpLayerMode layer) {
    if (!x || !wins || count <= 0) return;
    RmpLayerMode eff = resolve_layer(x, layer);

    if (eff == RMP_LAYER_ROOT || eff == RMP_LAYER_BELOW) {
        for (int i = 0; i < count; i++) {
            XLowerWindow(x->dpy, (Window)wins[i]);
        }
        XFlush(x->dpy);
        return;
    }

    if (eff == RMP_LAYER_ABOVE_DESKTOP) {
        /* Find the highest desktop window (e.g. nemo-desktop) and stack right above it,
         * while staying strictly below every DOCK/NORMAL window! */
        Window root_ret = None, parent_ret = None;
        Window *children = NULL;
        unsigned int nchildren = 0;
        Window highest_desktop = None;

        if (XQueryTree(x->dpy, x->root, &root_ret, &parent_ret, &children, &nchildren)) {
            for (unsigned int i = 0; i < nchildren; i++) {
                Window c = children[i];
                if (window_is_in_list(c, wins, count)) continue;
                if (window_has_type(x, c, x->atom_wm_type_desktop)) {
                    highest_desktop = c;
                }
            }
            if (children) XFree(children);
        }

        if (highest_desktop != None) {
            XWindowChanges wc;
            wc.sibling = highest_desktop;
            wc.stack_mode = Above;
            for (int i = 0; i < count; i++) {
                XConfigureWindow(x->dpy, (Window)wins[i], CWSibling | CWStackMode, &wc);
            }
            XFlush(x->dpy);
            return;
        }
    }

    /* Default desktop mode: lower to bottom */
    for (int i = 0; i < count; i++) {
        XLowerWindow(x->dpy, (Window)wins[i]);
    }
    XFlush(x->dpy);
}

void rmp_x11_process_events(RmpX11 *x, bool *monitors_changed, bool *stack_changed, bool *state_changed) {
    if (monitors_changed) *monitors_changed = false;
    if (stack_changed) *stack_changed = false;
    if (state_changed) *state_changed = false;
    if (!x) return;

    while (XPending(x->dpy) > 0) {
        XEvent ev;
        XNextEvent(x->dpy, &ev);

        if (x->has_randr &&
            (ev.type == x->rr_event_base + RRScreenChangeNotify ||
             ev.type == x->rr_event_base + RRNotify)) {
            XRRUpdateConfiguration(&ev);
            if (monitors_changed) *monitors_changed = true;
            if (stack_changed) *stack_changed = true;
            continue;
        }

        switch (ev.type) {
            case MapNotify:
            case UnmapNotify:
            case ConfigureNotify:
            case CirculateNotify:
                if (ev.type == MapNotify || ev.type == ConfigureNotify || ev.type == CirculateNotify) {
                    if (stack_changed) *stack_changed = true;
                }
                if (state_changed) *state_changed = true;
                break;
            case PropertyNotify:
                if (ev.xproperty.atom == x->atom_active_window ||
                    ev.xproperty.atom == x->atom_client_list ||
                    ev.xproperty.atom == x->atom_current_desktop ||
                    ev.xproperty.atom == x->atom_wm_state) {
                    if (state_changed) *state_changed = true;
                }
                if (ev.xproperty.atom == x->atom_client_list_stacking) {
                    if (stack_changed) *stack_changed = true;
                }
                break;
            default:
                break;
        }
    }
}

static long get_cardinal_prop(RmpX11 *x, Window w, Atom prop, long fallback) {
    Atom type = None;
    int format = 0;
    unsigned long nitems = 0, after = 0;
    unsigned char *data = NULL;
    long val = fallback;
    if (XGetWindowProperty(x->dpy, w, prop, 0, 1, False, XA_CARDINAL,
                           &type, &format, &nitems, &after, &data) == Success && data) {
        if (nitems >= 1 && format == 32) {
            val = *(long *)data;
        }
        XFree(data);
    }
    return val;
}

bool rmp_x11_monitor_is_covered(RmpX11 *x, const RmpMonitor *mon,
                                unsigned long *own_wins, int own_count,
                                bool check_fullscreen, bool check_maximized) {
    if (!x || !mon || (!check_fullscreen && !check_maximized)) return false;

    long cur_ws = get_cardinal_prop(x, x->root, x->atom_current_desktop, -1);

    Atom type = None;
    int format = 0;
    unsigned long nitems = 0, after = 0;
    unsigned char *data = NULL;

    if (XGetWindowProperty(x->dpy, x->root, x->atom_client_list, 0, 512, False, XA_WINDOW,
                           &type, &format, &nitems, &after, &data) != Success || !data) {
        return false;
    }

    Window *clients = (Window *)data;
    bool covered = false;

    for (unsigned long i = 0; i < nitems; i++) {
        Window w = clients[i];
        if (window_is_in_list(w, own_wins, own_count)) continue;

        /* Skip desktop/dock/minimized windows */
        if (window_has_type(x, w, x->atom_wm_type_desktop)) continue;
        if (window_has_type(x, w, x->atom_wm_type_dock)) continue;
        if (window_has_state(x, w, x->atom_wm_state_hidden)) continue;

        /* Skip windows on other workspaces */
        if (cur_ws >= 0) {
            long ws = get_cardinal_prop(x, w, x->atom_wm_desktop, cur_ws);
            if (ws != -1 && (unsigned long)ws != 0xFFFFFFFFUL && ws != cur_ws) {
                continue;
            }
        }

        XWindowAttributes wa;
        if (!XGetWindowAttributes(x->dpy, w, &wa)) continue;
        if (wa.map_state != IsViewable) continue;

        int wx = 0, wy = 0;
        Window child = None;
        XTranslateCoordinates(x->dpy, w, x->root, 0, 0, &wx, &wy, &child);

        /* Overlap check with this monitor */
        int ox1 = wx > mon->x ? wx : mon->x;
        int oy1 = wy > mon->y ? wy : mon->y;
        int ox2 = (wx + wa.width) < (mon->x + mon->width) ? (wx + wa.width) : (mon->x + mon->width);
        int oy2 = (wy + wa.height) < (mon->y + mon->height) ? (wy + wa.height) : (mon->y + mon->height);
        if (ox2 <= ox1 || oy2 <= oy1) continue;

        double overlap_area = (double)(ox2 - ox1) * (double)(oy2 - oy1);
        double mon_area = (double)mon->width * (double)mon->height;
        double ratio = mon_area > 0.0 ? overlap_area / mon_area : 0.0;

        if (check_fullscreen) {
            if (window_has_state(x, w, x->atom_wm_state_fullscreen) && ratio > 0.5) {
                covered = true;
                break;
            }
            /* Undecorated fullscreen game fallback */
            if (ratio >= 0.98) {
                covered = true;
                break;
            }
        }

        if (check_maximized) {
            if (window_has_state(x, w, x->atom_wm_state_max_h) &&
                window_has_state(x, w, x->atom_wm_state_max_v) &&
                ratio > 0.6) {
                covered = true;
                break;
            }
        }
    }

    XFree(data);
    return covered;
}
