#!/usr/bin/env python3
"""Check that a ripped file is exactly the audio the test server sends
(a repetition of one silent MP3 frame), i.e. no transport framing such as
HTTP chunk headers or ICY metadata leaked into it."""
import sys
FRAME = b"\xff\xfb\x90\x00" + b"\x00" * 413
data = open(sys.argv[1], "rb").read()
if len(data) < 20000:
    print("too short: %d bytes" % len(data)); sys.exit(1)
expect = (FRAME * (len(data) // len(FRAME) + 1))[:len(data)]
if data != expect:
    i = next(k for k in range(len(data)) if data[k] != expect[k])
    print("mismatch at byte %d: %r" % (i, data[max(0, i - 8):i + 24])); sys.exit(1)
print("audio data intact (%d bytes)" % len(data))
