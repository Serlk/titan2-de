#!/usr/bin/python3
"""Isolated fake tools. Never calls a real system executable or service."""
import json
import pathlib
import sys

base = pathlib.Path(__file__).resolve().parent
name = pathlib.Path(sys.argv[0]).name
args = sys.argv[1:]
request = {'tool': name, 'args': args, 'input': sys.stdin.read()}
with (base / 'requests.jsonl').open('a') as log:
    log.write(json.dumps(request) + '\n')

if name == 'nmcli':
    if 'general' in args:
        print('connected:full:enabled:enabled:enabled:enabled')
    elif 'status' in args:
        print('wlan0:wifi:connected:Lab\\:deck\nwwan0:gsm:connected:SIM 1\nwwan1:gsm:disconnected:--')
    elif 'list' in args:
        print('*:Lab\\:deck:AA\\:BB\\:CC\\:DD\\:EE\\:01:82:WPA2:wlan0')
        print(':Back\\\\slash:AA\\:BB\\:CC\\:DD\\:EE\\:02:35:WPA3:wlan0')
    elif 'show' in args:
        print('SIM 1:11111111-1111-4111-8111-111111111111:gsm:wwan0:yes')
        print('SIM 2:22222222-2222-4222-8222-222222222222:gsm:--:no')
        print('Lab\\:deck:33333333-3333-4333-8333-333333333333:802-11-wireless:wlan0:yes')
        print('WireGuard:44444444-4444-4444-8444-444444444444:wireguard:--:no')
    elif 'up' in args and (base / 'fail-up').exists():
        print('Authorization failed', file=sys.stderr)
        sys.exit(4)
    else:
        print('ok')
elif name == 'niri':
    if 'output' in args and (base / 'fail-output').exists():
        print('Output change failed', file=sys.stderr)
        sys.exit(1)
    elif 'outputs' in args:
        print(json.dumps({'winit': {'model': 'Test display', 'logical': {'width': 720, 'height': 720, 'scale': 2, 'transform': 'Normal'}, 'current_mode': 0, 'modes': [{'width': 1440, 'height': 1440, 'refresh_rate': 60000}]}}))
    else:
        print('ok')
elif name == 'pactl':
    if 'get-default-sink' in args or 'get-default-source' in args:
        print('test-device')
    elif 'sink-inputs' in args:
        print('[]')
    else:
        print(json.dumps([{'index': 7, 'name': 'test-device', 'description': 'Test audio', 'mute': False, 'volume': {'left': {'value': 32768}, 'right': {'value': 65536}}, 'ports': [{'name': 'speaker', 'description': 'Speakers'}], 'active_port': 'speaker'}]))
else:
    print('Unexpected fixture tool', file=sys.stderr)
    sys.exit(1)
