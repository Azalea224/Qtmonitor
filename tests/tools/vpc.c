// A click or a wheel turn in a headless compositor, for trying the window
// without showing it (tests/tools/headless.fish). Not
// built by CMake, and not for the desktop's own compositor:
//
//   wayland-scanner client-header virtual-pointer.xml vp.h
//   wayland-scanner private-code virtual-pointer.xml vp-p.c
//   cc -o vpc vpc.c vp-p.c (pkg-config --cflags --libs wayland-client)
//   env WAYLAND_DISPLAY=wayland-N ./vpc click X Y
//   env WAYLAND_DISPLAY=wayland-N ./vpc scroll X Y STEPS   (down; negative is up)
//
// X and Y are pixels of a 1280x800 output. It speaks wlroots' virtual
// pointer protocol, whose requests virtual-pointer.xml names.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include "vp.h"
static struct zwlr_virtual_pointer_manager_v1 *mgr;
static void global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t v) {
    if (!strcmp(iface, "zwlr_virtual_pointer_manager_v1"))
        mgr = wl_registry_bind(r, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener l = { global, gone };
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) return 1;
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &l, NULL);
    wl_display_roundtrip(dpy);
    if (!mgr) return 1;
    struct zwlr_virtual_pointer_v1 *p = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(mgr, NULL);
    uint32_t t = 1000;
    zwlr_virtual_pointer_v1_motion_absolute(p, t, atoi(argv[2]), atoi(argv[3]), 1280, 800);
    zwlr_virtual_pointer_v1_frame(p);
    wl_display_roundtrip(dpy); usleep(150000);
    if (!strcmp(argv[1], "click")) {
        zwlr_virtual_pointer_v1_button(p, t + 10, 0x110, 1); zwlr_virtual_pointer_v1_frame(p);
        wl_display_roundtrip(dpy); usleep(80000);
        zwlr_virtual_pointer_v1_button(p, t + 90, 0x110, 0); zwlr_virtual_pointer_v1_frame(p);
    } else if (argc > 4) {
        int n = atoi(argv[4]);
        for (int i = 0; i < abs(n); i++) {
            zwlr_virtual_pointer_v1_axis_source(p, 0);
            zwlr_virtual_pointer_v1_axis_discrete(p, t + 10 * i, 0, wl_fixed_from_int(n > 0 ? 15 : -15), n > 0 ? 1 : -1);
            zwlr_virtual_pointer_v1_frame(p);
            wl_display_roundtrip(dpy); usleep(30000);
        }
    }
    wl_display_roundtrip(dpy); usleep(100000);
    return 0;
}
