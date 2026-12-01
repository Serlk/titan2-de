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
        print('*:Lab\\:deck:AA\\:BB\\:CC\\:DD\\:EE\\:01:82:WPA2:wlan0:5180 MHz:36:540 Mbit/s')
        print(':Back\\\\slash:AA\\:BB\\:CC\\:DD\\:EE\\:02:35:WPA3:wlan0:2437 MHz:6:130 Mbit/s')
        print(':Campus:AA\\:BB\\:CC\\:DD\\:EE\\:03:60:WPA2 802.1X:wlan0:5500 MHz:100:270 Mbit/s')
    elif '--get-values' in args:
        key = args[args.index('--get-values') + 1]
        uuid = args[-1]
        if key == '802-11-wireless.ssid' and uuid.startswith('3333'):
            print('Lab:deck')
        elif key == '802-11-wireless-security.psk' and '--show-secrets' in args:
            print('deck-password')
        else:
            print('')
    elif args[:2] == ['networking', 'connectivity']:
        print('full')
    elif args == ['networking']:
        print('enabled')
    elif 'show' in args and 'uuid' in args:
        uuid = args[-1]
        if uuid.startswith('3333'):
            print('connection.id:Lab\\:deck\nconnection.uuid:' + uuid + '\nconnection.type:802-11-wireless'
                  '\nconnection.autoconnect:yes\nconnection.autoconnect-priority:0\nconnection.metered:unknown'
                  '\nconnection.permissions:\nconnection.secondaries:\nconnection.dns-over-tls:-1 (default)'
                  '\n802-11-wireless.ssid:Lab\\:deck\n802-11-wireless.cloned-mac-address:--\n802-11-wireless.band:--'
                  '\n802-11-wireless.hidden:no\n802-11-wireless-security.key-mgmt:wpa-psk'
                  '\nipv4.method:auto\nipv4.addresses:\nipv4.gateway:--\nipv4.dns:\nipv4.never-default:no'
                  '\nipv6.method:auto\nipv6.ip6-privacy:-1 (unknown)'
                  '\nGENERAL.STATE:activated\nGENERAL.DEVICES:wlan0'
                  '\nIP4.ADDRESS[1]:192.168.1.20/24\nIP4.GATEWAY:192.168.1.1\nIP4.DNS[1]:192.168.1.1\nIP4.DNS[2]:9.9.9.9'
                  '\nIP6.ADDRESS[1]:fe80\\:\\:1/64')
        elif uuid.startswith('4444'):
            print('connection.id:WireGuard\nconnection.uuid:' + uuid + '\nconnection.type:wireguard\nconnection.autoconnect:no'
                  '\nipv4.method:manual\nipv4.addresses:10.8.0.2/32\nipv4.never-default:no\nGENERAL.DEVICES:')
        else:
            print('no such connection', file=sys.stderr)
            sys.exit(10)
    elif args[-2:-1] == ['show'] or args[-3:-1] == ['device', 'show']:
        print('GENERAL.DEVICE:wlan0\nGENERAL.TYPE:wifi\nGENERAL.HWADDR:AA\\:BB\\:CC\\:00\\:11\\:22\nGENERAL.MTU:1500')
    elif 'add' in args and 'connection' in args:
        print("Connection 'Campus' (55555555-5555-4555-8555-555555555555) successfully added.")
    elif 'import' in args:
        print("Connection 'wg-office' (66666666-6666-4666-8666-666666666666) successfully added.")
    elif 'show' in args:
        print('SIM 1:11111111-1111-4111-8111-111111111111:gsm:wwan0:yes')
        print('SIM 2:22222222-2222-4222-8222-222222222222:gsm:--:no')
        print('Lab\\:deck:33333333-3333-4333-8333-333333333333:802-11-wireless:wlan0:yes')
        print('WireGuard:44444444-4444-4444-8444-444444444444:wireguard:--:no')
    elif 'up' in args and (base / 'slow-up').exists() and not (base / 'fail-secrets').exists():
        import time
        time.sleep(1.5)
        print('ok')
    elif 'up' in args and (base / 'fail-secrets').exists():
        print('Error: Connection activation failed: Secrets were required, but not provided.', file=sys.stderr)
        sys.exit(4)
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
        print(json.dumps([{'index': 31, 'sink': 7, 'mute': False, 'properties': {'application.name': 'mpv'}}]))
    else:
        print(json.dumps([{'index': 7, 'name': 'test-device', 'description': 'Test audio', 'mute': False, 'volume': {'left': {'value': 32768}, 'right': {'value': 65536}}, 'ports': [{'name': 'speaker', 'description': 'Speakers'}], 'active_port': 'speaker'}]))
else:
    print('Unexpected fixture tool', file=sys.stderr)
    sys.exit(1)
