"""Stand-in test of Third Person Camera Editor's preset files (plugins\\ThirdPersonCameraEditor\\Presets\\), next to run_all.py's cameramod scenario.

Usage: python scripts/test-preset-files.py <out folder>

Run 1 = the cameramod scenario (Survival's test/run_all.py, 20 s) while this script plays a player at the folder:
  ~6 s   drops "Shared test.ini" (UTF-8 without BOM, as a hand-made file would be) and a broken "Broken.ini";
         changes "My preset 3.ini" (Camera=1.1, 0, 0: the file wins)
  ~11 s  renames "My preset 3.ini" to "Low shoulder.ini" and deletes "My preset 2.ini"
  (9 s: the stand-in changes Close as the Mod Menu does; Close.ini must follow.)
Run 2 = the same folder started again (game closed meanwhile): "Shared test.ini" deleted and a line added to
  ThirdPersonCameraEditor.ini by hand ("Hand made"): the first must be removed from the list, the second must get a file.
Run 3 = the Mod Menu's buttons, pressed by the plugin itself ([Test] Buttons=, stand-in only): Close in use,
  "Cinematic" typed: save as a new preset (a copy of Close, file written, in use), save again (refused: the name
  was emptied), delete the preset in use (gone with its file; the one before it is in use).
Prints OK / FAIL per check.
"""
import os
import re
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SURVIVAL_TEST = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'ACO Survival Mod', 'test')
sys.path.insert(0, SURVIVAL_TEST)
import run_all  # noqa: E402

# ---- Knobs ----
DROP_AT, RENAME_AT = 6.0, 11.0
RUN2_SECONDS = 9
RUN3_SECONDS = 12
NEW_NAME = 'Cinematic'
RUN3_BUTTONS = 'SaveAsNewPreset 2, SaveAsNewPreset 4, DeletePreset 6'  # seconds after the plugin's first frame
SHARED = ('; made by hand\n[Preset]\nCamera=0.8, 0.2, 0.1, vanilla\nWalking=0.1, 0, 0, like running\nAiming=0, -0.5, 0\n')
BROKEN = '[Preset]\nCamera=far away\n'

failures = 0


def check(what, ok):
    global failures
    failures += 0 if ok else 1
    print(f'  {"OK  " if ok else "FAIL"} {what}')


def ini_text(d):
    return open(os.path.join(d, 'ThirdPersonCameraEditor.ini'), 'rb').read().decode('utf-16')


def section(text, name):
    m = re.search(r'^\[' + re.escape(name) + r'\]\r?\n(.*?)(?=^\[|\Z)', text, re.M | re.S)
    lines = (m.group(1) if m else '').splitlines()
    return [l.split('=', 1) for l in lines if '=' in l and not l.lstrip().startswith(';')]


def file_text(path):
    b = open(path, 'rb').read()
    return b[2:].decode('utf-16-le') if b[:2] == b'\xff\xfe' else b.decode('utf-8')


def main(out):
    d = os.path.join(out, 'cameramod')
    presets = os.path.join(d, 'ThirdPersonCameraEditor', 'Presets')
    t0 = time.time()
    th = threading.Thread(target=run_all.run, args=(out, 'cameramod'))
    th.start()
    time.sleep(DROP_AT - (time.time() - t0))
    with open(os.path.join(presets, 'Shared test.ini'), 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(SHARED)
    with open(os.path.join(presets, 'Broken.ini'), 'w', encoding='utf-8') as f:
        f.write(BROKEN)
    p3 = os.path.join(presets, 'My preset 3.ini')  # a changed file wins (and gives it numbers of its own)
    changed = file_text(p3).replace('Camera=1, 0, 0', 'Camera=1.1, 0, 0')
    with open(p3, 'w', encoding='utf-8', newline='') as f:
        f.write(changed)
    time.sleep(RENAME_AT - (time.time() - t0))
    os.rename(os.path.join(presets, 'My preset 3.ini'), os.path.join(presets, 'Low shoulder.ini'))
    os.remove(os.path.join(presets, 'My preset 2.ini'))
    th.join()

    print('run 1 (game running):')
    text = ini_text(d)
    names = [k for k, v in section(text, 'Presets')]
    check(f'list order {names}', names == ['Game camera', 'Vanilla', 'Close', 'My preset 1',
                                            'Low shoulder', 'Shared test'])
    files = sorted(os.listdir(presets))
    check(f'files {files}', files == sorted(['Game camera.ini', 'Vanilla.ini', 'Close.ini',
                                             'My preset 1.ini', 'Low shoulder.ini', 'Shared test.ini', 'Broken.ini']))
    close = file_text(os.path.join(presets, 'Close.ini'))
    check('Close.ini follows the Mod Menu change (Camera=0.5, 0, 0 ..., Walking=0.1, 0, 0)',
          'Camera=0.5, 0, 0, vanilla, hotkey' in close and 'Walking=0.1, 0, 0\r\n' in close)
    check('shared preset situation lines reached the ini',
          ['Shared test', '0.1, 0, 0, like running'] in section(text, 'Walking') and ['Shared test', '0, -0.5, 0'] in section(text, 'Aiming'))
    check('Broken.ini left as it is', file_text(os.path.join(presets, 'Broken.ini')).replace('\r\n', '\n') == BROKEN)
    log = open(os.path.join(d, 'ThirdPersonCameraEditor.log'), encoding='utf-8', errors='replace').read()
    with open(os.path.join(d, 'ThirdPersonCameraEditor-run1.log'), 'w', encoding='utf-8') as f:
        f.write(log)  # run 2 rewrites the log
    check('My preset 3 changed by its file, then renamed: Low shoulder=1.1, 0, 0', ['Low shoulder', '1.1, 0, 0'] in section(text, 'Presets'))
    for line in ("'Shared test' added from its file", "'My preset 3' changed from its file", "'My preset 3' renamed to 'Low shoulder'", "'My preset 2' removed",
                 'Broken.ini is not a preset file'):
        check(f'log: {line}', line in log)
    host = open(os.path.join(d, 'host.out'), encoding='utf-8', errors='replace').read()
    check('cameramod checks still pass (no FAIL in host.out)', 'FAIL' not in host and 'per situation' in host)
    n = log.count("field of view: the game's setting changed")
    check(f'field of view: one "setting changed" line (the slider move at 11 s), not one per frame ({n})', n == 1)

    # Run 2: the game was closed; the player deleted a file and added a line to the ini by hand.
    os.remove(os.path.join(presets, 'Shared test.ini'))
    text = ini_text(d)
    at = text.index('Shared test=', text.index('[Presets]'))
    raw = text[:at] + 'Hand made=1.2, 0, 0\r\n' + text[at:]
    raw += '\r\n[Test]\r\nGameFovStart=1.45\r\n'  # the game's own field of view already the same as ours
    with open(os.path.join(d, 'ThirdPersonCameraEditor.ini'), 'wb') as f:
        f.write(b'\xff\xfe' + raw.encode('utf-16-le'))
    args = [run_all.HOST, d, str(RUN2_SECONDS), os.path.join(d, 'shot2.bmp'), 'cameramod']  # (its field of view check)
    with open(os.path.join(d, 'host2.out'), 'w', encoding='utf-8', errors='replace') as f:
        subprocess.run(args, stdout=f, stderr=subprocess.STDOUT, timeout=RUN2_SECONDS + 60)
    print('run 2 (next game start):')
    names = [k for k, v in section(ini_text(d), 'Presets')]
    check(f'list order {names}', names == ['Game camera', 'Vanilla', 'Close', 'My preset 1',
                                            'Low shoulder', 'Hand made'])
    check('Hand made.ini written', os.path.exists(os.path.join(presets, 'Hand made.ini')))
    log = open(os.path.join(d, 'ThirdPersonCameraEditor.log'), encoding='utf-8', errors='replace').read()
    n = log.count("field of view: the game's setting changed")
    host = open(os.path.join(d, 'host2.out'), encoding='utf-8', errors='replace').read()
    check(f'field of view with the game already at 145 %: at most one "setting changed" line ({n}), checks pass',
          n <= 1 and "over the game's 1.45) -> OK" in host)  # (its other camera checks are run 1's)

    # Run 3: the Mod Menu's buttons ([Test] Buttons= presses them on the render thread, as the menu would), with
    # Close in use and "Cinematic" typed as the new name: save, save again (name emptied: refused), delete.
    text = ini_text(d)
    text = re.sub(r'^NewPresetName=.*$', 'NewPresetName=' + NEW_NAME, text, count=1, flags=re.M)
    text = re.sub(r'^Preset=.*$', 'Preset=3', text, count=1, flags=re.M)
    text = text.replace('[Test]\r\nGameFovStart=1.45\r\n', '[Test]\r\nButtons=' + RUN3_BUTTONS + '\r\n')
    if 'Buttons=' not in text:
        text += '\r\n[Test]\r\nButtons=' + RUN3_BUTTONS + '\r\n'
    with open(os.path.join(d, 'ThirdPersonCameraEditor.ini'), 'wb') as f:
        f.write(b'\xff\xfe' + text.encode('utf-16-le'))
    args = [run_all.HOST, d, str(RUN3_SECONDS), os.path.join(d, 'shot3.bmp')]
    new_file = os.path.join(presets, NEW_NAME + '.ini')
    snapshot = []

    def watch():
        end = time.time() + RUN3_SECONDS + 5
        while time.time() < end and not snapshot:
            if os.path.exists(new_file):
                time.sleep(0.05)
                snapshot.append(file_text(new_file))
            time.sleep(0.05)
    w = threading.Thread(target=watch)
    w.start()
    with open(os.path.join(d, 'host3.out'), 'w', encoding='utf-8', errors='replace') as f:
        subprocess.run(args, stdout=f, stderr=subprocess.STDOUT, timeout=RUN3_SECONDS + 60)
    w.join()
    print('run 3 (Mod Menu buttons):')
    log = open(os.path.join(d, 'ThirdPersonCameraEditor.log'), encoding='utf-8', errors='replace').read()
    check('save: "Saved as" message', f'SaveAsNewPreset: Saved as "{NEW_NAME}"' in log)
    check(f'{NEW_NAME}.ini was a copy of Close (Camera=0.5, 0, 0, vanilla, hotkey; Walking=0.1, 0, 0)',
          bool(snapshot) and 'Camera=0.5, 0, 0, vanilla, hotkey' in snapshot[0] and 'Walking=0.1, 0, 0\r\n' in snapshot[0])
    check('second save refused: name emptied', 'SaveAsNewPreset: Type a name' in log)
    check('delete: message names the next preset', f'DeletePreset: Deleted "{NEW_NAME}". Now in use: "Hand made"' in log)
    text = ini_text(d)
    names = [k for k, v in section(text, 'Presets')]
    check(f'{NEW_NAME} gone from the list, its file and [Walking]',
          NEW_NAME not in names and not os.path.exists(new_file) and NEW_NAME not in [k for k, v in section(text, 'Walking')])
    general = dict((k, v) for k, v in section(text, 'General'))
    check(f'Preset={general.get("Preset")} (Hand made = 6), NewPresetName empty',
          general.get('Preset') == '6' and general.get('NewPresetName', 'x') == '')
    print('ALL OK' if not failures else f'{failures} FAILED')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
