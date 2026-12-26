#!/usr/bin/env python3
"""Print the frame rates that Bugdom recorded on an Apple TV.

First, copy the app's preferences file from the Apple TV:

    xcrun devicectl device copy from --device <device> \\
        --domain-type appDataContainer --domain-identifier <bundle ID> \\
        --source Library/Preferences/<bundle ID>.plist --destination .

Then run: tools/framestats.py <bundle ID>.plist
"""

import datetime
import plistlib
import struct
import sys

# These must match src/System/FrameStats.c
VERSION = 1
MAX_RECORDS = 32
HEADER = struct.Struct("<2I")
RECORD = struct.Struct("<4If3I2f7If2i")

if len(sys.argv) != 2:
    sys.exit(__doc__)

with open(sys.argv[1], "rb") as f:
    data = plistlib.load(f).get("Bugdom.FrameStats")

if data is None:
    sys.exit("No frame rates recorded yet.")

version, total = HEADER.unpack_from(data)
if version != VERSION or len(data) != HEADER.size + MAX_RECORDS * RECORD.size:
    sys.exit("These records are from another version of the game.")

print("Level  Started           Pixels     Hz  AA  Detail  Seconds  Average  Slowest second (x, z)      "
      "On time  Over 34 ms  Worst")

for i in range(max(0, total - MAX_RECORDS), total):
    (start, level, width, height, hz, aa, low_detail, frames, seconds, worst_ms,
     *buckets, slowest_fps, slowest_x, slowest_z) = RECORD.unpack_from(
        data, HEADER.size + (i % MAX_RECORDS) * RECORD.size)

    if frames == 0 or seconds == 0:
        continue

    # A frame is on time if it took one refresh: 16.7 ms at 60 Hz, or 20 ms at 50 Hz
    on_time = sum(buckets[:2]) if 0 < hz < 55 else buckets[0]

    started = datetime.datetime.fromtimestamp(start).strftime("%Y-%m-%d %H:%M")
    slowest = f"{slowest_fps:.1f} fps ({slowest_x}, {slowest_z})" if slowest_fps else "-"
    print(f"{level + 1:5}  {started}  {width}x{height:<5} {hz:3.0f}  {1 << aa if aa else 0:2}  "
          f"{'low' if low_detail else 'high':6}  {seconds:7.0f}  {frames / seconds:7.1f}  {slowest:26} "
          f"{100 * on_time / frames:6.1f}%  {sum(buckets[4:]):10}  {worst_ms:.0f} ms")
