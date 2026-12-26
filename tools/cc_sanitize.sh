#!/bin/sh
# cc with AddressSanitizer + UndefinedBehaviorSanitizer, for the host simulator (CC=tools/cc_sanitize.sh
# python3 tools/build.py ../app --host): base/tools/build.py takes CC as one program, so the flags live here.
exec "${SAN_CC:-cc}" -fsanitize=address,undefined -fno-omit-frame-pointer -g "$@"
