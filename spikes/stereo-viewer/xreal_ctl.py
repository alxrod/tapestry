#!/usr/bin/env python3
"""Turn XREAL One-family glasses' 3D (side-by-side) input mode on and off, for the viewer spike.

    xreal_ctl.py status     read-only: the glasses' getters and their connector, as JSON
    xreal_ctl.py sbs-on     input mode 1 (side by side): their signal becomes 3840x1080, the left
                            half to the left eye
    xreal_ctl.py sbs-off    back to the input mode they had before the first sbs-on (flat if
                            unknown), from the before-state file; then checks the ultrawide flag

It speaks the glasses' control port (TCP 52999 on 169.254.2.1, over their USB network link)
through libexec/xreal-ultrawide's own framing, connection and sysfs code, loaded from this
checkout or the installed package. It can send exactly these, and SafeControl refuses
anything else before a byte leaves:

- the read-only getters xreal-ultrawide already reads (GETTERS there, 0x2821 among them: the
  input mode, 0 flat and 1 side by side);
- the input-mode setter 0x2822 with the body `1a 02 08 01` (on) or `1a 02 08 00` (off). The id
  and the body come from pablo-collantes/xreal-spatial-desk (MIT), not from tests on our glasses.

Never 0x2826 (the ultrawide flag), never 0x2711, never 0x275F, nothing firmware, reboot or
calibration, and never the HID interface.

sbs-on writes the before-state file (~/.local/state/tapestry/viewer/sbs-before.json) before it
changes anything, and only when there isn't one already, so after a crash it still holds what the
glasses had before the viewer first touched them: input_mode, ultrawide_enable and
display_configuration (the last two for reference and the check below). sbs-off restores the
input mode and deletes the file. Like the ultrawide switch, a mode change re-plugs the glasses'
DisplayPort side for about 1.6 s, so both ask the plugin to keep the laptop panel off through it
(`hyprctl tapestry-xreal-hold`).

The ultrawide flag is NOT restored. On a One Pro (2026-12-06) sbs-on flipped ultrawide_enable
1 -> 0 and sbs-off left it at 0, and the plugin's one-shot only sets it once per plug-in ("already
handled for this attach"). The only setter for it is the one the plugin itself uses:
libexec/xreal-ultrawide's SETTERS['ultrawide_enable'] = 0x2826, sent by `switch()` as
`control.set('ultrawide_enable', FLAG_ON)`. 0x2826 is on this tool's never-send list, so after
the input mode is back sbs-off only reads the flag (getter 0x2825) and, when it differs from the
before-state, says so and exits 7 (`off-ultrawide-lost`). Ways back, for the owner to choose:
unplug and re-plug the glasses (a new attach: the plugin's one-shot sets the flag again), or
deliberately allow 0x2826 here, which this spike doesn't do.

Exit codes: 0 done (or already so), 3 no glasses, 4 something unexpected (unknown mode, a read
failed: nothing was sent), 5 the glasses refused, 6 accepted but the signal didn't change,
7 the input mode is back but the ultrawide flag isn't what it was (see above).

First run against real glasses (a One Pro) on 2026-12-06: sbs-on and sbs-off worked.
"""
import argparse
import json
import os
from pathlib import Path
import runpy
import sys
import time

HERE = Path(__file__).resolve().parent
ULTRAWIDE_PATHS = (HERE.parent.parent / 'libexec/xreal-ultrawide', Path('/usr/lib/omarchy-tapestry/xreal-ultrawide'))


def load_ultrawide():
    for path in ULTRAWIDE_PATHS:
        if path.is_file():
            return runpy.run_path(str(path))
    sys.exit('xreal_ctl: xreal-ultrawide not found (tried ' + ', '.join(map(str, ULTRAWIDE_PATHS)) + ')')


uw = load_ultrawide()
G = uw['open_control'].__globals__  # xreal-ultrawide's own module globals, which its functions read

INPUT_MODE_SET = 0x2822
FLAT = uw['FLAT']
SIDE_BY_SIDE = uw['SIDE_BY_SIDE']
GETTER_IDS = frozenset(message_id for message_id, _ in uw['GETTERS'].values())
ALLOWED_IDS = GETTER_IDS | {INPUT_MODE_SET}
NEVER = frozenset({0x2826, 0x2711, 0x275F})
assert not ALLOWED_IDS & NEVER
# The ultrawide flag's setter, as the plugin sends it. Checked against NEVER at import: restoring
# the flag would take this id, which is why sbs-off only reports it (see the docstring).
ULTRAWIDE_SETTER = uw['SETTERS']['ultrawide_enable']
assert ULTRAWIDE_SETTER in NEVER and ULTRAWIDE_SETTER not in ALLOWED_IDS
FLAG_OFF = uw['FLAG_OFF']
FLAG_ON = uw['FLAG_ON']
GETTER_BODY = uw['getter_body']()
SETTER_BODIES = {uw['setter_body'](FLAT), uw['setter_body'](SIDE_BY_SIDE)}
assert SETTER_BODIES == {bytes.fromhex('1a020800'), bytes.fromhex('1a020801')}

ULTRAWIDE_MODE = uw['ULTRAWIDE_MODE']  # 3840x1080, which side by side uses too
SWITCH_WAIT = 8.0

EXIT = {'on': 0, 'off': 0, 'already': 0, 'absent': 3, 'unknown': 4, 'failed': 4, 'refused': 5, 'no-change': 6,
        'off-ultrawide-lost': 7}


def log(message):
    print(f'xreal_ctl: {message}', file=sys.stderr, flush=True)


class SafeControl(uw['Control']):
    """xreal-ultrawide's Control, but every request is checked against the allowlist first."""

    def _exchange(self, message_id, body):
        if message_id in NEVER or message_id not in ALLOWED_IDS:
            raise PermissionError(f'message {message_id:#06x} is not allowed')
        if message_id == INPUT_MODE_SET:
            if body not in SETTER_BODIES:
                raise PermissionError(f'input-mode body {body.hex()} is not allowed')
        elif body != GETTER_BODY:
            raise PermissionError(f'getter {message_id:#06x} with body {body.hex()} is not allowed')
        return super()._exchange(message_id, body)

    def set(self, name, value):
        raise PermissionError('xreal-ultrawide setters are not allowed here')

    def set_input_mode(self, value):
        status, _, _ = self._exchange(INPUT_MODE_SET, uw['setter_body'](value))
        return status


# Everything that opens the control port builds a SafeControl.
G['Control'] = SafeControl


def state_file():
    state = os.environ.get('XDG_STATE_HOME') or str(Path.home() / '.local/state')
    return Path(state) / 'tapestry/viewer/sbs-before.json'


class Glasses:
    """What sbs-on and sbs-off need; the roots and the hold are replaceable for tests."""

    def __init__(self, machine=None, address=None, source_of=None, before=None, arm_hold=None):
        self.machine = machine or uw['Machine']()
        self.address = address or uw['GLASSES_ADDRESS']
        self.source_of = source_of or uw['ipv4']
        self.before = before or state_file()
        self.arm_hold = arm_hold or uw['arm_hold']

    def device(self, wait=True):
        return uw['wait'](self.machine.glasses, G['LINK_WAIT']) if wait else self.machine.glasses()

    def control(self, device):
        return uw['open_control'](self.machine, device, self.address, self.source_of)

    def showing(self, wide):
        """Hyprland drives the glasses, and their modes do (or don't) include 3840x1080."""
        found = self.machine.connector()
        return bool(found and found[1] and (ULTRAWIDE_MODE in found[2]) == wide)

    def read_before_state(self):
        try:
            record = json.loads(self.before.read_text())
        except (OSError, ValueError):
            return {}
        return record if isinstance(record, dict) else {}

    def read_before(self):
        mode = self.read_before_state().get('input_mode')
        return mode if mode in (FLAT, SIDE_BY_SIDE) else None

    def read_before_ultrawide(self):
        flag = self.read_before_state().get('ultrawide_enable')
        return flag if flag in (FLAG_OFF, FLAG_ON) else None

    def write_before(self, state):
        if self.before.exists():
            return
        self.before.parent.mkdir(parents=True, exist_ok=True)
        record = {'input_mode': state.get('input_mode'), 'ultrawide_enable': state.get('ultrawide_enable'),
                  'display_configuration': state.get('display_configuration'),
                  'software_version': state.get('software_version'),
                  'written': time.strftime('%Y-%m-%dT%H:%M:%S%z')}
        tmp = self.before.with_suffix('.tmp')
        tmp.write_text(json.dumps(record, indent=2) + '\n')
        tmp.replace(self.before)


def change(glasses, device, control, target):
    """Set the input mode to `target`, then wait for the signal to follow and read it back."""
    hold = glasses.arm_hold()
    log(f'panel hold: {hold}')
    log(f'setting input mode -> {target}')
    status = control.set_input_mode(target)
    if status:
        log(f'the glasses refused input mode {target} with status {status}')
        return 'refused'
    if not uw['wait'](lambda: glasses.showing(target == SIDE_BY_SIDE), SWITCH_WAIT):
        log(f'accepted, but the signal did not {"become" if target else "leave"} {ULTRAWIDE_MODE}')
        return 'no-change'
    # The glasses re-plugged their DisplayPort side: ask again on a fresh connection.
    control.close()
    fresh = glasses.control(device)
    if fresh is None:
        return 'no-change'
    try:
        mode = fresh.get('input_mode')
    finally:
        fresh.close()
    if mode != target:
        log(f'the glasses report input mode {mode} after the change')
        return 'no-change'
    return 'on' if target == SIDE_BY_SIDE else 'off'


def sbs_on(glasses):
    device = glasses.device()
    if device is None:
        log('no XREAL One-family glasses attached')
        return 'absent'
    seen = time.monotonic()
    try:
        control = glasses.control(device)
    except OSError as error:
        log(f'control port: {error}')
        return 'failed'
    if control is None:
        return 'failed'
    try:
        # As xreal-ultrawide: no mode change until the glasses have started, or their buttons can
        # stop working (seen on a One Pro).
        if control.wait_notice(uw['READY_NOTICE'], max(0.0, G['READY_WAIT'] - (time.monotonic() - seen))):
            time.sleep(G['READY_SETTLE'])
        state = uw['read_all'](control)
        log('glasses: ' + json.dumps(state, sort_keys=True))
        mode = state.get('input_mode')
        if mode not in (FLAT, SIDE_BY_SIDE):
            log(f'input mode {mode} is not a known one; not changing it')
            return 'unknown'
        glasses.write_before(state)
        if mode == SIDE_BY_SIDE:
            log('the glasses are side by side already')
            return 'already'
        return change(glasses, device, control, SIDE_BY_SIDE)
    except (OSError, TimeoutError, ConnectionError, ValueError) as error:
        log(f'control port: {error}')
        return 'failed'
    finally:
        control.close()


def ultrawide_check(glasses, device, saved):
    """After the input mode is back: is the ultrawide flag what it was before sbs-on? Reads only
    (getter 0x2825). Restoring it would take 0x2826, which is never sent (see the docstring).
    Returns 'same', 'lost' or 'unknown'."""
    if saved is None:
        return 'unknown'
    try:
        control = glasses.control(device)
    except OSError as error:
        log(f'control port (ultrawide check): {error}')
        return 'unknown'
    if control is None:
        return 'unknown'
    try:
        flag = control.get('ultrawide_enable')
    except (OSError, TimeoutError, ConnectionError, ValueError, RuntimeError) as error:
        log(f'ultrawide check: {error}')
        return 'unknown'
    finally:
        control.close()
    if flag == saved:
        log(f'ultrawide_enable is {flag}, as before sbs-on')
        return 'same'
    log(f'ultrawide_enable is {flag}, it was {saved} before sbs-on. NOT restoring it: its setter '
        f"{ULTRAWIDE_SETTER:#06x} (libexec/xreal-ultrawide SETTERS['ultrawide_enable']) is on the never-send "
        'list. Unplug and re-plug the glasses to get it back (the plugin sets it once per plug-in).')
    return 'lost'


def sbs_off(glasses):
    device = glasses.device(wait=False)
    if device is None:
        log('no glasses attached; the before-state file stays for the next sbs-off')
        return 'absent'
    target = glasses.read_before()
    target = FLAT if target is None else target
    saved_flag = glasses.read_before_ultrawide()
    try:
        control = glasses.control(device)
    except OSError as error:
        log(f'control port: {error}')
        return 'failed'
    if control is None:
        return 'failed'
    try:
        mode = control.get('input_mode')
        if mode not in (FLAT, SIDE_BY_SIDE):
            log(f'input mode {mode} is not a known one; not changing it')
            return 'unknown'
        if mode == target:
            outcome = 'already'
        else:
            outcome = change(glasses, device, control, target)
        if outcome in ('already', 'off', 'on'):
            # The input mode first, then the flag: it is only worth reading once the glasses have
            # settled in the mode they will stay in.
            control.close()
            if ultrawide_check(glasses, device, saved_flag) == 'lost' and outcome != 'on':
                outcome = 'off-ultrawide-lost'
            glasses.before.unlink(missing_ok=True)
        return outcome
    except (OSError, TimeoutError, ConnectionError, ValueError) as error:
        log(f'control port: {error}')
        return 'failed'
    finally:
        control.close()


def status(glasses):
    report = uw['status'](glasses.machine, glasses.address, glasses.source_of)
    report['before_state_file'] = str(glasses.before) if glasses.before.exists() else None
    report['before_input_mode'] = glasses.read_before()
    report['before_ultrawide_enable'] = glasses.read_before_ultrawide()
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    parser.add_argument('command', choices=['status', 'sbs-on', 'sbs-off'])
    args = parser.parse_args(argv)
    glasses = Glasses()
    if args.command == 'status':
        print(json.dumps(status(glasses), indent=2, sort_keys=True))
        return 0
    outcome = sbs_on(glasses) if args.command == 'sbs-on' else sbs_off(glasses)
    log(f'outcome: {outcome}')
    print(outcome)
    return EXIT[outcome]


if __name__ == '__main__':
    sys.exit(main())
