# repair_tiles.py <save name> [--apply] : undo tile-state damage from refit consoles (2026-11-21 bug).
# Each saves/<save>/tiles/tile_X_Z.bin starts with u16 len + the tile xml path. A file is "clean" if it is byte-equal
# to a file for the same tile xml in any save last written before the refit mod's own workbench (2026-11-14).
# Any other file is suspect: with --apply the whole tiles folder is first copied to
# C:/code/Stormworks/save_backups/<save>_<time>/tiles, then each suspect file is removed so the game rebuilds that tile
# from its defaults on load (doors, fires and other per-tile state there reset). Files of tiles that no clean save
# has are listed but left alone. The game must not have the save loaded.
import os, sys, struct, shutil, time, collections, datetime

saves_dir = os.path.join(os.environ['APPDATA'], 'Stormworks', 'saves')
save = sys.argv[1]; apply = '--apply' in sys.argv
cutoff = datetime.datetime(2026, 11, 14).timestamp()

def tile_name(b):
    try:
        n = struct.unpack_from('<H', b, 0)[0]
        return b[2:2 + n].decode('ascii')
    except Exception:
        return None

clean = collections.defaultdict(set)
for s in os.listdir(saves_dir):
    sd = os.path.join(saves_dir, s); sc = os.path.join(sd, 'scene.xml'); td = os.path.join(sd, 'tiles')
    if s == save or not os.path.isdir(td) or not os.path.isfile(sc) or os.path.getmtime(sc) >= cutoff: continue
    for f in os.listdir(td):
        b = open(os.path.join(td, f), 'rb').read(); nm = tile_name(b)
        if nm: clean[nm].add(b)

td = os.path.join(saves_dir, save, 'tiles')
suspect, unknown, ok = [], [], 0
for f in sorted(os.listdir(td)):
    p = os.path.join(td, f)
    if not os.path.isfile(p): continue
    b = open(p, 'rb').read(); nm = tile_name(b)
    if nm in clean and b in clean[nm]: ok += 1
    elif nm in clean: suspect.append((f, nm, len(b), sorted(len(c) for c in clean[nm])))
    else: unknown.append((f, nm, len(b)))
print('%s: %d clean, %d suspect, %d without a clean reference' % (save, ok, len(suspect), len(unknown)))
for f, nm, n, sizes in suspect: print('  suspect  %-24s %-40s %5d bytes (clean sizes %s)' % (f, nm, n, sizes))
for f, nm, n in unknown: print('  no ref   %-24s %-40s %5d bytes' % (f, nm, n))
if apply and suspect:
    dst = os.path.join(r'C:\code\Stormworks\save_backups', '%s_%s' % (save, time.strftime('%Y%m%d_%H%M%S')))
    shutil.copytree(td, os.path.join(dst, 'tiles'))
    for f, *_ in suspect: os.remove(os.path.join(td, f))
    print('backed up to', dst, '; removed', len(suspect), 'files')
elif suspect:
    print('dry run: add --apply to back up and remove the suspect files')
