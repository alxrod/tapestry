"""xreal_ctl.py against fake glasses and a fake sysfs: what it sends, and what it never sends.

    python3 -B -I spikes/stereo-viewer/tests/xreal_ctl_test.py
"""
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

# The One Pro's EDID base block in its regular mode, as in tests/xreal_ultrawide_test.py.
ONE_PRO_REGULAR = bytes.fromhex(
    '00ffffffffffff0036470041000000003122010380e28d780ee2f5a754499923'
    '105054000000010101010101010101010101010101010357801871382d40582c'
    '450080387400001e023a801871382d40582c450080387400001e047480187138'
    '2d40582c450080387400001e000000fc00585245414c204f6e652050726f0085')


class FakeGlasses:
    """The control port: answers the getters, and the input-mode setter by changing the modes the
    connector offers, as the real glasses are expected to."""

    def __init__(self, connector, input_mode=0, refuse=0):
        self.values = {0x275E: 9, 0x2821: input_mode, 0x2825: 0}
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
                    elif message == 0x2822:
                        self.values[0x2821] = body[-1]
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

    def assertOnlyAllowed(self, fake):
        for message, body in fake.requests:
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
        self.assertEqual(control.get('input_mode'), 0)
        self.assertEqual([m for m, _ in fake.requests], [0x2821])


if __name__ == '__main__':
    unittest.main()
