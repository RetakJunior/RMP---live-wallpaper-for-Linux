#ifndef RMP_X11_DESKTOP_H
#define RMP_X11_DESKTOP_H

#include "rmp.h"

typedef struct RmpX11 RmpX11;

/* Open X11 display and initialize atoms + XRandR */
RmpX11 *rmp_x11_open(void);
void rmp_x11_close(RmpX11 *x);

/* Get X11 connection FD for poll() */
int rmp_x11_fd(RmpX11 *x);

/* Enumerate connected monitors via XRandR (sorted: primary first, then X/Y) */
int rmp_x11_get_monitors(RmpX11 *x, RmpMonitor *out, int max_count);

/* Bounding box covering all monitors (for span mode) */
void rmp_x11_get_virtual_bounds(RmpX11 *x, int *out_x, int *out_y, int *out_w, int *out_h);

/* Create click-through wallpaper window positioned at (gx, gy, gw, gh) */
unsigned long rmp_x11_create_wallpaper_window(RmpX11 *x, int gx, int gy, int gw, int gh, RmpLayerMode layer);
void rmp_x11_destroy_window(RmpX11 *x, unsigned long win);
void rmp_x11_move_resize_window(RmpX11 *x, unsigned long win, int gx, int gy, int gw, int gh);
void rmp_x11_apply_layer(RmpX11 *x, unsigned long win, RmpLayerMode layer);

/* Restack all tracked wallpaper windows according to layer mode */
void rmp_x11_restack_all(RmpX11 *x, unsigned long *wins, int count, RmpLayerMode layer);

/* Process pending X11 events.
 * Sets *monitors_changed if XRandR topology changed.
 * Sets *stack_changed if desktop window stacking may need refresh.
 * Sets *state_changed if active window / client state changed (for fullscreen pause). */
void rmp_x11_process_events(RmpX11 *x, bool *monitors_changed, bool *stack_changed, bool *state_changed);

/* Check if a monitor currently has a fullscreen or maximized window covering it.
 * `own_wins` are RMP's own wallpaper window IDs so we never trigger on ourselves. */
bool rmp_x11_monitor_is_covered(RmpX11 *x, const RmpMonitor *mon,
                                unsigned long *own_wins, int own_count,
                                bool check_fullscreen, bool check_maximized);

/* Detect desktop shell name (e.g. "nemo-desktop", "xfdesktop", "caja", or "none") */
const char *rmp_x11_desktop_shell(RmpX11 *x);

/* Check if a desktop window (like nemo-desktop) exists */
bool rmp_x11_has_desktop_window(RmpX11 *x);

#endif /* RMP_X11_DESKTOP_H */
