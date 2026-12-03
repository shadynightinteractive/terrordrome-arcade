"""Packs Terrordrome Arcade's own files into build/payload.bin, the resource PAYLOAD of Install.exe.

Install.exe writes them next to itself: the game program and SDL3.dll at the top, everything else
under game\\ (the folder the game works in).  Nothing of the original Terrordrome goes in here.

    python tools/make_payload.py [folder with SDL3.dll, arcade_art, shaders, presets ...]

The folder defaults to the parent of _source_code (the development game folder); a folder in the
installed layout (those things under game\\) works too.
Format: "TDAP", uint32 count, then per file: uint16 path length, path (backslashes, relative),
uint32 size, the bytes.
"""
import os
import struct
import sys

here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))      # _source_code
src = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(here)
if not os.path.exists(os.path.join(src, 'arcade_art')) and os.path.exists(os.path.join(src, 'game', 'arcade_art')):
    data = os.path.join(src, 'game')
else:
    data = src

# Clean-room whitelist under arcade_art/: only our own original/open-source assets
# (OFL Creepster font and original Blender charred-skeleton renders).
# Never pack anything derived from the original Terrordrome (demo overrides, stage
# thumbnails, KGT digits, fighter/zombie gib cutouts, title video, or stand-in sounds)
# — all original game art and audio must come from the player's own Terrordrome_2_10_3.exe.
ARCADE_ART_ALLOW = (
    os.path.join('arcade_art', 'fonts'),
    os.path.join('arcade_art', 'sprites', 'charred_human'),
    os.path.join('arcade_art', 'sprites', 'charred_doll'),
    os.path.join('arcade_art', 'sprites', 'charred_creature'),
)

files = []      # (path inside the installed folder, file on disk)
files.append(('Terrordrome_Arcade.exe', os.path.join(here, 'build', 'Terrordrome_Arcade.exe')))
files.append(('SDL3.dll', os.path.join(src, 'SDL3.dll')))
for name in ('gamecontrollerdb.txt',):
    files.append(('game\\' + name, os.path.join(data, name)))
for name in ('gamecontrollerdb_LICENSE.txt', 'ReShadeFX_LICENSE.txt'):
    p = os.path.join(data, name)
    if not os.path.exists(p):
        p = os.path.join(data, 'licences', name)
    files.append(('game\\licences\\' + name, p))
for top in ARCADE_ART_ALLOW + ('shaders', 'presets'):
    top_dir = os.path.join(data, top)
    if not os.path.isdir(top_dir):
        continue
    for root, dirs, names in os.walk(top_dir):
        dirs.sort()
        for n in sorted(names):
            full = os.path.join(root, n)
            files.append(('game\\' + os.path.relpath(full, data), full))

out = os.path.join(here, 'build', 'payload.bin')
total = 0
with open(out, 'wb') as f:
    f.write(b'TDAP' + struct.pack('<I', len(files)))
    for rel, full in files:
        b = open(full, 'rb').read()
        r = rel.replace('/', '\\').encode('mbcs')
        f.write(struct.pack('<H', len(r)) + r + struct.pack('<I', len(b)) + b)
        total += len(b)
print('%s: %d files, %.1f MB' % (out, len(files), total / 1048576))
