#!/usr/bin/env python3
import sys
from pathlib import Path


source = Path(sys.argv[1]).read_bytes()
target = Path(sys.argv[2])
lines = [
    "#ifndef A6000_MODS_MENU_PAYLOAD_BYTES_H",
    "#define A6000_MODS_MENU_PAYLOAD_BYTES_H",
    "const unsigned char mm_payload[MM_PAYLOAD_SIZE] = {",
]
for offset in range(0, len(source), 12):
    row = source[offset : offset + 12]
    lines.append("    " + ", ".join("0x%02x" % value for value in row) + ",")
lines += ["};", "#endif", ""]
target.write_text("\n".join(lines))
