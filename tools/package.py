# package.py [--install] : build the release zip dist/onboard_workbench-<version>.zip from build/ and game/, and with
# --install also copy it into the local SWML mods folder (and the game data into Stormworks' data/mods, as the SWML
# launcher would on Play). The shipped game/mod.xml desc gets an "[built YYYY-MM-DD HH:MM]" stamp so the game's
# Mods menu shows which build is installed (David's request, 2026-11-20). Run after build.bat.
import os, re, shutil, sys, time, zipfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
mod_ini = open(os.path.join(root, 'mod.ini'), encoding='utf-8').read()
ver = re.search(r'^version=(.+)$', mod_ini, re.M).group(1).strip()
mid = re.search(r'^id=(.+)$', mod_ini, re.M).group(1).strip()
dll = re.search(r'^dll=(.+)$', mod_ini, re.M).group(1).strip()
stamp = time.strftime('%Y-%m-%d %H:%M')

game_xml = open(os.path.join(root, 'game', 'mod.xml'), encoding='utf-8-sig').read()
game_xml = re.sub(r'desc="([^"]*)"', lambda m: 'desc="%s [v%s built %s]"' % (re.sub(r' \[[^\]]*\]$', '', m.group(1)), ver, stamp),
                  game_xml, count=1)

files = {'mod.ini': os.path.join(root, 'mod.ini'), dll: os.path.join(root, 'build', dll),
         'settings.default.ini': os.path.join(root, 'settings.default.ini'),
         'settings.schema.json': os.path.join(root, 'settings.schema.json'), 'README.md': os.path.join(root, 'README.md'), 'LICENSE': os.path.join(root, 'LICENSE')}
for dp, _, fs in os.walk(os.path.join(root, 'game')):
    for f in fs:
        full = os.path.join(dp, f)
        files[os.path.relpath(full, root).replace(os.sep, '/')] = full
for k, v in files.items():
    assert os.path.isfile(v), 'missing ' + v

os.makedirs(os.path.join(root, 'dist'), exist_ok=True)
zpath = os.path.join(root, 'dist', '%s-%s.zip' % (mid, ver))
with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED) as z:
    for arc, full in sorted(files.items()):
        if arc == 'game/mod.xml': z.writestr(arc, game_xml)
        else: z.write(full, arc)
print('wrote', zpath, '(%d files)' % len(files))

if '--install' in sys.argv:
    swml = os.path.join(os.environ['LOCALAPPDATA'], 'swml', 'mods', mid)
    os.makedirs(swml, exist_ok=True)
    for arc, full in files.items():
        dst = os.path.join(swml, arc.replace('/', os.sep)); os.makedirs(os.path.dirname(dst), exist_ok=True)
        if arc == 'game/mod.xml': open(dst, 'w', encoding='utf-8', newline='').write(game_xml)
        else: shutil.copy2(full, dst)
    sw = os.path.join(os.environ['APPDATA'], 'Stormworks', 'data', 'mods', mid)
    if os.path.isdir(sw): shutil.rmtree(sw)
    shutil.copytree(os.path.join(swml, 'game'), sw)
    print('installed to', swml, 'and', sw)
