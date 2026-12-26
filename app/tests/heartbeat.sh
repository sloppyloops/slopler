#!/bin/sh
# The Brick's messages through the FM-1's real USB driver (base/bsp/chip/usb.c) and app.h's hook: its heartbeat (0xFE)
# is counted, the clock, the state and a light come through. Run from anywhere.
set -eu
cd "$(dirname "$0")/../.."
D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
python3 - "$D" <<'P'
import sys, re
s = open("base/bsp/tests/sysex_queue_test.c").read()
i = s.index("#ifndef TEST_FRAMES")
h = open("app/app.h").read()
hook = h[h.index("static volatile uint32_t link_beats"):]; hook = hook[:hook.index("#endif")]
k = s.index("#include TEST_USB_C")
open(sys.argv[1] + "/t.c", "w").write(s[:k] + hook + s[k:i] + '''
static void preempt(void) {}
int main(void)
{
    static const uint8_t p[16] = {0x0F, 0xFE, 0, 0, 0x0F, 0xF8, 0, 0, 0x0B, 0xBF, 9, 3, 0x09, 0x92, 36, 127};
    uint32_t r = mi_r;
    in_isr = 1;
    assert(ep1_take(p, 16) == 1);
    assert(link_beats == 1u);
    assert(mi_w - r == 3u);              /* (the driver keeps the heartbeat to itself) */
    assert((midi_in_q[r % MQ] >> 8 & 0xFFu) == 0xF8u && (midi_in_q[(r + 1u) % MQ] >> 8) == 0x0309BFu && (midi_in_q[(r + 2u) % MQ] >> 8) == 0x7F2492u);
    puts("  ok   the heartbeat, the clock, the state and a light through the USB driver");
    return 0;
}
''')
P
cc -std=c11 -O1 -w -Ibase/bsp/chip -Ibase/bsp/tests/stub -Ibase/bsp/tests -DTEST_USB_C='"'"$PWD"'/base/bsp/chip/usb.c"' "$D/t.c" -o "$D/t"
"$D/t"
