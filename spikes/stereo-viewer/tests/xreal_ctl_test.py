"""xreal_ctl.py against fake glasses and a fake sysfs: what it sends, and what it never sends.

    python3 -B -I spikes/stereo-viewer/tests/xreal_ctl_test.py
"""
import ast
import contextlib
import io
import json
from pathlib import Path
import runpy
import socket
import struct
import tempfile
import threading
import unittest

HERE = Path(__file__).resolve().parents[1]
ctl = runpy.run_path(str(HERE / 'xreal_ctl.py'))
uw = ctl['uw']
G = ctl['G']
for name, seconds in (('LINK_WAIT', 1.0), ('REPLY_TIMEOUT', 2.0), ('READY_WAIT', 0.0), ('READY_SETTLE', 0.0)):
    G[name] = seconds
ctl['change'].__globals__['SWITCH_WAIT'] = 2.0
ctl['change'].__globals__['FLAG_SETTLE'] = 0.0
ctl['change'].__globals__['RESTORE_WAIT'] = 1.0
RESTORE = 0x2826
RESTORE_BODY = '1a020801'

# The One Pro's EDID base block in its regular mode, as in tests/xreal_ultrawide_test.py.
ONE_PRO_REGULAR = bytes.fromhex(
    '00ffffffffffff0036470041000000003122010380e28d780ee2f5a754499923'
    '105054000000010101010101010101010101010101010357801871382d40582c'
    '450080387400001e023a801871382d40582c450080387400001e047480187138'
    '2d40582c450080387400001e000000fc00585245414c204f6e652050726f0085')


class FakeGlasses:
    """The control port: answers the getters, and the input-mode setter by changing the modes the
    connector offers, as the real glasses are expected to."""

    def __init__(self, connector, input_mode=0, refuse=0, ultrawide=0, sbs_clears_ultrawide=False,
                 restore='works'):
        self.values = {0x275E: 9, 0x2821: input_mode, 0x2825: ultrawide}
        # How 0x2826 (the ultrawide flag) is answered: 'works' (the flag follows and the connector
        # offers 3840x1080, as the plugin's one-shot sees it), 'refuse' (status 1), 'silent'
        # (accepted, nothing changes), 'mode-only' (3840x1080 comes back, the flag still reads 0).
        self.restore = restore
        # What a One Pro did on 2026-12-06: side by side on turned the ultrawide flag off, and
        # side by side off left it off.
        self.sbs_clears_ultrawide = sbs_clears_ultrawide
        self.texts = {0x271D: '2.1.0', 0x272D: '15.A.01.103'}
        self.refuse = refuse
        self.connector = connector
        self.requests = []
        self.server = socket.create_server(('127.0.0.1', 0))
        self.address = self.server.getsockname()
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                connection, _ = self.server.accept()
            except OSError:
                return
            with connection:
                connection.sendall(struct.pack('>HI', 0x278A, 2) + b'\x18\x01')  # a notice of its own
                while True:
                    header = connection.recv(10)
                    if len(header) < 10:
                        break
                    message, length, transaction = struct.unpack('>HII', header)
                    body = connection.recv(length - 4)
                    self.requests.append((message, body))
                    transaction &= 0x7FFFFFFF
                    if message in self.texts:
                        text = self.texts[message].encode()
                        fields = b'\x12' + bytes([len(text)]) + text
                    elif message in self.values:
                        value = self.values[message]
                        fields = b'\x10' + bytes([value]) if value else b''
                    elif message == 0x2822 and self.refuse:
                        fields = b'\x08' + bytes(uw['varint'](self.refuse))
                    elif message == 0x2826 and self.restore != 'refuse':
                        assert body[:3] == b'\x1a\x02\x08' and len(body) == 4, body.hex()
                        if self.restore == 'works':
                            self.values[0x2825] = body[-1]
                        if self.restore in ('works', 'mode-only') and body[-1]:
                            (self.connector / 'modes').write_text('3840x1080\n1920x1080\n')
                        fields = b''
                    elif message == 0x2822:
                        self.values[0x2821] = body[-1]
                        if body[-1] and self.sbs_clears_ultrawide:
                            self.values[0x2825] = 0
                        (self.connector / 'modes').write_text('3840x1080\n' if body[-1] else '1920x1080\n')
                        fields = b''
                    else:
                        fields = b'\x08\x01'
                    payload = struct.pack('>I', transaction) + b'\x22' + bytes([len(fields)]) + fields
                    connection.sendall(struct.pack('>HI', message, len(payload)) + payload)

    def close(self):
        self.server.close()


class Fixture:
    """A fake sysfs with a One Pro on DP-3 and its USB network link, and a scratch state dir."""

    def __init__(self, attached=True):
        self.directory = tempfile.TemporaryDirectory()
        root = Path(self.directory.name)
        self.sys = root / 'sys'
        (self.sys / 'bus/usb/devices').mkdir(parents=True)
        if attached:
            device = self.sys / 'bus/usb/devices/3-6'
            device.mkdir()
            for name, value in (('idVendor', '3318'), ('idProduct', '0436'), ('busnum', '3'), ('devnum', '6')):
                (device / name).write_text(value + '\n')
            (self.sys / 'bus/usb/drivers/cdc_ncm').mkdir(parents=True)
            interface = device / '3-6:1.1'
            (interface / 'net/enxfcd2b6adcc6d').mkdir(parents=True)
            (interface / 'driver').symlink_to(self.sys / 'bus/usb/drivers/cdc_ncm')
        self.connector = self.sys / 'class/drm/card0-DP-3'
        self.connector.mkdir(parents=True)
        (self.connector / 'edid').write_bytes(ONE_PRO_REGULAR)
        (self.connector / 'status').write_text('connected\n')
        (self.connector / 'enabled').write_text('enabled\n')
        (self.connector / 'modes').write_text('1920x1080\n1920x1080\n')
        self.before = root / 'state/tapestry/viewer/sbs-before.json'
        self.holds = []

    def glasses(self, fake):
        def hold():
            self.holds.append([m for m, _ in fake.requests if m == 0x2822])
            return 'held'
        return ctl['Glasses'](uw['Machine'](self.sys, Path(self.directory.name) / 'run'), fake.address,
                              lambda _: '127.0.0.1', self.before, hold)

    def close(self):
        self.directory.cleanup()


class XrealCtlTest(unittest.TestCase):
    def fixture(self, **kwargs):
        f = Fixture(**kwargs)
        self.addCleanup(f.close)
        return f

    def fake(self, fixture, **kwargs):
        g = FakeGlasses(fixture.connector, **kwargs)
        self.addCleanup(g.close)
        return g

    def assertOnlyAllowed(self, fake, restores=0):
        """Only allowlisted requests, plus `restores` sends of 0x2826 with ultrawide_enable = 1."""
        sent = [body.hex() for m, body in fake.requests if m == RESTORE]
        self.assertEqual(sent, [RESTORE_BODY] * restores)
        for message, body in fake.requests:
            if message == RESTORE:
                continue
            self.assertIn(message, ctl['ALLOWED_IDS'])
            self.assertNotIn(message, (0x2826, 0x2711, 0x275F))
            if message == 0x2822:
                self.assertIn(body.hex(), ('1a020801', '1a020800'))
            else:
                self.assertEqual(body.hex(), '1800')

    def test_wire_format(self):
        self.assertEqual(uw['request_frame'](0x2822, 1, uw['setter_body'](1)).hex(), '282200000008800000011a020801')
        self.assertEqual(ctl['ALLOWED_IDS'], frozenset({0x271D, 0x272D, 0x275E, 0x2821, 0x2825, 0x2822}))

    def test_sbs_on_then_off(self):
        f = self.fixture()
        fake = self.fake(f)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        setters = [body.hex() for m, body in fake.requests if m == 0x2822]
        self.assertEqual(setters, ['1a020801'])
        self.assertEqual(f.holds, [[]])  # the panel hold was asked for before the setter
        self.assertEqual(glasses.read_before(), 0)
        self.assertEqual(fake.values[0x2821], 1)
        # Again (a re-plug): nothing more is sent, and the before-state still says flat.
        self.assertEqual(ctl['sbs_on'](glasses), 'already')
        self.assertEqual(len([m for m, _ in fake.requests if m == 0x2822]), 1)
        self.assertEqual(glasses.read_before(), 0)
        self.assertEqual(ctl['sbs_off'](glasses), 'off')
        setters = [body.hex() for m, body in fake.requests if m == 0x2822]
        self.assertEqual(setters, ['1a020801', '1a020800'])
        self.assertFalse(f.before.exists())
        self.assertIn('1920x1080', (f.connector / 'modes').read_text())
        self.assertOnlyAllowed(fake)

    def test_refused_leaves_the_mode(self):
        f = self.fixture()
        fake = self.fake(f, refuse=10001)
        self.assertEqual(ctl['sbs_on'](f.glasses(fake)), 'refused')
        self.assertEqual(ctl['EXIT']['refused'], 5)
        self.assertEqual(fake.values[0x2821], 0)
        self.assertOnlyAllowed(fake)

    def test_unknown_mode_sends_no_setter(self):
        f = self.fixture()
        fake = self.fake(f, input_mode=2)
        self.assertEqual(ctl['sbs_on'](f.glasses(fake)), 'unknown')
        self.assertFalse([m for m, _ in fake.requests if m == 0x2822])
        self.assertFalse(f.before.exists())

    def test_glasses_already_side_by_side_are_left_so(self):
        f = self.fixture()
        fake = self.fake(f, input_mode=1)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'already')
        # They were side by side before the viewer: sbs-off leaves them so.
        self.assertEqual(ctl['sbs_off'](glasses), 'already')
        self.assertFalse([m for m, _ in fake.requests if m == 0x2822])
        self.assertFalse(f.before.exists())

    def test_absent(self):
        f = self.fixture(attached=False)
        fake = self.fake(f)
        G['LINK_WAIT'] = 0.2
        try:
            self.assertEqual(ctl['sbs_on'](f.glasses(fake)), 'absent')
            self.assertEqual(ctl['sbs_off'](f.glasses(fake)), 'absent')
        finally:
            G['LINK_WAIT'] = 1.0
        self.assertFalse(fake.requests)

    def test_status_reads_only(self):
        f = self.fixture()
        fake = self.fake(f)
        report = ctl['status'](f.glasses(fake))
        self.assertEqual(report['input_mode'], 0)
        self.assertTrue(fake.requests)
        self.assertFalse([m for m, _ in fake.requests if m == 0x2822])
        self.assertOnlyAllowed(fake)

    def test_before_state_records_the_ultrawide_flag_and_display_configuration(self):
        f = self.fixture()
        fake = self.fake(f, ultrawide=1, sbs_clears_ultrawide=True)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        record = json.loads(f.before.read_text())
        self.assertEqual(record['input_mode'], 0)
        self.assertEqual(record['ultrawide_enable'], 1)
        self.assertEqual(record['display_configuration'], 9)
        self.assertEqual(record['software_version'], '2.1.0')
        self.assertEqual(glasses.read_before_ultrawide(), 1)
        # The flag is read before the setter goes out, so the record holds the value from before.
        messages = [m for m, _ in fake.requests]
        self.assertLess(messages.index(0x2825), messages.index(0x2822))
        self.assertEqual(fake.values[0x2825], 0)  # as the real glasses did
        # A second sbs-on (after a crash, say) keeps the first record: the flag is 0 by now.
        self.assertEqual(ctl['sbs_on'](glasses), 'already')
        self.assertEqual(json.loads(f.before.read_text())['ultrawide_enable'], 1)
        self.assertEqual(ctl['status'](glasses)['before_ultrawide_enable'], 1)

    def lost_then_off(self, **kwargs):
        """sbs-on on glasses that lose the flag (as the One Pro did), then sbs-off."""
        f = self.fixture()
        fake = self.fake(f, ultrawide=1, sbs_clears_ultrawide=True, **kwargs)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        self.assertEqual(fake.values[0x2825], 0)
        start, holds = len(fake.requests), len(f.holds)
        outcome = ctl['sbs_off'](glasses)
        return f, fake, outcome, [m for m, _ in fake.requests[start:]], f.holds[holds:]

    def test_sbs_off_restores_a_lost_ultrawide_flag(self):
        f, fake, outcome, after, holds = self.lost_then_off()
        self.assertEqual(outcome, 'off')
        self.assertEqual(ctl['EXIT'][outcome], 0)
        self.assertEqual(fake.values[0x2821], 0)
        self.assertEqual(fake.values[0x2825], 1)
        self.assertIn('3840x1080', (f.connector / 'modes').read_text())
        # The input mode back first, then the flag read, then the one restore, then the re-read.
        self.assertEqual(after.count(RESTORE), 1)
        restore = after.index(RESTORE)
        self.assertLess(after.index(0x2822), after.index(0x2825))
        self.assertLess(after.index(0x2825), restore)
        self.assertIn(0x2825, after[restore + 1:])
        self.assertIn(0x275E, after[restore + 1:])
        # The panel hold before each re-plug: the input mode's, then the flag's.
        self.assertEqual(len(holds), 2)
        self.assertFalse(f.before.exists())
        self.assertOnlyAllowed(fake, restores=1)

    def test_the_restore_body_is_the_plugins_encoding_for_value_1(self):
        # What libexec/xreal-ultrawide's own Control.set('ultrawide_enable', FLAG_ON) puts on the wire.
        f = self.fixture()
        plugin = self.fake(f)
        control = uw['Control'](plugin.address)
        self.assertEqual(control.set('ultrawide_enable', uw['FLAG_ON']), 0)
        control.close()
        self.assertEqual(plugin.requests, [(RESTORE, bytes.fromhex(RESTORE_BODY))])
        _, fake, _, _, _ = self.lost_then_off()
        self.assertEqual([r for r in fake.requests if r[0] == RESTORE], plugin.requests)
        self.assertEqual(ctl['RESTORE_BODY'], uw['setter_body'](uw['FLAG_ON']))
        self.assertEqual(ctl['RESTORE_ONLY_ID'], uw['SETTERS']['ultrawide_enable'])

    def test_a_refused_restore_still_exits_7(self):
        f, fake, outcome, after, _ = self.lost_then_off(restore='refuse')
        self.assertEqual(outcome, 'off-ultrawide-lost')
        self.assertEqual(ctl['EXIT'][outcome], 7)
        self.assertEqual(fake.values[0x2821], 0)  # the input mode is back
        self.assertEqual(fake.values[0x2825], 0)
        self.assertEqual(after.count(RESTORE), 1)  # tried once, not retried
        self.assertFalse(f.before.exists())
        self.assertOnlyAllowed(fake, restores=1)

    def test_a_restore_that_changes_nothing_times_out_with_7(self):
        f, fake, outcome, after, _ = self.lost_then_off(restore='silent')
        self.assertEqual(outcome, 'off-ultrawide-lost')
        self.assertEqual(after.count(RESTORE), 1)
        self.assertIn(0x2825, after[after.index(RESTORE) + 1:])  # re-read after the wait
        self.assertNotIn('3840x1080', (f.connector / 'modes').read_text())
        self.assertOnlyAllowed(fake, restores=1)

    def test_the_ultrawide_mode_back_counts_as_restored(self):
        f, fake, outcome, _, _ = self.lost_then_off(restore='mode-only')
        self.assertEqual(outcome, 'off')
        self.assertIn('3840x1080', (f.connector / 'modes').read_text())
        self.assertOnlyAllowed(fake, restores=1)

    def test_no_restore_when_the_flag_was_0(self):
        # Before 0, now 1: reported (exit 7, as before), never turned off with 0x2826.
        f = self.fixture()
        fake = self.fake(f, ultrawide=0)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        fake.values[0x2825] = 1
        self.assertEqual(ctl['sbs_off'](glasses), 'off-ultrawide-lost')
        self.assertEqual(fake.values[0x2825], 1)
        self.assertOnlyAllowed(fake)
        # Before 0, now 0: plain off.
        f = self.fixture()
        fake = self.fake(f, ultrawide=0, sbs_clears_ultrawide=True)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        self.assertEqual(ctl['sbs_off'](glasses), 'off')
        self.assertOnlyAllowed(fake)

    def test_no_restore_at_another_display_configuration(self):
        f = self.fixture()
        fake = self.fake(f, ultrawide=1, sbs_clears_ultrawide=True)
        glasses = f.glasses(fake)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        fake.values[0x275E] = 5
        self.assertEqual(ctl['sbs_off'](glasses), 'off-ultrawide-lost')
        self.assertOnlyAllowed(fake)

    def test_no_restore_when_the_glasses_stay_side_by_side(self):
        # They were side by side before the viewer: the input mode stays so, and no flag is sent.
        f = self.fixture()
        fake = self.fake(f, input_mode=1)
        glasses = f.glasses(fake)
        f.before.parent.mkdir(parents=True)
        f.before.write_text(json.dumps({'input_mode': 1, 'ultrawide_enable': 1, 'display_configuration': 9}))
        self.assertEqual(ctl['sbs_off'](glasses), 'off-ultrawide-lost')
        self.assertOnlyAllowed(fake)

    def test_no_restore_without_a_before_state(self):
        f = self.fixture()
        fake = self.fake(f, input_mode=1)
        self.assertEqual(ctl['sbs_off'](f.glasses(fake)), 'off')
        self.assertOnlyAllowed(fake)

    def test_status_and_sbs_on_never_restore(self):
        # A before-state that says 1 and glasses at 0: only sbs-off may send 0x2826.
        f = self.fixture()
        fake = self.fake(f, ultrawide=0)
        glasses = f.glasses(fake)
        f.before.parent.mkdir(parents=True)
        f.before.write_text(json.dumps({'input_mode': 0, 'ultrawide_enable': 1, 'display_configuration': 9}))
        self.assertEqual(ctl['status'](glasses)['before_ultrawide_enable'], 1)
        self.assertEqual(ctl['sbs_on'](glasses), 'on')
        self.assertEqual(ctl['sbs_on'](glasses), 'already')
        self.assertOnlyAllowed(fake)
        # The command line has no other way in: no raw requests, no ids, no values.
        for argv in (['raw', '0x2826', '1'], ['sbs-off', '0x2826'], ['restore'], ['--id', '0x2826', 'status']):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                ctl['main'](argv)
        self.assertOnlyAllowed(fake)

    def test_the_general_path_refuses_0x2826(self):
        self.assertEqual(ctl['ULTRAWIDE_SETTER'], 0x2826)
        self.assertEqual(ctl['RESTORE_ONLY_ID'], 0x2826)
        self.assertEqual(uw['SETTERS']['ultrawide_enable'], 0x2826)
        self.assertNotIn(0x2826, ctl['ALLOWED_IDS'])
        self.assertTrue(ctl['NEVER'] >= {0x2826, 0x2711, 0x275F})
        self.assertFalse(ctl['ALLOWED_IDS'] & ctl['NEVER'])
        f = self.fixture()
        fake = self.fake(f, ultrawide=0)
        control = ctl['SafeControl'](fake.address)
        self.addCleanup(control.close)
        for value in (0, 1):
            # Even with the restore's own body, the allowlisted path refuses it.
            with self.assertRaises(PermissionError):
                control._exchange(0x2826, uw['setter_body'](value))
            with self.assertRaises(PermissionError):
                control.set('ultrawide_enable', value)
            with self.assertRaises(PermissionError):
                control._exchange(0x275F, uw['setter_body'](value))
        self.assertEqual(fake.requests, [])

    def test_the_load_time_guard_splits_restore_only_from_the_allowlist(self):
        check, allowed = ctl['check_ids'], ctl['ALLOWED_IDS']
        check(allowed, 0x2826, 0x2826)
        for bad in (allowed | {0x2826}, allowed | {0x2711}, allowed | {0x275F}):
            with self.assertRaises(RuntimeError):
                check(bad, 0x2826, 0x2826)
        for restore_only, setter in ((0x2711, 0x2711), (0x275F, 0x275F), (0x2822, 0x2826), (0x2826, 0x275F)):
            with self.assertRaises(RuntimeError):
                check(allowed, restore_only, setter)
        # And the module itself refuses to load with 0x2826 (or 0x2711, 0x275F) on the allowlist.
        path = HERE / 'xreal_ctl.py'
        source = path.read_text()
        line = 'ALLOWED_IDS = GETTER_IDS | {INPUT_MODE_SET}'
        self.assertEqual(source.count(line), 1)
        for extra in ('0x2826', '0x2711', '0x275F'):
            patched = source.replace(line, f'ALLOWED_IDS = GETTER_IDS | {{INPUT_MODE_SET, {extra}}}')
            with self.assertRaises(RuntimeError):
                exec(compile(patched, str(path), 'exec'), {'__file__': str(path), '__name__': 'patched'})

    def test_only_restore_ultrawide_can_send_0x2826(self):
        # In the source: the restore-only id, its body and the base Control's unchecked _exchange
        # appear in one function only (besides their definitions and the load-time guard).
        tree = ast.parse((HERE / 'xreal_ctl.py').read_text())
        users = {}
        for node in tree.body:
            name = node.name if isinstance(node, (ast.FunctionDef, ast.ClassDef)) else '<module>'
            for sub in ast.walk(node):
                if isinstance(sub, ast.Name) and sub.id in ('RESTORE_ONLY_ID', 'RESTORE_BODY'):
                    users.setdefault(sub.id, set()).add(name)
                if isinstance(sub, ast.Constant) and sub.value == 0x2826:
                    users.setdefault('0x2826', set()).add(name)
                if isinstance(sub, ast.Attribute) and sub.attr == '_exchange' and \
                        isinstance(sub.value, ast.Subscript) and ast.unparse(sub.value) == "uw['Control']":
                    users.setdefault('Control._exchange', set()).add(name)
        self.assertEqual(users['RESTORE_ONLY_ID'], {'<module>', 'restore_ultrawide'})
        self.assertEqual(users['RESTORE_BODY'], {'<module>', 'restore_ultrawide'})
        self.assertEqual(users['0x2826'], {'<module>', 'check_ids'})
        self.assertEqual(users['Control._exchange'], {'restore_ultrawide'})
        # And only sbs_off calls it.
        callers = {node.name for node in tree.body if isinstance(node, ast.FunctionDef)
                   for sub in ast.walk(node) if isinstance(sub, ast.Call) and ast.unparse(sub.func) == 'restore_ultrawide'}
        self.assertEqual(callers, {'sbs_off'})

    def test_the_allowlist_stops_anything_else_before_it_is_sent(self):
        f = self.fixture()
        fake = self.fake(f)
        control = ctl['SafeControl'](fake.address)
        self.addCleanup(control.close)
        for message, body in ((0x2826, uw['setter_body'](1)), (0x2711, b''), (0x275F, uw['setter_body'](5)),
                              (0x2822, uw['setter_body'](5)), (0x2821, uw['setter_body'](1)), (0x1234, b'\x18\x00')):
            with self.assertRaises(PermissionError):
                control._exchange(message, body)
        with self.assertRaises(PermissionError):
            control.set('ultrawide_enable', 1)
        with self.assertRaises(PermissionError):
            control.set_input_mode(5)
        self.assertEqual(control.get('input_mode'), 0)
        self.assertEqual([m for m, _ in fake.requests], [0x2821])


if __name__ == '__main__':
    unittest.main()
