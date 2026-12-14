#!/usr/bin/env python3
"""Private session/system bus fixture; fake privileged daemon, real user bridge."""
import argparse
import json
import os
import signal
from pathlib import Path
import subprocess
import tempfile
import time


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--manager', required=True)
    parser.add_argument('--bridge', required=True)
    args = parser.parse_args()
    assert os.environ.get('DBUS_SESSION_BUS_ADDRESS')
    env = os.environ.copy(); env['DBUS_SYSTEM_BUS_ADDRESS'] = env['DBUS_SESSION_BUS_ADDRESS']
    with tempfile.TemporaryDirectory(prefix='grimhook-bridge-') as name:
        base = Path(name)
        (base/'profiles.json').write_text('[]')
        (base/'settings.json').write_text('{"useTun":false}')
        (base/'fake-auth').write_text('#!/usr/bin/python3\nimport sys,time\nif \"org.cachyvpn.manage\" in sys.argv: time.sleep(.4)\n')
        (base/'fake-core').write_text('#!/usr/bin/python3\nimport sys,time\nif "check" in sys.argv or "-test" in sys.argv: sys.exit(0)\ntime.sleep(120)\n')
        for f in ['fake-auth','fake-core']: (base/f).chmod(0o700)
        root = subprocess.Popen([args.manager, '--serve', str(base)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        bridge = subprocess.Popen([args.bridge], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        def rpc(method, *values):
            data = subprocess.run(['qdbus6','--session','org.grimhook.VpnClient1','/org/grimhook/VpnClient1',
                'org.grimhook.VpnClient1.'+method,*values], env=env, capture_output=True, timeout=3)
            if data.returncode: return None
            return json.loads(data.stdout)
        def snapshot(): return rpc('SnapshotJson') or {}
        def wait(predicate, limit=6):
            end = time.monotonic()+limit
            while time.monotonic()<end:
                current = snapshot()
                if predicate(current): return current
                time.sleep(.05)
            raise AssertionError('Bridge state deadline')
        sequence = 0
        def dispatch(command, values, success=True):
            nonlocal sequence
            sequence += 1; key = 'fixture_'+str(sequence)
            response = rpc('Dispatch',key,command,json.dumps(values))
            assert response and response['accepted'], command
            data = wait(lambda s:any(r['id']==key for r in s.get('completed',[])))
            result = next(r for r in data['completed'] if r['id']==key)
            assert result['success'] is success, command
            return data
        try:
            wait(lambda s:s.get('available'))
            assert not rpc('Dispatch','invalid','RunShell','["anything"]')['accepted']
            assert not rpc('Dispatch','bad_bool','SetTunMode','["false"]')['accepted']
            dispatch('ImportSubscription',['http://invalid.example.test'],False) # Rejected before any network request.
            dispatch('ImportUrl',['trojan://synthetic-password@vpn.example.test:443?security=tls#Fixture'])
            current = wait(lambda s:len(s.get('profiles',[]))==1)
            node = current['profiles'][0]['id']
            policy = [{'address':'Example.TEST','comment':'Fixture','enabled':True}]
            dispatch('SetRoutingPolicy',['selected',policy])
            wait(lambda s:s.get('routingMode')=='selected' and s['routingRules'][0]['address']=='example.test')
            dispatch('SetTunMode',[False])
            start = time.monotonic()
            assert rpc('Dispatch','cancel_start','Activate',json.dumps([node]))['accepted']
            assert time.monotonic()-start < 1, 'user dispatch must not wait for Polkit'
            wait(lambda s:s.get('canCancel'))
            assert rpc('Dispatch','cancel_stop','Deactivate','[]')['accepted']
            wait(lambda s:any(r['id']=='cancel_stop' for r in s.get('completed',[])))
            wait(lambda s:s.get('state')=='stopped' and not s.get('running'))
            dispatch('Activate',[node]); wait(lambda s:s.get('running'))
            dispatch('SetRoutingPolicy',['all',[]],False)
            dispatch('Reconnect',[]); wait(lambda s:s.get('running') and not s.get('busy'))
            dispatch('Deactivate',[]); wait(lambda s:s.get('state')=='stopped')
            dispatch('Remove',[node]); wait(lambda s:not s.get('profiles'))
            serialized = json.dumps(snapshot())
            assert 'synthetic-password' not in serialized and 'trojan://' not in serialized
            assert 'outbound' not in serialized and 'private_key' not in serialized
            # A caller loses the root service without leaving a permanent pending action.
            root.terminate(); root.wait(timeout=3)
            wait(lambda s:s.get('initialized') and not s.get('available'))
            assert not rpc('Dispatch','unavailable','Activate','["missing"]')['accepted']
            print('PASS: user bridge dispatch, type validation, import, persistence, lifecycle/reconnect, safe snapshots and backend loss')
        finally:
            if bridge.poll() is None: bridge.terminate(); bridge.wait(timeout=3)
            try: os.killpg(root.pid, signal.SIGTERM)
            except ProcessLookupError: pass
            if root.poll() is None: root.wait(timeout=3)


if __name__ == '__main__':
    main()
