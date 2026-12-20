// A click or a wheel turn in a headless compositor, for trying the window
// without showing it (tests/tools/headless.fish). Not
// built by CMake, and not for the desktop's own compositor:
//
//   wayland-scanner client-header virtual-pointer.xml vp.h
//   wayland-scanner private-code virtual-pointer.xml vp-p.c
//   cc -o vpc vpc.c vp-p.c (pkg-config --cflags --libs wayland-client)
//   env WAYLAND_DISPLAY=wayland-N ./vpc click X Y
//   env WAYLAND_DISPLAY=wayland-N ./vpc scroll X Y STEPS   (down; negative is up)
//   env WAYLAND_DISPLAY=wayland-N ./vpc seq STEP...
//
// A seq is several steps by one pointer: "move X Y", "left", "right" (a click
// of that button where the pointer is) and "wait MSEC". The pointer exists
// only while this runs, and a menu or a tooltip goes away with it, so what a
// right click or a hover brings up is there to screenshot only during a
// trailing wait: "seq move 600 300 right wait 300 move 640 330 wait 3000".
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
static void press(struct wl_display *dpy, struct zwlr_virtual_pointer_v1 *p, uint32_t t, uint32_t button) {
    zwlr_virtual_pointer_v1_button(p, t, button, 1); zwlr_virtual_pointer_v1_frame(p);
    wl_display_roundtrip(dpy); usleep(80000);
    zwlr_virtual_pointer_v1_button(p, t + 80, button, 0); zwlr_virtual_pointer_v1_frame(p);
}
int main(int argc, char **argv) {
    int seq = argc > 2 && !strcmp(argv[1], "seq");
    if (argc < 4 && !seq) return 2;
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) return 1;
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &l, NULL);
    wl_display_roundtrip(dpy);
    if (!mgr) return 1;
    struct zwlr_virtual_pointer_v1 *p = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(mgr, NULL);
    uint32_t t = 1000;
    if (seq) {
        for (int i = 2; i < argc; i++, t += 200) {
            if (!strcmp(argv[i], "move") && i + 2 < argc) {
                zwlr_virtual_pointer_v1_motion_absolute(p, t, atoi(argv[i + 1]), atoi(argv[i + 2]), 1280, 800);
                zwlr_virtual_pointer_v1_frame(p);
                i += 2;
            } else if (!strcmp(argv[i], "left")) {
                press(dpy, p, t, 0x110);
            } else if (!strcmp(argv[i], "right")) {
                press(dpy, p, t, 0x111);
            } else if (!strcmp(argv[i], "wait") && i + 1 < argc) {
                wl_display_roundtrip(dpy); usleep(atoi(argv[++i]) * 1000);
            } else {
                return 2;
            }
            wl_display_roundtrip(dpy); usleep(150000);
        }
        return 0;
    }
    zwlr_virtual_pointer_v1_motion_absolute(p, t, atoi(argv[2]), atoi(argv[3]), 1280, 800);
    zwlr_virtual_pointer_v1_frame(p);
    wl_display_roundtrip(dpy); usleep(150000);
    if (!strcmp(argv[1], "click")) {
        press(dpy, p, t + 10, 0x110);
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
