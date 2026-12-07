#!/usr/bin/env python3
"""Turn XREAL One-family glasses' 3D (side-by-side) input mode on and off, for the viewer spike.

    xreal_ctl.py status     read-only: the glasses' getters and their connector, as JSON
    xreal_ctl.py sbs-on     input mode 1 (side by side): their signal becomes 3840x1080, the left
                            half to the left eye
    xreal_ctl.py sbs-off    back to the input mode they had before the first sbs-on (flat if
                            unknown), from the before-state file; then turns the ultrawide flag
                            back on if sbs-on lost it (0x2826, restore only: see below)

It speaks the glasses' control port (TCP 52999 on 169.254.2.1, over their USB network link)
through libexec/xreal-ultrawide's own framing, connection and sysfs code, loaded from this
checkout or the installed package. It can send exactly these, and SafeControl refuses
anything else before a byte leaves:

- the read-only getters xreal-ultrawide already reads (GETTERS there, 0x2821 among them: the
  input mode, 0 flat and 1 side by side);
- the input-mode setter 0x2822 with the body `1a 02 08 01` (on) or `1a 02 08 00` (off). The id
  and the body come from pablo-collantes/xreal-spatial-desk (MIT), not from tests on our glasses.

Never 0x2711, never 0x275F, nothing firmware, reboot or calibration, and never the HID interface.
0x2826 (the ultrawide flag's setter) is not on the allowlist either, and SafeControl refuses it
like anything else; the one exception is below.

sbs-on writes the before-state file (~/.local/state/tapestry/viewer/sbs-before.json) before it
changes anything, and only when there isn't one already, so after a crash it still holds what the
glasses had before the viewer first touched them: input_mode, ultrawide_enable and
display_configuration. sbs-off restores the input mode, then the ultrawide flag (below), and
deletes the file. Like the ultrawide switch, a mode change re-plugs the glasses' DisplayPort side
for about 1.6 s, so both ask the plugin to keep the laptop panel off through it
(`hyprctl tapestry-xreal-hold`).

The ultrawide flag. On a One Pro (2026-12-06) sbs-on flipped ultrawide_enable 1 -> 0 and sbs-off
left it at 0, and the plugin's one-shot only sets it once per plug-in ("already handled for this
attach"). The owner approved (2026-12-06 22:08 America/New_York) sending 0x2826 for one purpose
only: to turn ultrawide_enable back ON after a viewer run. So:

- 0x2826 is RESTORE_ONLY_ID, a constant kept apart from the allowlist. check_ids() fails the import
  if it (or 0x2711 or 0x275F) is ever on the allowlist, and SafeControl._exchange refuses it.
- restore_ultrawide() is the only code that sends it, with the only body it may carry,
  RESTORE_BODY = setter_body(FLAG_ON) = `1a 02 08 01`: exactly what libexec/xreal-ultrawide's
  `switch()` sends with `control.set('ultrawide_enable', FLAG_ON)`. There is no value argument;
  value 0 is never sent.
- Only sbs-off calls it, after the input mode is back, and it sends only when the before-state
  says ultrawide_enable 1 and fresh getter reads (0x2825, 0x2821, 0x275E) say the flag is 0, the
  input mode is flat (the before-state's mode) and display_configuration is the before-state's.
  Otherwise it sends nothing (a flag that is still 1, a before-state of 0, side by side ...).
- Before the send it lets the glasses settle (as the plugin does) and arms the panel hold; after
  it, it waits up to RESTORE_WAIT (10 s) for the connector to offer 3840x1080 again, then re-reads
  0x2825 and 0x275E on a fresh connection. Restored when the flag reads 1 or the connector offers
  3840x1080 again; otherwise (refused, an error, still 0 after the wait) sbs-off exits 7
  (`off-ultrawide-lost`) and the launcher tells the wearer to re-plug the glasses.

Exit codes: 0 done (or already so, including a restored ultrawide flag), 3 no glasses, 4 something
unexpected (unknown mode, a read failed: nothing was sent), 5 the glasses refused, 6 accepted but
the signal didn't change, 7 the input mode is back but the ultrawide flag isn't what it was and
the restore didn't bring it back (see above).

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
# Never sent by anything here.
BLOCKED = frozenset({0x2711, 0x275F})
# The ultrawide flag's setter, as the plugin sends it (libexec/xreal-ultrawide SETTERS). Not on the
# allowlist: only restore_ultrawide() sends it, and only to turn the flag back on (see the docstring).
ULTRAWIDE_SETTER = uw['SETTERS']['ultrawide_enable']
RESTORE_ONLY_ID = 0x2826
# What the general path (SafeControl._exchange) refuses even if it were allowlisted.
NEVER = BLOCKED | {RESTORE_ONLY_ID}


def check_ids(allowed, restore_only, setter):
    """The load-time guard: nothing blocked or restore-only on the allowlist, and the restore-only
    id is the plugin's ultrawide setter and nothing else. Raises, so `python -O` keeps it."""
    if allowed & BLOCKED:
        raise RuntimeError(f'blocked ids on the allowlist: {sorted(map(hex, allowed & BLOCKED))}')
    if restore_only in allowed:
        raise RuntimeError(f'{restore_only:#06x} is restore-only and must not be on the allowlist')
    if restore_only != 0x2826 or setter != restore_only:
        raise RuntimeError(f'the restore-only id is {restore_only:#06x}, the plugin\'s ultrawide setter {setter:#06x}')
    if restore_only in BLOCKED:
        raise RuntimeError('the restore-only id is blocked')


check_ids(ALLOWED_IDS, RESTORE_ONLY_ID, ULTRAWIDE_SETTER)
FLAG_OFF = uw['FLAG_OFF']
FLAG_ON = uw['FLAG_ON']
GETTER_BODY = uw['getter_body']()
SETTER_BODIES = {uw['setter_body'](FLAT), uw['setter_body'](SIDE_BY_SIDE)}
if SETTER_BODIES != {bytes.fromhex('1a020800'), bytes.fromhex('1a020801')}:
    raise RuntimeError('unexpected input-mode bodies')
# The one body 0x2826 may carry: ultrawide_enable = 1, encoded as Control.set does it.
RESTORE_BODY = uw['setter_body'](FLAG_ON)
if FLAG_ON != 1 or RESTORE_BODY != bytes.fromhex('1a020801'):
    raise RuntimeError(f'unexpected ultrawide restore body {RESTORE_BODY.hex()}')

ULTRAWIDE_MODE = uw['ULTRAWIDE_MODE']  # 3840x1080, which side by side uses too
SWITCH_WAIT = 8.0
# After the restore: how long the glasses get to offer 3840x1080 again.
RESTORE_WAIT = 10.0
# Before it: the plugin's settle between a mode change and the flag (the One Pro went black when
# the flag came about 1 s after a re-plug; 3 s or more later it worked).
FLAG_SETTLE = uw['FLAG_SETTLE']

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


def read_flag_state(glasses, device):
    """Fresh getter reads after the input mode is back: (input_mode, ultrawide_enable,
    display_configuration). Getters only."""
    control = glasses.control(device)
    if control is None:
        raise ConnectionError('no control connection')
    try:
        return (control.get('input_mode'), control.get('ultrawide_enable'),
                control.get('display_configuration'))
    finally:
        control.close()


def restore_ultrawide(glasses, device, saved, changed):
    """After sbs-off put the input mode back: turn the ultrawide flag back on if sbs-on lost it.
    The ONLY code that sends 0x2826, and only RESTORE_BODY (ultrawide_enable = 1), and only when
    the before-state said 1 and fresh reads say 0, flat, and the same display configuration.
    Returns 'same' (nothing to do), 'restored', 'lost' (not restored: sbs-off exits 7) or
    'unknown' (no before-state flag, or the reads failed: nothing sent)."""
    if saved is None:
        return 'unknown'
    try:
        mode, flag, configuration = read_flag_state(glasses, device)
    except (OSError, TimeoutError, ConnectionError, ValueError, RuntimeError) as error:
        log(f'ultrawide check: {error}')
        return 'unknown'
    log(f'after sbs-off: input_mode {mode}, ultrawide_enable {flag}, display_configuration {configuration}')
    if flag == saved:
        log(f'ultrawide_enable is {flag}, as before sbs-on')
        return 'same'
    expected = glasses.read_before_state().get('display_configuration')
    if saved != FLAG_ON or flag != FLAG_OFF or mode != FLAT or configuration is None \
            or configuration != expected:
        log(f'ultrawide_enable is {flag}, it was {saved} before sbs-on; not restoring it (only 0 -> 1 in '
            f'flat mode at the before-state\'s display configuration {expected}). Unplug and re-plug the '
            'glasses to get it back.')
        return 'lost'
    if changed:
        # As the plugin: the flag only once the glasses have settled after the mode change's re-plug.
        time.sleep(FLAG_SETTLE)
    try:
        control = glasses.control(device)
    except OSError as error:
        log(f'control port (ultrawide restore): {error}')
        return 'lost'
    if control is None:
        return 'lost'
    try:
        # Read again right before the send: still 0, still flat.
        if control.get('ultrawide_enable') != FLAG_OFF or control.get('input_mode') != FLAT:
            log('the glasses changed while settling; not restoring ultrawide_enable')
            return 'lost'
        log(f'panel hold: {glasses.arm_hold()}')
        log(f'restoring ultrawide_enable {FLAG_OFF} -> {FLAG_ON} ({RESTORE_ONLY_ID:#06x} {RESTORE_BODY.hex()})')
        # Past SafeControl's allowlist on purpose: the restore-only id with its one fixed body.
        status, _, _ = uw['Control']._exchange(control, RESTORE_ONLY_ID, RESTORE_BODY)
    except (OSError, TimeoutError, ConnectionError, ValueError, RuntimeError) as error:
        log(f'ultrawide restore: {error}')
        return 'lost'
    finally:
        control.close()
    if status:
        log(f'the glasses refused ultrawide_enable={FLAG_ON} with status {status}')
        return 'lost'
    shown = bool(uw['wait'](lambda: glasses.showing(True), RESTORE_WAIT))
    found = glasses.machine.connector()
    modes = found[2] if found else []
    log(f'connector {found[0].name if found else None}: '
        f'{"offers" if shown else f"after {RESTORE_WAIT:g} s still does not offer"} {ULTRAWIDE_MODE} '
        f'(modes {" ".join(sorted(set(modes)))})')
    flag = configuration = None
    try:
        _, flag, configuration = read_flag_state(glasses, device)
    except (OSError, TimeoutError, ConnectionError, ValueError, RuntimeError) as error:
        log(f'ultrawide re-read: {error}')
    log(f'after the restore: ultrawide_enable {flag}, display_configuration {configuration}')
    if flag == FLAG_ON or shown:
        return 'restored'
    log(f'timed out: ultrawide_enable is still {flag} and no {ULTRAWIDE_MODE} after {RESTORE_WAIT:g} s. '
        'Unplug and re-plug the glasses to get it back.')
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
            flag = restore_ultrawide(glasses, device, saved_flag, outcome == 'off')
            if flag == 'lost' and outcome != 'on':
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
