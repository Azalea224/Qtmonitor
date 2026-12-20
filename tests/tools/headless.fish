#!/usr/bin/env fish
# The window tried without a screen: a headless sway that nothing on the
# desktop sees, with screenshots and real clicks (CLAUDE.md,
# "Trying the window"). Needs sway, grim, wayland-scanner and a C compiler.
#
#   headless.fish start                 a headless sway, 1280x800
#   headless.fish run <command...>      start a program in it
#   headless.fish shot <file.png>       a screenshot of it
#   headless.fish click <x> <y>         a left click, in the output's pixels
#   headless.fish scroll <x> <y> <n>    n wheel steps down (negative: up)
#   headless.fish seq <step...>         several steps by one pointer: move <x>
#                                       <y>, left, right, wait <msec>. For a
#                                       context menu or a tooltip, which last
#                                       only while the pointer does: run it
#                                       in the background with a trailing
#                                       wait and take the shot meanwhile.
#   headless.fish env                   the WAYLAND_DISPLAY and SWAYSOCK to use
#   headless.fish stop                  end it, and whatever runs in it
#
# sway runs as the user unit qtmonitor-test-sway: started from a shell it has been
# seen killed as it starts. Its seat has no pointer, so sway's own "seat
# cursor" reaches nobody; the clicks come from vpc.c beside this file, a
# client of wlroots' virtual pointer.

set -l unit qtmonitor-test-sway
set -l here (path dirname (status filename))
set -l state $XDG_RUNTIME_DIR/qtmonitor-headless

function __die
    echo "headless.fish: $argv" >&2
    exit 1
end

function __sock --inherit-variable unit
    set -l pid (systemctl --user show $unit -p MainPID --value 2>/dev/null)
    test -n "$pid"; and test "$pid" != 0; or return 1
    echo $XDG_RUNTIME_DIR/sway-ipc.(id -u).$pid.sock
end

function __display --inherit-variable state
    test -s $state/display; and cat $state/display
end

switch "$argv[1]"
    case start
        for tool in sway swaymsg grim wayland-scanner cc
            command -q $tool; or __die "$tool not found on PATH"
        end
        if set -l sock (__sock)
            echo "already running: "(__display)
            exit 0
        end
        mkdir -p $state; or __die "can't create $state"
        rm -f $state/display
        printf '%s\n' 'output HEADLESS-1 resolution 1280x800 position 0 0' \
            'default_border none' 'focus_follows_mouse no' >$state/sway.conf
        # The clicks' tool, built where nothing of the tree changes.
        wayland-scanner client-header $here/virtual-pointer.xml $state/vp.h
        and wayland-scanner private-code $here/virtual-pointer.xml $state/vp-p.c
        and cc -o $state/vpc -I$state $here/vpc.c $state/vp-p.c (pkg-config --cflags --libs wayland-client | string split ' ')
        or __die "building vpc failed"
        systemctl --user reset-failed $unit 2>/dev/null
        systemd-run --user --quiet --unit $unit --collect \
            -E WLR_BACKENDS=headless -E WLR_RENDERER=pixman -E WLR_LIBINPUT_NO_DEVICES=1 \
            -E XDG_CURRENT_DESKTOP=sway \
            -p UnsetEnvironment="WAYLAND_DISPLAY HYPRLAND_INSTANCE_SIGNATURE DISPLAY SWAYSOCK" \
            sway -c $state/sway.conf
        or __die "starting sway failed"
        for i in (seq 50)
            set -l sock (__sock); and test -S "$sock"; and break
            sleep 0.1
        end
        set -l sock (__sock); or __die "sway didn't start (journalctl --user -u $unit)"
        # The display sway made is the one its children are given.
        env SWAYSOCK=$sock swaymsg -q exec "sh -c 'echo \$WAYLAND_DISPLAY > $state/display'"
        for i in (seq 30)
            test -s $state/display; and break
            sleep 0.1
        end
        test -s $state/display; or __die "sway didn't say its display"
        test (__display) != "$WAYLAND_DISPLAY"; or __die "that is the desktop's own display"
        echo "started: "(__display)
    case run
        set -l sock (__sock); or __die "not started"
        test (count $argv) -ge 2; or __die "run what?"
        env SWAYSOCK=$sock swaymsg -q exec -- (string escape -- $argv[2..] | string join ' ')
    case shot
        set -l display (__display); or __die "not started"
        test (count $argv) -eq 2; or __die "shot <file.png>"
        env WAYLAND_DISPLAY=$display grim $argv[2]
    case click
        set -l display (__display); or __die "not started"
        test (count $argv) -eq 3; or __die "click <x> <y>"
        env WAYLAND_DISPLAY=$display $state/vpc click $argv[2] $argv[3]
    case scroll
        set -l display (__display); or __die "not started"
        test (count $argv) -eq 4; or __die "scroll <x> <y> <steps>"
        env WAYLAND_DISPLAY=$display $state/vpc scroll $argv[2] $argv[3] $argv[4]
    case seq
        set -l display (__display); or __die "not started"
        test (count $argv) -ge 2; or __die "seq <step...>"
        env WAYLAND_DISPLAY=$display $state/vpc seq $argv[2..]
    case env
        set -l display (__display); or __die "not started"
        echo "WAYLAND_DISPLAY=$display"
        echo "SWAYSOCK="(__sock)
    case stop
        systemctl --user stop $unit 2>/dev/null
        rm -rf $state
        echo stopped
    case '*'
        __die "start | run <command...> | shot <file.png> | click <x> <y> | scroll <x> <y> <steps> | seq <step...> | env | stop"
end
