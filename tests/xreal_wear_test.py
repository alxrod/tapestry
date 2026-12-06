"""The XREAL wear watcher's on/off decision, against seconds measured on a One Pro."""

from pathlib import Path
import runpy
import unittest

ROOT = Path(__file__).resolve().parents[1]
wear = runpy.run_path(str(ROOT / 'libexec/xreal-wear'))
WearClassifier = wear['WearClassifier']

# Per-second (gyro RMS rad/s, tilt degrees) from a session on the dev laptop, December 1, 2026.
WORN_STILL = [(0.015, 31), (0.016, 31), (0.015, 31), (0.017, 31), (0.013, 31), (0.019, 31)] * 4
WORN_MOVING = [(0.869, 35), (0.067, 34), (0.286, 26), (0.096, 31), (0.041, 29), (0.149, 30)] * 3
TAKING_OFF = [(2.433, 44), (3.141, 90), (0.482, 116)]
ON_DESK_UPSIDE_DOWN = [(0.004, 150)] * 20
PUTTING_ON = [(0.705, 154), (3.847, 69), (1.219, 6), (0.209, 28), (0.129, 30), (0.166, 31)]


def run(classifier, seconds):
    changes = []
    for i, (rms, tilt) in enumerate(seconds):
        state, _ = classifier.second(rms, tilt)
        if state:
            changes.append((i, state))
    return changes


class WearTest(unittest.TestCase):
    def test_worn_is_never_taken_for_off(self):
        self.assertEqual(run(WearClassifier(), WORN_STILL + WORN_MOVING + WORN_STILL), [])

    def test_off_and_back_on(self):
        seconds = WORN_STILL + TAKING_OFF + ON_DESK_UPSIDE_DOWN + PUTTING_ON + WORN_STILL
        changes = run(WearClassifier(), seconds)
        off_at = len(WORN_STILL) + len(TAKING_OFF) - 1
        on_at = len(WORN_STILL) + len(TAKING_OFF) + len(ON_DESK_UPSIDE_DOWN) + 2
        self.assertEqual([state for _, state in changes], ['off', 'on'])
        # Turned over: off within two seconds of lying upside down.
        self.assertLessEqual(changes[0][0] - off_at, 2)
        # On within a few seconds of being upright on the head.
        self.assertLessEqual(changes[1][0] - on_at, 4)

    def test_still_on_a_desk_the_right_way_up(self):
        seconds = WORN_STILL + [(0.004, 20)] * 12
        changes = run(WearClassifier(), seconds)
        self.assertEqual(changes, [(len(WORN_STILL) + 9, 'off')])

    def test_lid_closed_waits_a_minute_of_stillness(self):
        # Watching something with the laptop shut: as still as glasses on a desk, for 30 s.
        classifier = WearClassifier()
        classifier.lid_closed = True
        self.assertEqual(run(classifier, WORN_STILL + [(0.005, 30)] * 30 + WORN_MOVING), [])
        # Set down on the desk: off a minute later, not ten seconds.
        seconds = WORN_STILL + [(0.004, 20)] * 70
        self.assertEqual(run(classifier, seconds), [(len(WORN_STILL) + 59, 'off')])
        # The lid opened again: back to ten seconds.
        classifier = WearClassifier()
        self.assertEqual(run(classifier, [(0.005, 30)] * 12), [(9, 'off')])

    def test_a_bump_on_the_desk_is_not_put_on(self):
        classifier = WearClassifier(worn=False)
        self.assertEqual(run(classifier, [(0.004, 150), (0.02, 150), (0.481, 143), (0.004, 150)]), [])
        # Picked up the right way up for a moment: not long enough.
        self.assertEqual(run(classifier, [(0.3, 40), (0.2, 40), (0.004, 40)]), [])

    def test_the_glasses_wear_sensor_puts_them_on(self):
        classifier = WearClassifier(worn=False)
        self.assertEqual(classifier.put_on()[0], 'on')
        self.assertEqual(classifier.put_on()[0], None)
        self.assertTrue(classifier.worn)

    def test_the_wear_sensor_decides_once_it_has_spoken(self):
        classifier = WearClassifier()
        self.assertEqual(classifier.taken_off()[0], 'off')
        self.assertEqual(classifier.taken_off()[0], None)
        # Handled the right way up after coming off: not taken for a head.
        self.assertEqual(run(classifier, [(2.0, 40), (1.5, 38), (0.5, 20), (0.3, 30), (0.2, 31)]), [])
        self.assertEqual(classifier.put_on()[0], 'on')
        # Worn and still for longer than the motion-only rule allows: still on.
        self.assertEqual(run(classifier, [(0.005, 30)] * 30), [])
        # The safety net: a minute of stillness, or turned over, is off even if the sensor missed it.
        self.assertEqual(run(classifier, [(0.005, 30)] * 30), [(29, 'off')])
        classifier.put_on()
        self.assertEqual(run(classifier, [(0.004, 150)] * 3), [(1, 'off')])

    def test_features(self):
        upright = [(0.0, 0.0, 0.0, 0.0, -9.8, 0.0)] * 10
        rms, tilt = WearClassifier.features(upright)
        self.assertAlmostEqual(rms, 0.0)
        self.assertAlmostEqual(tilt, 0.0, places=3)
        over = [(0.01, 0.0, 0.0, 0.0, 9.8, 0.0)] * 10
        rms, tilt = WearClassifier.features(over)
        self.assertAlmostEqual(rms, 0.01)
        self.assertAlmostEqual(tilt, 180.0, places=3)


if __name__ == '__main__':
    unittest.main()
