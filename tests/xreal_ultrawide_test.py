"""The XREAL ultrawide one-shot: wire format, its safety rules and the switch, against fake glasses.

Ported from holodesk-os harness/tests/test_xreal_ultrawide.py.
"""

from pathlib import Path
import runpy
import socket
import struct
import os
import subprocess
import tempfile
import threading
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
ultrawide = runpy.run_path(str(ROOT / 'libexec/xreal-ultrawide'))
# Never ask a live Hyprland for a hold from the tests.
ultrawide['switch'].__globals__['arm_hold'] = lambda: 'held'
ultrawide['switch'].__globals__['unveil'] = lambda: None
for name, seconds in (('LINK_WAIT', 1.0), ('DRIVEN_WAIT', 1.0), ('SWITCH_WAIT', 2.0), ('REPLY_TIMEOUT', 2.0),
                      ('FLAG_SETTLE', 0.0), ('READY_WAIT', 0.0), ('READY_SETTLE', 0.0)):
    # The module's functions read their own globals, not run_path's copy.
    ultrawide['switch'].__globals__[name] = seconds

# The One Pro's EDID base block in its regular mode (1920x1080 at 90, 60 and
# 120 Hz), read from real glasses on November 11, 2026; the ultrawide one
# differs in its timings only.
ONE_PRO_REGULAR = bytes.fromhex(
    '00ffffffffffff0036470041000000003122010380e28d780ee2f5a754499923'
    '105054000000010101010101010101010101010101010357801871382d40582c'
    '450080387400001e023a801871382d40582c450080387400001e047480187138'
    '2d40582c450080387400001e000000fc00585245414c204f6e652050726f0085')


def reply(transaction, fields=b''):
    return b'\x22' + bytes([len(fields)]) + fields if transaction is None else \
        struct.pack('>I', transaction) + b'\x22' + bytes([len(fields)]) + fields


class FakeGlasses:
    """The glasses' control port: answers the getters and records setters."""

    def __init__(self, machine_root, configuration=3, input_mode=0, refuse=0, refuse_getters=(), flag=0,
                 refuse_flag=0, port=0, software='15.1.02.509', started_notice=False):
        self.values = {0x275E: configuration, 0x2821: input_mode, 0x2825: flag}
        self.refuse_flag = refuse_flag
        self.refuse_getters = set(refuse_getters)
        self.texts = {0x271D: software, 0x272D: '1.0.0'}
        # Software 2 and later go to ultrawide on the flag alone.
        self.one_step = int(software.split('.')[0]) == 2
        self.started_notice = started_notice
        self.refuse = refuse
        self.requests = []
        self.connector = machine_root / 'class/drm/card0-DP-3'
        self.server = socket.create_server(('127.0.0.1', port))
        self.address = self.server.getsockname()
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while True:
            try:
                connection, _ = self.server.accept()
            except OSError:
                return
            with connection:
                # A notification the glasses send on their own: no transaction id.
                connection.sendall(struct.pack('>HI', 0x278A, 2) + b'\x18\x01')
                if self.started_notice:
                    connection.sendall(struct.pack('>HI', 0x2802, 2) + b'\x18\x01')
                while True:
                    header = connection.recv(10)
                    if len(header) < 10:
                        break
                    message, length, transaction = struct.unpack('>HII', header)
                    body = connection.recv(length - 4)
                    self.requests.append((message, transaction, body))
                    transaction &= 0x7FFFFFFF
                    if message in self.refuse_getters:
                        fields = b'\x08' + bytes(ultrawide['varint'](10001))
                    elif message in self.texts:
                        text = self.texts[message].encode()
                        fields = b'\x12' + bytes([len(text)]) + text
                    elif message in self.values:
                        value = self.values[message]
                        fields = b'\x10' + bytes([value]) if value else b''
                    elif message == 0x275F and self.refuse:
                        fields = b'\x08' + bytes(ultrawide['varint'](self.refuse))
                    elif message == 0x275F:
                        self.values[0x275E] = body[-1]
                        fields = b''
                        (self.connector / 'modes').write_text('3840x1080\n')
                    elif message == 0x2826 and self.refuse_flag:
                        fields = b'\x08' + bytes(ultrawide['varint'](self.refuse_flag))
                    elif message == 0x2826:
                        self.values[0x2825] = body[-1]
                        if self.one_step and body[-1] == 1:
                            self.values[0x275E] = 5
                            (self.connector / 'modes').write_text('3840x1080\n')
                        fields = b''
                    else:
                        fields = b'\x08\x01'
                    payload = reply(transaction, fields)
                    connection.sendall(struct.pack('>HI', message, len(payload)) + payload)

    def close(self):
        self.server.close()


class Machine:
    """A fake sysfs with the One Pro on DP-3 and its network link."""

    def __init__(self, enabled=True, modes='1920x1080\n1920x1080\n1920x1080\n'):
        self.directory = tempfile.TemporaryDirectory()
        root = Path(self.directory.name)
        self.root = root / 'sys'
        device = self.root / 'bus/usb/devices/3-6'
        device.mkdir(parents=True)
        for name, value in (('idVendor', '3318'), ('idProduct', '0436'), ('busnum', '3'), ('devnum', '6')):
            (device / name).write_text(value + '\n')
        (self.root / 'bus/usb/drivers/cdc_ncm').mkdir(parents=True)
        interface = device / '3-6:1.1'
        (interface / 'net/enxfcd2b6adcc6d').mkdir(parents=True)
        (interface / 'driver').symlink_to(self.root / 'bus/usb/drivers/cdc_ncm')
        connector = self.root / 'class/drm/card0-DP-3'
        connector.mkdir(parents=True)
        (connector / 'edid').write_bytes(ONE_PRO_REGULAR)
        (connector / 'status').write_text('connected\n')
        (connector / 'enabled').write_text('enabled\n' if enabled else 'disabled\n')
        (connector / 'modes').write_text(modes)
        self.machine = ultrawide['Machine'](self.root, root / 'run')

    def close(self):
        self.directory.cleanup()


class UltrawideTest(unittest.TestCase):
    def setUp(self):
        self.machine = Machine()
        self.addCleanup(self.machine.close)

    def glasses(self, **kwargs):
        glasses = FakeGlasses(self.machine.root, **kwargs)
        self.addCleanup(glasses.close)
        return glasses

    def switch(self, glasses, **kwargs):
        return ultrawide['switch'](self.machine.machine, glasses.address, lambda _: '127.0.0.1', **kwargs)

    def test_the_panel_hold_comes_before_the_mode_change(self):
        glasses = self.glasses()
        order = []
        def arm():
            order.append([message for message, _, _ in glasses.requests if message in (0x275F, 0x2826)])
            return 'held'
        with patch.dict(ultrawide['switch'].__globals__, arm_hold=arm):
            self.assertEqual(self.switch(glasses), 'switched')
        # Asked once, before either setter.
        self.assertEqual(order, [[]])
        # Glasses already at the ultrawide configuration only get the flag: no re-plug, no hold.
        machine = Machine()
        self.addCleanup(machine.close)
        flag_only = FakeGlasses(machine.root, configuration=5)
        self.addCleanup(flag_only.close)
        order.clear()
        with patch.dict(ultrawide['switch'].__globals__, arm_hold=arm):
            self.assertEqual(ultrawide['switch'](machine.machine, flag_only.address, lambda _: '127.0.0.1'), 'switched')
        self.assertEqual(order, [])

    def test_the_hold_request_waits_for_the_plugin(self):
        answers = iter(['waiting', 'waiting', 'held'])
        calls = []
        def run(argv, **kwargs):
            calls.append(argv)
            return subprocess.CompletedProcess(argv, 0, stdout=next(answers) + '\n')
        arm = ultrawide['arm_hold']
        with patch.dict(os.environ, HYPRLAND_INSTANCE_SIGNATURE='test'), \
                patch.object(arm.__globals__['subprocess'], 'run', run), \
                patch.object(arm.__globals__['time'], 'sleep', lambda _: None):
            self.assertEqual(arm(), 'held')
        self.assertEqual(calls, [['hyprctl', 'tapestry-xreal-hold']] * 3)
        # No plugin: hyprctl answers something else, and the switch goes on.
        with patch.dict(os.environ, HYPRLAND_INSTANCE_SIGNATURE='test'), \
                patch.object(arm.__globals__['subprocess'], 'run',
                             lambda argv, **kw: subprocess.CompletedProcess(argv, 0, stdout='unknown request\n')):
            self.assertEqual(arm(), 'unavailable')
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(arm(), 'no-hyprland')

    def test_wire_format(self):
        self.assertEqual(ultrawide['request_frame'](0x275E, 1, ultrawide['getter_body']()).hex(),
                         '275e00000006800000011800')
        self.assertEqual(ultrawide['request_frame'](0x275F, 2, ultrawide['setter_body'](5)).hex(),
                         '275f00000008800000021a020805')
        self.assertEqual(ultrawide['parse_reply'](b''), (0, 0, None))
        self.assertEqual(ultrawide['parse_reply'](b'\x22\x00'), (0, 0, None))
        self.assertEqual(ultrawide['parse_reply'](b'\x22\x02\x10\x05'), (0, 5, None))
        self.assertEqual(ultrawide['parse_reply'](b'\x22\x03\x08\x91\x4e'), (10001, 0, None))
        self.assertEqual(ultrawide['parse_reply'](b'\x22\x04\x12\x02ok'), (0, 0, 'ok'))
        with self.assertRaises(ValueError):
            ultrawide['setter_body'](128)
        with self.assertRaises(ValueError):
            ultrawide['parse_reply'](b'\x22\x05\x10')

    def test_only_listed_requests_can_be_sent(self):
        self.assertEqual(set(ultrawide['SETTERS'].values()), {0x275F, 0x2826})
        self.assertEqual({message for message, _ in ultrawide['GETTERS'].values()},
                         {0x271D, 0x272D, 0x275E, 0x2821, 0x2825})
        control = ultrawide['Control'].__new__(ultrawide['Control'])
        with self.assertRaises(KeyError):
            control.get('config')
        with self.assertRaises(KeyError):
            control.set('firmware', 1)

    def test_regular_glasses_switch_once_per_attach(self):
        glasses = self.glasses()
        self.assertEqual(self.switch(glasses), 'switched')
        setters = [(message, body) for message, _, body in glasses.requests if message in (0x275F, 0x2826)]
        # The display configuration to ultrawide, then the ultrawide flag on.
        self.assertEqual(setters, [(0x275F, b'\x1a\x02\x08\x05'), (0x2826, b'\x1a\x02\x08\x01')])
        self.assertEqual((glasses.values[0x275E], glasses.values[0x2825]), (5, 1))
        # Every other request was a getter.
        self.assertTrue(all(body == b'\x18\x00' for message, _, body in glasses.requests
                            if message not in (0x275F, 0x2826)))
        # Back to regular mode by the wearer: this attach is not switched again.
        (self.machine.root / 'class/drm/card0-DP-3/modes').write_text('1920x1080\n')
        self.assertEqual(self.switch(glasses), 'done-before')
        # Plugged in again (a new USB device number): switched again.
        (self.machine.root / 'bus/usb/devices/3-6/devnum').write_text('7\n')
        glasses.values[0x275E] = 3
        glasses.values[0x2825] = 0
        self.assertEqual(self.switch(glasses), 'switched')

    def test_software_2_switches_with_the_flag_alone(self):
        # A One Pro on software 2.1.0 changes to curved ultrawide on the flag, in one re-plug.
        glasses = self.glasses(configuration=9, software='2.1.0.20261111160643')
        self.assertEqual(self.switch(glasses), 'switched')
        setters = [(message, body) for message, _, body in glasses.requests if message in (0x275F, 0x2826)]
        self.assertEqual(setters, [(0x2826, b'\x1a\x02\x08\x01')])
        self.assertEqual(self.switch(glasses), 'done-before')
        # The flag already on at a regular configuration is no known state: only read.
        machine = Machine()
        self.addCleanup(machine.close)
        odd = FakeGlasses(machine.root, configuration=9, flag=1, software='2.1.0.20261111160643')
        self.addCleanup(odd.close)
        self.assertEqual(ultrawide['switch'](machine.machine, odd.address, lambda _: '127.0.0.1'), 'unknown')
        self.assertFalse({0x275F, 0x2826} & {message for message, _, _ in odd.requests})

    def test_nothing_is_set_until_the_glasses_have_started(self):
        glasses = self.glasses(configuration=9, software='2.1.0.20261111160643', started_notice=True)
        sleeps = []
        def sleep(seconds):
            sleeps.append((seconds, [m for m, _, _ in glasses.requests if m in (0x275F, 0x2826)]))
        started = ultrawide['switch'].__globals__['time'].monotonic()
        with patch.dict(ultrawide['switch'].__globals__, READY_WAIT=5.0, READY_SETTLE=2.0), \
                patch.object(ultrawide['switch'].__globals__['time'], 'sleep', sleep):
            self.assertEqual(self.switch(glasses), 'switched')
        # The notice came at once: no waiting out READY_WAIT, then the settle before any setter.
        self.assertLess(ultrawide['switch'].__globals__['time'].monotonic() - started, 4.0)
        self.assertIn((2.0, []), sleeps)
        # Glasses that started before the run connected: READY_WAIT from the plug, then on.
        machine = Machine()
        self.addCleanup(machine.close)
        late = FakeGlasses(machine.root, configuration=9, software='2.1.0.20261111160643')
        self.addCleanup(late.close)
        started = ultrawide['switch'].__globals__['time'].monotonic()
        with patch.dict(ultrawide['switch'].__globals__, READY_WAIT=0.5, READY_SETTLE=2.0):
            self.assertEqual(ultrawide['switch'](machine.machine, late.address, lambda _: '127.0.0.1'),
                             'switched')
        self.assertLess(ultrawide['switch'].__globals__['time'].monotonic() - started, 2.0)

    def test_the_plugin_is_told_when_no_mode_change_comes(self):
        told = []
        with patch.dict(ultrawide['switch'].__globals__, unveil=lambda: told.append(True)):
            glasses = self.glasses(configuration=9, software='2.1.0.20261111160643')
            self.assertEqual(self.switch(glasses), 'switched')
            self.assertEqual(told, [])
            self.assertEqual(self.switch(glasses), 'done-before')
            self.assertEqual(told, [True])

    def test_the_one_pros_regular_value_switches(self):
        # The One Pro (software 1.4.0) reads 9 in its regular mode.
        glasses = self.glasses(configuration=9)
        self.assertEqual(self.switch(glasses), 'switched')
        self.assertEqual((glasses.values[0x275E], glasses.values[0x2825]), (5, 1))

    def test_glasses_whose_usb_device_comes_after_their_video(self):
        devices = self.machine.root / 'bus/usb/devices'
        away = self.machine.root / 'bus/usb/away'
        away.mkdir()
        (devices / '3-6').rename(away / '3-6')
        timer = threading.Timer(0.3, lambda: (away / '3-6').rename(devices / '3-6'))
        timer.start()
        self.addCleanup(timer.cancel)
        self.assertEqual(self.switch(self.glasses()), 'switched')

    def test_glasses_at_the_ultrawide_configuration_get_only_the_flag(self):
        glasses = self.glasses(configuration=5)
        self.assertEqual(self.switch(glasses), 'switched')
        self.assertNotIn(0x275F, [message for message, _, _ in glasses.requests])
        self.assertEqual(glasses.values[0x2825], 1)
        machine = Machine()
        self.addCleanup(machine.close)
        both = FakeGlasses(machine.root, configuration=5, flag=1)
        self.addCleanup(both.close)
        self.assertEqual(ultrawide['switch'](machine.machine, both.address, lambda _: '127.0.0.1'), 'already')
        self.assertFalse({0x275F, 0x2826} & {message for message, _, _ in both.requests})

    def test_a_link_renamed_while_it_gets_its_address(self):
        net = self.machine.root / 'bus/usb/devices/3-6/3-6:1.1/net'
        (net / 'enxfcd2b6adcc6d').rename(net / 'eth0')
        timer = threading.Timer(0.3, lambda: (net / 'eth0').rename(net / 'enxfcd2b6adcc6d'))
        timer.start()
        self.addCleanup(timer.cancel)
        glasses = self.glasses()
        # Only the renamed link ever gets an address, as on the dev laptop.
        source_of = lambda name: '127.0.0.1' if name.startswith('enx') else None
        self.assertEqual(ultrawide['switch'](self.machine.machine, glasses.address, source_of), 'switched')

    def test_a_control_port_that_opens_late(self):
        closed = socket.create_server(('127.0.0.1', 0))
        address = closed.getsockname()
        closed.close()
        late = []
        timer = threading.Timer(0.6, lambda: late.append(FakeGlasses(self.machine.root, port=address[1])))
        timer.start()
        self.addCleanup(timer.cancel)
        self.addCleanup(lambda: [glasses.close() for glasses in late])
        self.assertEqual(ultrawide['switch'](self.machine.machine, address, lambda _: '127.0.0.1'), 'switched')

    def test_a_refused_flag_is_not_retried(self):
        glasses = self.glasses(refuse_flag=10001)
        self.assertEqual(self.switch(glasses), 'refused')
        self.assertEqual(self.switch(glasses), 'done-before')
        self.assertEqual([message for message, _, _ in glasses.requests].count(0x2826), 1)

    def test_nothing_is_sent_when_it_should_not_be(self):
        glasses = self.glasses()
        (self.machine.root / 'class/drm/card0-DP-3/enabled').write_text('disabled\n')
        self.assertEqual(self.switch(glasses), 'not-shown')
        (self.machine.root / 'class/drm/card0-DP-3/enabled').write_text('enabled\n')
        (self.machine.root / 'class/drm/card0-DP-3/modes').write_text('3840x1080\n')
        self.assertEqual(self.switch(glasses), 'already')
        self.assertEqual(glasses.requests, [])

    def test_unknown_or_side_by_side_glasses_are_only_read(self):
        for kwargs, outcome in (({'configuration': 7}, 'unknown'), ({'flag': 2}, 'unknown'),
                                ({'refuse_getters': {0x2825}}, 'unknown'), ({'input_mode': 1}, 'side-by-side'),
                                ({'input_mode': 2}, 'unknown'), ({'refuse_getters': {0x2821}}, 'unknown'),
                                ({'refuse_getters': {0x275E}}, 'unknown')):
            machine = Machine()
            self.addCleanup(machine.close)
            glasses = FakeGlasses(machine.root, **kwargs)
            self.addCleanup(glasses.close)
            self.assertEqual(ultrawide['switch'](machine.machine, glasses.address, lambda _: '127.0.0.1'), outcome)
            self.assertFalse({0x275F, 0x2826} & {message for message, _, _ in glasses.requests})

    def test_an_explicit_value_still_needs_flat_glasses_and_a_reading(self):
        for kwargs in ({'input_mode': 1}, {'refuse_getters': {0x2825}}):
            machine = Machine()
            self.addCleanup(machine.close)
            glasses = FakeGlasses(machine.root, **kwargs)
            self.addCleanup(glasses.close)
            outcome = ultrawide['switch'](machine.machine, glasses.address, lambda _: '127.0.0.1',
                                          method='ultrawide_enable', value=1)
            self.assertIn(outcome, ('side-by-side', 'unknown'))
            self.assertNotIn(0x2826, [message for message, _, _ in glasses.requests])

    def test_one_run_at_a_time_and_none_without_a_runtime_directory(self):
        glasses = self.glasses()
        held = self.machine.machine.lock()
        try:
            self.assertEqual(self.switch(glasses), 'busy')
        finally:
            held.close()
        environment = ultrawide['switch'].__globals__['os'].environ
        saved = environment.pop('XDG_RUNTIME_DIR', None)
        try:
            no_runtime = ultrawide['Machine'](self.machine.root, None)
        finally:
            if saved is not None:
                environment['XDG_RUNTIME_DIR'] = saved
        self.assertEqual(ultrawide['switch'](no_runtime, glasses.address, lambda _: '127.0.0.1'), 'failed')
        self.assertEqual(glasses.requests, [])

    def test_a_closed_control_port_is_a_failure_not_a_crash(self):
        server = socket.create_server(('127.0.0.1', 0))
        address = server.getsockname()
        server.close()
        self.assertEqual(ultrawide['switch'](self.machine.machine, address, lambda _: '127.0.0.1'), 'failed')

    def test_a_refusal_is_not_retried(self):
        glasses = self.glasses(refuse=10001)
        self.assertEqual(self.switch(glasses), 'refused')
        self.assertEqual(self.switch(glasses), 'done-before')
        self.assertEqual([message for message, _, _ in glasses.requests].count(0x275F), 1)

    def test_status_reads_without_setting(self):
        glasses = self.glasses()
        state = ultrawide['status'](self.machine.machine, glasses.address, lambda _: '127.0.0.1')
        self.assertEqual((state['product'], state['connector'], state['display_configuration'],
                          state['software_version'], state['input_mode']),
                         ('XREAL One Pro', 'card0-DP-3', 3, '15.1.02.509', 0))
        self.assertNotIn(0x275F, [message for message, _, _ in glasses.requests])


if __name__ == '__main__':
    unittest.main()
