"""tapestry-a11y-text's route decision, against a fake accessibility bus."""

from pathlib import Path
import runpy
import unittest

ROOT = Path(__file__).resolve().parents[1]
helper = runpy.run_path(str(ROOT / 'libexec/tapestry-a11y-text'))
run = helper['run']
landed_exactly = helper['landed_exactly']

PASSWORD = 40
ENTRY = 79
MULTI_LINE, SHOWING = 17, 25


class Field:
    """A text field: `takes(old, at, new)` is what it holds after an insert (by default the text
    put in at `at`); `sel` its selection, `caret` its caret (the end by default)."""

    def __init__(self, text='', role=ENTRY, takes=None, restores=True, states=(SHOWING,),
                 sel=None, caret=None, svc=':1.5', unreadable=False):
        self.text, self.role, self.takes, self.restores = text, role, takes, restores
        self.states, self.sel, self.svc, self.unreadable = set(states), sel, svc, unreadable
        self.caret = len(text) if caret is None else caret


class FakeA11y:
    """hypruse.a11y's functions and the bus calls the helper makes, over one app with one window."""
    PASSWORD_ROLE = PASSWORD

    def __init__(self, toolkit='GTK', fields=(), frame=True, app=True, conn_pid=100,
                 complete=True, insert_raises=False):
        self.kit, self.fields, self.frame, self.app = toolkit, list(fields), frame, app
        self.pid, self.complete, self.insert_raises = conn_pid, complete, insert_raises
        self.inserted, self.peers_seen = [], None

    def connect(self):
        return self

    def conn_pid(self, svc):
        return self.pid

    def app_for_pid(self, bus, pid, title, size):
        return (':1.5', '/root') if self.app else None

    def toolkit(self, bus, svc):
        return (self.kit, '1')

    def same_app(self, conn_pid, pid):
        return conn_pid == pid

    def window_frame_for(self, bus, svc, path, title, size, peers):
        self.peers_seen = peers
        return (':1.5', '/frame') if self.frame else None

    def editable_fields(self, bus, svc, path):
        return [(f.svc, f'/f{i}', f.role) for i, f in enumerate(self.fields)], self.complete

    def set_text(self, bus, svc, path, text):
        f = self._field(path)
        if f.restores:
            f.text = text
        return f.restores

    # The bus (connect() answers this object).
    def _field(self, path):
        return self.fields[int(path[2:])]

    def prop(self, svc, path, iface, name):
        f = self._field(path)
        if f.unreadable:
            raise TimeoutError
        return {'CharacterCount': len(f.text), 'CaretOffset': f.caret}[name]

    def call(self, svc, path, iface, method, sig='', *args):
        f = self._field(path)
        if method == 'GetState':
            return [[sum(1 << b for b in f.states if b < 32), sum(1 << (b - 32) for b in f.states if b >= 32)]]
        if method == 'GetText':
            return [f.text]
        if method == 'GetNSelections':
            return [1 if f.sel else 0]
        if method == 'GetSelection':
            return list(f.sel)
        if method == 'DeleteText':
            a, b = int(args[0]), int(args[1])
            f.text, f.sel = f.text[:a] + f.text[b:], None
            return [True]
        if method == 'InsertText':
            if self.insert_raises:
                raise TimeoutError
            at, new = int(args[0]), args[1]
            self.inserted.append((at, new))
            f.text = f.takes(f.text, at, new) if f.takes else f.text[:at] + new + f.text[at:]
            return [True]
        raise AssertionError(method)


def request(text='hello', clients=None):
    return {'address': '0xa', 'text': text, 'clients': clients if clients is not None else [
        {'address': '0xa', 'pid': 100, 'title': 'Notes', 'size': [800, 600]},
        {'address': '0xb', 'pid': 100, 'title': 'Other', 'size': [400, 300]},
        {'address': '0xc', 'pid': 200, 'title': 'Notes', 'size': [800, 600]}]}


class Routes(unittest.TestCase):
    def test_gtk_one_field_lands_exactly(self):
        bus = FakeA11y('GTK', [Field('ab')])
        self.assertEqual(run(request('XYZ' * 1000), bus)['result'], 'exact')
        self.assertEqual(bus.inserted, [(2, 'XYZ' * 1000)])  # the whole text in one call, at the caret

    def test_gtk3_and_qt_count(self):
        for kit in ('gtk', 'Qt'):
            self.assertEqual(run(request(), FakeA11y(kit, [Field()]))['result'], 'exact', kit)

    def test_chrome_and_firefox_are_skipped_untouched(self):
        for kit in ('Chromium', 'Gecko', ''):
            bus = FakeA11y(kit, [Field()])
            self.assertEqual(run(request(), bus)['result'], 'skip', kit)
            self.assertEqual(bus.inserted, [])

    def test_only_one_field_is_surely_the_one(self):
        for fields in ([], [Field(), Field()]):
            bus = FakeA11y('GTK', fields)
            self.assertEqual(run(request(), bus)['result'], 'skip')
            self.assertEqual(bus.inserted, [])

    def test_only_showing_fields_count(self):
        # A field on a hidden notebook page is editable too, but nobody means it.
        bus = FakeA11y('GTK', [Field(states=()), Field('ab')])
        self.assertEqual(run(request(), bus)['result'], 'exact')
        self.assertEqual(bus.fields[1].text, 'abhello')
        bus = FakeA11y('GTK', [Field(states=())])
        self.assertEqual(run(request(), bus)['result'], 'skip')
        self.assertEqual(bus.inserted, [])

    def test_line_breaks_are_removed_for_a_one_line_field(self):
        field = Field('')
        answer = run(request('a\nb\r\nc'), FakeA11y('GTK', [field]))
        self.assertEqual((answer['result'], field.text), ('exact', 'abc'))
        self.assertIn('line breaks removed', answer['why'])
        bus = FakeA11y('GTK', [Field()])
        self.assertEqual(run(request('\n'), bus)['result'], 'skip')  # keys press Return for it
        self.assertEqual(bus.inserted, [])
        field = Field('', states=(SHOWING, MULTI_LINE))
        self.assertEqual(run(request('a\nb'), FakeA11y('GTK', [field]))['result'], 'exact')
        self.assertEqual(field.text, 'a\nb')

    def test_a_password_field_is_left_alone(self):
        bus = FakeA11y('GTK', [Field(role=PASSWORD)])
        self.assertEqual(run(request(), bus)['result'], 'skip')
        self.assertEqual(bus.inserted, [])

    def test_unproven_window_or_root_or_walk(self):
        for bus in (FakeA11y(frame=False, fields=[Field()]), FakeA11y(app=False, fields=[Field()]),
                    FakeA11y(conn_pid=999, fields=[Field()]), FakeA11y(complete=False, fields=[Field()])):
            self.assertEqual(run(request(), bus)['result'], 'skip')
            self.assertEqual(bus.inserted, [])

    def test_peers_are_the_same_process_other_windows(self):
        bus = FakeA11y('GTK', [Field()])
        run(request(), bus)
        self.assertEqual(bus.peers_seen, [('Other', (400, 300))])

    def test_a_selection_is_replaced_as_typing_would(self):
        # A GTK entry starts with all its text selected; a save dialog selects the name's stem.
        bus = FakeA11y('GTK', [Field('Untitled.txt', sel=(0, 8))])
        self.assertEqual(run(request('report'), bus)['result'], 'exact')
        self.assertEqual(bus.fields[0].text, 'report.txt')
        self.assertEqual(bus.inserted, [(0, 'report')])
        bus = FakeA11y('Qt', [Field('old', sel=(3, 0))])  # a selection made backwards
        self.assertEqual(run(request('new'), bus)['result'], 'exact')
        self.assertEqual(bus.fields[0].text, 'new')

    def test_a_selection_replaced_wrongly_is_put_back(self):
        field = Field('old text', sel=(0, 3), takes=lambda old, at, new: old + new)  # ignores `at`
        bus = FakeA11y('GTK', [field])
        self.assertEqual(run(request('new'), bus)['result'], 'restored')
        self.assertEqual(field.text, 'old text')

    def test_a_qt_quick_paragraph_separator_is_the_newline(self):
        field = Field('ab', takes=lambda old, at, new: old[:at] + new.replace('\n', '\u2029') + old[at:], states=(SHOWING, MULTI_LINE))
        self.assertEqual(run(request('l1\nl2'), FakeA11y('Qt', [field]))['result'], 'exact')
        field = Field('ab', sel=(0, 2), takes=lambda old, at, new: old[:at] + new.replace('\n', '\u2029') + old[at:], states=(SHOWING, MULTI_LINE))
        self.assertEqual(run(request('l1\nl2'), FakeA11y('Qt', [field]))['result'], 'exact')

    def test_qt_offsets_are_utf16_units(self):
        # "😀ab old": Qt reports the selection of "old" as 5..8, GTK as 4..7.
        bus = FakeA11y('Qt', [Field('😀ab old', sel=(5, 8),
                                    takes=lambda old, at, new: old[:4] + new + old[4:])])
        bus.fields[0].text = '😀ab old'
        real = bus.call
        def call(svc, path, iface, method, sig='', *args):  # Qt's DeleteText takes UTF-16 units too
            if method == 'DeleteText':
                f = bus.fields[0]
                f.text, f.sel = f.text[:4], None
                return [True]
            return real(svc, path, iface, method, sig, *args)
        bus.call = call
        self.assertEqual(run(request('NEW'), bus)['result'], 'exact')
        self.assertEqual(bus.fields[0].text, '😀ab NEW')
        bus = FakeA11y('GTK', [Field('😀ab old', sel=(4, 7))])
        self.assertEqual(run(request('NEW'), bus)['result'], 'exact')
        self.assertEqual(bus.fields[0].text, '😀ab NEW')

    def test_a_failure_mid_replace_is_put_back(self):
        field = Field('old', sel=(0, 3))
        bus = FakeA11y('GTK', [field], insert_raises=True)  # deleted, then the insert fails
        self.assertEqual(run(request('new'), bus)['result'], 'restored')
        self.assertEqual(field.text, 'old')

    def test_a_qt_field_that_doesnt_say_is_tried_whole_first(self):
        # Qt Quick's TextArea reads a break back as U+2029: multi-line, so it keeps them.
        area = Field('ab', takes=lambda old, at, new: old[:at] + new.replace('\n', '\u2029') + old[at:])
        answer = run(request('l1\nl2'), FakeA11y('Qt', [area]))
        self.assertEqual((answer['result'], answer['why'], area.text), ('exact', '', 'abl1\u2029l2'))
        # Qt Quick's TextField keeps a literal break; a QLineEdit drops it: put back, then flat.
        for takes in (None, lambda old, at, new: old[:at] + new.replace('\n', '') + old[at:]):
            field = Field('ab', sel=(0, 2), takes=takes)
            answer = run(request('l1\nl2'), FakeA11y('Qt', [field]))
            self.assertEqual((answer['result'], field.text), ('exact', 'l1l2'))
            self.assertIn('line breaks removed', answer['why'])
        # A put-back that doesn't hold stops there.
        field = Field('ab', restores=False)
        self.assertEqual(run(request('l1\nl2'), FakeA11y('Qt', [field]))['result'], 'stuck')

    def test_inserted_at_the_caret(self):
        bus = FakeA11y('Qt', [Field('ab', caret=0)])
        self.assertEqual(run(request('X'), bus)['result'], 'exact')
        self.assertEqual(bus.fields[0].text, 'Xab')

    def test_an_unreadable_field_is_never_taken_for_empty(self):
        bus = FakeA11y('GTK', [Field('keep', unreadable=True)])
        self.assertEqual(run(request(), bus)['result'], 'skip')  # failed before sending: nothing sent
        self.assertEqual(bus.inserted, [])

    def test_a_read_failing_after_the_insert_is_stuck(self):
        field = Field('ab')
        bus = FakeA11y('GTK', [field])
        real = bus.call
        def call(svc, path, iface, method, sig='', *args):
            out = real(svc, path, iface, method, sig, *args)
            if method == 'InsertText':
                field.unreadable = True
            return out
        bus.call = call
        self.assertEqual(run(request(), bus)['result'], 'stuck')

    def test_a_field_from_another_process_means_skip(self):
        # A GTK 3 window with a URL entry and a web view's page with an input: the agent may mean
        # the page's, so the window's own one field isn't surely it.
        for fields in ([Field('url'), Field('web', svc=':1.9')], [Field(svc=':1.9')]):
            bus = FakeA11y('GTK', fields)
            self.assertEqual(run(request(), bus)['result'], 'skip')
            self.assertEqual(bus.inserted, [])

    def test_the_toolkit_is_named_alike(self):
        self.assertEqual(run(request(), FakeA11y('gtk', [Field()]))['toolkit'], 'GTK')
        self.assertEqual(run(request(), FakeA11y('Qt', [Field()]))['toolkit'], 'Qt')

    def test_nothing_landed_is_unchanged(self):
        bus = FakeA11y('GTK', [Field('ab', takes=lambda old, at, new: old)])
        self.assertEqual(run(request(), bus)['result'], 'unchanged')

    def test_other_text_is_put_back_and_stops(self):
        field = Field('ab', takes=lambda old, at, new: old + new.replace('\n', ' '), states=(SHOWING, MULTI_LINE))
        self.assertEqual(run(request('a\nb'), FakeA11y('Qt', [field]))['result'], 'restored')
        self.assertEqual(field.text, 'ab')

    def test_a_put_back_that_doesnt_hold_is_stuck(self):
        field = Field('ab', takes=lambda old, at, new: old + new[:2], restores=False)
        self.assertEqual(run(request(), FakeA11y('GTK', [field]))['result'], 'stuck')

    def test_a_failure_after_sending_is_stuck_not_skip(self):
        # Skip would let the caller send the text again; it is put back if it can be, else stuck. on top of what may have landed.
        self.assertEqual(run(request(), FakeA11y('GTK', [Field('ab', sel=(0, 2), restores=False)], insert_raises=True))['result'], 'stuck')

    def test_no_window_or_text(self):
        self.assertEqual(run(request(clients=[]), FakeA11y(fields=[Field()]))['result'], 'skip')
        self.assertEqual(run(request(text=''), FakeA11y(fields=[Field()]))['result'], 'skip')


class Landing(unittest.TestCase):
    def test_inserted_at_one_place(self):
        self.assertTrue(landed_exactly('ac', 'abc', 'b'))
        self.assertTrue(landed_exactly('', 'x', 'x'))
        self.assertTrue(landed_exactly('aa', 'aaa', 'a'))
        self.assertFalse(landed_exactly('ac', 'abbc', 'b'))
        self.assertFalse(landed_exactly('ac', 'xbc', 'b'))
        self.assertFalse(landed_exactly('ab', 'ab', ''))  # nothing inserted isn't landing


if __name__ == '__main__':
    unittest.main()
