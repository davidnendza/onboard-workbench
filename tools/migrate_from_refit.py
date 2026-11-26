# migrate_from_refit.py [--apply] : one-time move from the old "refit" SWML mod + "ship_workbench_block" part mod to
# "onboard_workbench". Backs everything up to C:/code/Stormworks/save_backups/rename_<time>/ first.
#  - saves/*/scene.xml: data mod path ship_workbench_block -> onboard_workbench, part id refit_ship_workbench ->
#    onboard_workbench (vehicles saved in the world keep their block)
#  - data/vehicles/**.xml (incl. the editor's tmp/autosave): part id
#  - SWML: the old mod's storage (data/origins.txt) to the new mod folder; swml.ini [mods] refit=... -> onboard_workbench;
#    the old mod folder and the old Stormworks data mod folder move to the backup
# The game must be closed.
import os, re, shutil, sys, time, subprocess

apply = '--apply' in sys.argv
if subprocess.run(['tasklist', '/FI', 'IMAGENAME eq stormworks64.exe'], capture_output=True, text=True).stdout.count('stormworks64'):
    sys.exit('close Stormworks first')
sw = os.path.join(os.environ['APPDATA'], 'Stormworks')
swml = os.path.join(os.environ['LOCALAPPDATA'], 'swml')
bk = os.path.join(r'C:\code\Stormworks\save_backups', 'rename_' + time.strftime('%Y%m%d_%H%M%S'))
REPL = [(b'data/mods/ship_workbench_block', b'data/mods/onboard_workbench'), (b'refit_ship_workbench', b'onboard_workbench')]

def backup(path):
    dst = os.path.join(bk, os.path.relpath(path, os.path.dirname(sw) if path.startswith(sw) else os.path.dirname(swml)))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    (shutil.copytree if os.path.isdir(path) else shutil.copy2)(path, dst)

targets = []
for base in (os.path.join(sw, 'saves'), os.path.join(sw, 'data', 'vehicles')):
    for dp, _, fs in os.walk(base):
        for f in fs:
            if f.endswith('.xml'):
                p = os.path.join(dp, f); b = open(p, 'rb').read()
                n = sum(b.count(a) for a, _ in REPL)
                if n: targets.append((p, n))
for p, n in targets: print('%-90s %d replacements' % (os.path.relpath(p, sw), n))
old_mod = os.path.join(swml, 'mods', 'refit'); new_mod = os.path.join(swml, 'mods', 'onboard_workbench')
old_data = os.path.join(sw, 'data', 'mods', 'ship_workbench_block')
print('SWML old mod folder:', os.path.isdir(old_mod), ' new:', os.path.isdir(new_mod), ' old data mod:', os.path.isdir(old_data))
if not apply:
    sys.exit('dry run: add --apply')

for p, _ in targets:
    backup(p)
    b = open(p, 'rb').read()
    for a, r in REPL: b = b.replace(a, r)
    open(p, 'wb').write(b)
os.makedirs(os.path.join(new_mod, 'data'), exist_ok=True)
og = os.path.join(old_mod, 'data', 'origins.txt')
if os.path.isfile(og) and not os.path.isfile(os.path.join(new_mod, 'data', 'origins.txt')):
    shutil.copy2(og, os.path.join(new_mod, 'data', 'origins.txt'))
ini = os.path.join(swml, 'swml.ini')
backup(ini)
s = open(ini, encoding='utf-8', newline='').read()  # keep its CRLF line endings
nl = '\r\n' if '\r\n' in s else '\n'
s = re.sub(r'^refit=[^\r\n]*\r?\n', '', s, flags=re.M)
if not re.search(r'^onboard_workbench=', s, re.M):
    assert '[mods]' + nl in s, 'no [mods] section in swml.ini'
    s = s.replace('[mods]' + nl, '[mods]' + nl + 'onboard_workbench=1' + nl, 1)
open(ini, 'w', encoding='utf-8', newline='').write(s)
for d in (old_mod, old_data):
    if os.path.isdir(d):
        backup(d); shutil.rmtree(d)
print('done; backup in', bk)
