#!/usr/bin/env python3
"""Opt-in real Wayland integration. Opens only its own nested session and demo apps."""
import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--terminal', nargs=2, metavar=('DESKTOP_FILE', 'APP_ID'), default=['foot.desktop', 'foot'])
parser.add_argument('--qt-app', nargs=2, metavar=('DESKTOP_FILE', 'APP_ID'), default=['org.kde.kwrite.desktop', 'org.kde.kwrite'])
parser.add_argument('--gtk-app', nargs=2, metavar=('DESKTOP_FILE', 'APP_ID'), default=['org.gnome.TextEditor.desktop', 'org.gnome.TextEditor'])
options = parser.parse_args()
data_dirs = [Path(os.environ.get('XDG_DATA_HOME', str(Path.home() / '.local/share')))]
data_dirs += [Path(p) for p in os.environ.get('XDG_DATA_DIRS', '/usr/local/share:/usr/share').split(':')]
for desktop, app_id in (options.terminal, options.qt_app, options.gtk_app):
    if not any((p / 'applications' / desktop).is_file() for p in data_dirs):
        parser.error(f'Missing application: {desktop}; choose installed apps with --terminal, --qt-app and --gtk-app')
OUT = ROOT / 'build' / ('nested-test-' + time.strftime('%Y%m%d-%H%M%S'))
OUT.mkdir(parents=True)
env = os.environ.copy()
env['FIELD_SIGNAL_DATA_ROOT'] = str(OUT / 'data-root')
config = OUT / 'data-root/config/FieldSignal/Prototype.conf'
config.parent.mkdir(parents=True)
config.write_text('[General]\nfavorites=desktop:' + options.terminal[0] + ', files, notes, apps, system, settings\n')
latest = ROOT / 'build/session-latest.path'
previous = latest.read_text() if latest.exists() else ''

def run(args, check=True):
    result = subprocess.run([str(a) for a in args], env=env, capture_output=True, text=True, timeout=4)
    if check and result.returncode:
        raise AssertionError(f'{args}: {result.returncode}: {result.stderr} {result.stdout}')
    return result

def eventually(callback, timeout=12):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise AssertionError(f'Session exited ({process.returncode}):\n{(OUT / "launcher.log").read_text()}')
        value = callback()
        if value:
            return value
        time.sleep(.1)
    raise AssertionError('Timed out waiting for session state')

def ctl(command, argument=None, check=True):
    args = [ROOT / 'build/field-signal-ctl', command]
    if argument is not None: args.append(argument)
    result = run(args, check=check)
    return json.loads(result.stdout) if result.stdout else {}

def status():
    return ctl('status', check=False).get('state', {})

with (OUT / 'launcher.log').open('w') as log:
    process = subprocess.Popen([str(ROOT/'scripts/session'), '--size', '1440'], env=env,
                               stdout=log, stderr=log, start_new_session=True)
    session = None
    try:
        eventually(lambda: latest.exists() and latest.read_text() != previous)
        session = Path(latest.read_text().strip())
        eventually(lambda: (session / 'niri.socket').exists() and (session / 'runtime.path').exists())
        env['NIRI_SOCKET'] = (session / 'niri.socket').read_text().strip()
        env['FIELD_SIGNAL_CONTROL'] = (session / 'runtime.path').read_text().strip() + '/control.sock'
        eventually(lambda: (s := status()) and s.get('compositor') == 'connected' and not s.get('appsLoading', True), 20)
        def panel_layer():
            layers = json.loads(run(['niri', 'msg', '-j', 'layers']).stdout)
            return next((layer for layer in layers if layer.get('namespace') == 'field-signal-panel'), None)
        panel = eventually(panel_layer)
        assert panel['layer'] == 'Overlay', panel
        assert panel['keyboard_interactivity'] == 'None', panel
        eventually(lambda: status().get('panelActive'))
        # Exercise the actual shell launcher, not a separate demo spawning path.
        assert ctl('favorite', '1')['ok']
        assert ctl('launch', 'desktop:' + options.qt_app[0])['ok']
        assert ctl('launch', 'desktop:' + options.gtk_app[0])['ok']
        state = eventually(lambda: (s if len(s.get('windows', [])) == 3 else None) if (s := status()) else None, 20)
        assert state['compositor'] == 'connected'
        ids = {w['appId']: w['id'] for w in state['windows']}
        assert {options.terminal[1], options.qt_app[1], options.gtk_app[1]} <= ids.keys(), ids
        assert all(w['appId'] != 'org.fieldsignal.Shell' for w in state['windows'])
        native_windows = json.loads(run(['niri','msg','-j','windows']).stdout)
        app_pids = {w['pid'] for w in native_windows if w['app_id'] in ids}
        if env.get('HYPRLAND_INSTANCE_SIGNATURE'):
            host_windows = json.loads(run(['hyprctl','clients','-j']).stdout)
            assert not any(w['pid'] in app_pids for w in host_windows), 'App escaped to host display'

        capture_env = env.copy()
        capture_env['XDG_RUNTIME_DIR'] = (session / 'runtime.path').read_text().strip()
        capture_env['WAYLAND_DISPLAY'] = (session / 'wayland.display').read_text().strip()
        sentinel = 'Field Signal clipboard must survive previews'
        subprocess.run(['wl-copy', sentinel], env=capture_env, check=True, timeout=4)
        print('Three real applications discovered:', list(ids), flush=True)
        capture_latencies = []
        for app_id, task_id in ids.items():
            assert ctl('focus', task_id)['ok']
            eventually(lambda: status().get('focusedTask') == task_id)
            assert panel_layer(), "Persistent panel disappeared over an application"
            native = json.loads(run(['niri', 'msg', '-j', 'focused-window']).stdout)
            assert native['app_id'] == app_id
            time.sleep(.45)  # Complete the compositor's focus animation before capture.
            capture_started = time.monotonic()
            ctl('tasks')
            eventually(lambda: any(t['id'] == task_id and t.get('preview') for t in status().get('tasks', [])))
            eventually(lambda: not status().get('focusedTask'))
            capture_latencies.append(round((time.monotonic() - capture_started) * 1000, 1))
        clipboard = subprocess.run(['wl-paste','--no-newline'], env=capture_env, capture_output=True, text=True, check=True, timeout=4)
        assert clipboard.stdout == sentinel, 'Preview capture changed clipboard'
        print('Exact focus confirmed by compositor for all three windows', flush=True)
        ctl('tasks')
        eventually(lambda: (n := json.loads(run(['niri','msg','-j','focused-window']).stdout)) and n['app_id'] == 'org.fieldsignal.Shell')
        # Host compositor resizing is animated. Wait for the final physical mode.
        def square_output():
            outputs = json.loads(run(['niri','msg','-j','outputs']).stdout)
            output = outputs['winit']
            mode = output['modes'][output['current_mode']]
            return outputs if mode['width'] == 1440 and mode['height'] == 1440 else None
        try:
            outputs = eventually(square_output, 8)
        except AssertionError:
            print('Actual output:', run(['niri','msg','-j','outputs']).stdout, flush=True)
            print('Host resize:', (session/'host-window.log').read_text(), flush=True)
            raise
        time.sleep(.4)
        run(['niri', 'msg', 'action', 'screenshot-screen', '--path', str(OUT/'overview.png'), '--show-pointer', 'false'])
        eventually(lambda: (OUT/'overview.png').exists())
        (OUT/'outputs.json').write_text(json.dumps(outputs, indent=2))
        winit = outputs['winit']
        assert winit['modes'][winit['current_mode']]['width'] == 1440, winit
        assert winit['modes'][winit['current_mode']]['height'] == 1440, winit
        assert winit['logical']['width'] == 720 and winit['logical']['height'] == 720, winit

        # Check the real panel above a native client, including restart and
        # fullscreen. IPC fields follow the niri 26.04 WindowLayout/LayerSurface.
        terminal = ids[options.terminal[1]]
        assert ctl('focus', terminal)['ok']
        eventually(lambda: status().get('focusedTask') == terminal)
        native_id = next(w['id'] for w in native_windows if w['app_id'] == options.terminal[1])
        def terminal_window():
            windows = json.loads(run(['niri', 'msg', '-j', 'windows']).stdout)
            return next(w for w in windows if w['id'] == native_id)
        eventually(lambda: terminal_window()['layout']['tile_size'][1] <= winit['logical']['height'] - 44)
        old_panel_pid = int((session / 'panel.pid').read_text())
        os.kill(old_panel_pid, signal.SIGKILL)
        eventually(lambda: not status().get('panelActive'))
        def restarted_panel():
            path = session / 'panel.pid'
            try:
                pid = int(path.read_text())
            except (FileNotFoundError, ValueError):
                return False
            return pid != old_panel_pid and status().get('panelActive') and panel_layer()
        eventually(restarted_panel)
        assert status()['focusedTask'] == terminal, 'Panel restart stole keyboard focus'
        time.sleep(.45)  # Let the exclusive-zone resize finish before capture.
        run(['niri', 'msg', 'action', 'screenshot-screen', '--path', str(OUT/'panel-terminal.png'), '--show-pointer', 'false'])
        eventually(lambda: (OUT/'panel-terminal.png').exists())
        run(['niri', 'msg', 'action', 'fullscreen-window', '--id', native_id])
        try:
            eventually(lambda: terminal_window()['layout']['tile_size'][1] >= winit['logical']['height'])
            assert panel_layer()['layer'] == 'Overlay'
            assert status()['focusedTask'] == terminal
            time.sleep(.45)  # IPC layout changes precede the rendered animation.
            run(['niri', 'msg', 'action', 'screenshot-screen', '--path', str(OUT/'panel-fullscreen.png'), '--show-pointer', 'false'])
            eventually(lambda: (OUT/'panel-fullscreen.png').exists())
        finally:
            run(['niri', 'msg', 'action', 'fullscreen-window', '--id', native_id])
        for action in ('home', 'tasks', 'settings', 'notifications'):
            ctl('focus', terminal)
            eventually(lambda: status().get('focusedTask') == terminal)
            assert ctl('panel', action)['ok']
            expected_page = 'settings' if action == 'notifications' else action
            eventually(lambda: status().get('page') == expected_page and not status().get('focusedTask'))

        ctl('close', ids[options.qt_app[1]])
        eventually(lambda: ids[options.qt_app[1]] not in [w['id'] for w in status().get('windows', [])])
        assert len(status()['windows']) == 2
        assert not ctl('close', ids[options.qt_app[1]], check=False)['ok']
        remaining = [t['id'] for t in status()['tasks'] if t['id'].startswith('window:')]
        ctl('focus', remaining[0])
        eventually(lambda: status().get('focusedTask') == remaining[0])
        ctl('next')
        eventually(lambda: status().get('focusedTask') == remaining[1])
        ctl('favorites')
        eventually(lambda: status().get('page') == 'favorites' and not status().get('focusedTask'))
        ctl('favorite', '6')
        assert status()['favoriteSlot'] == 5 and status()['page'] == 'favorites'
        ctl('home')
        eventually(lambda: (s := status()).get('page') == 'home' and not s.get('focusedTask'))
        (OUT/'state.json').write_text(json.dumps(status(), ensure_ascii=False, indent=2))
        shell_log = (session/'shell.log').read_text()
        assert 'qrc:/' not in shell_log and 'ShaderEffect:' not in shell_log, shell_log
        panel_log = (session/'panel.log').read_text()
        assert 'CRITICAL' not in panel_log and 'WARNING' not in panel_log, panel_log
        (OUT/'panel-result.json').write_text(json.dumps({'ok': True, 'checks': [
            'overlay with no keyboard focus', 'maximized app leaves panel space',
            'panel restarts after crash', 'fallback header state while disconnected',
            'restart preserves application focus', 'fullscreen layer and capture',
            'panel navigation commands from native application'
        ]}, indent=2))
        (OUT/'result.json').write_text(json.dumps({'ok':True, 'session':str(session), 'capture_return_ms':capture_latencies, 'checks':['three applications launched through shell','no application windows on host','three in-memory last-view previews','clipboard preserved','own shell excluded','global favorite slot editing','focus all exact IDs','return to shell','1440 square / logical 720','real close event','stale close rejected','cycle external tasks','return home']},indent=2))
        print('Nested integration passed:', OUT, flush=True)
    finally:
        if session and 'NIRI_SOCKET' in env:
            try: run(['niri','msg','action','quit','--skip-confirmation'], check=False)
            except subprocess.TimeoutExpired: pass
        try: process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGTERM)
            process.wait(timeout=5)

        if session and latest.exists() and latest.read_text().strip() == str(session):
            if previous:
                latest.write_text(previous)
            else:
                latest.unlink()
