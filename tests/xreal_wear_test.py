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

# From the dev laptop, December 6, 2026. Worn and sitting still: quieter than the glasses on a desk
# often are. Seconds like these turned the glasses off four times that morning.
SITTING_STILL = [(0.0075, 43.9), (0.0081, 43.8), (0.0067, 43.9), (0.0071, 43.9), (0.0061, 43.9),
                 (0.0073, 43.9), (0.0071, 43.9), (0.0071, 43.9), (0.0072, 43.8), (0.0066, 43.9),
                 (0.0067, 43.9), (0.0055, 43.8), (0.0073, 43.8), (0.0065, 43.8), (0.0062, 43.8)]
# Each removal below is the seconds up to the one the sensor's "taken off" came in (taken_off() is
# called a second later, before the next one ends), then the seconds that follow.
# Worn, then the sensor said "taken off" with nothing moving; it was put on again by hand after.
SENSOR_WRONG = ([(0.1924, 41.7), (0.3129, 41.2), (0.1153, 41.9), (0.0807, 42.1),
                 (0.0548, 42.4), (0.0301, 42.4), (0.0301, 42.0), (0.0122, 41.5)],
                [(0.0097, 41.4), (0.0078, 41.4), (0.0102, 41.4), (0.3144, 41.3)])
# Taken off the usual way: fast.
REMOVED = ([(0.0088, 42.0), (0.0067, 41.8), (0.0055, 41.7), (0.0061, 41.7),
            (0.0061, 41.7), (0.1447, 41.9), (0.4881, 42.1), (1.6686, 22.3)],
           [(2.7685, 29.2), (1.4220, 7.8), (0.4183, 15.9)])
# Taken off slowly and lowered (December 2): the angle tells, not the speed.
REMOVED_GENTLY = ([(0.0324, 29.6), (0.0212, 29.0), (0.0259, 28.1), (0.0163, 28.0),
                   (0.0284, 28.6), (0.0807, 28.3), (0.2984, 20.8), (0.3507, 21.2)],
                  [(0.1885, 30.8), (0.4505, 26.4), (0.1748, 8.1)])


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

    def test_sitting_still_is_never_taken_off(self):
        # Minutes of it, before the wear sensor has spoken and after.
        self.assertEqual(run(WearClassifier(), SITTING_STILL * 20), [])
        classifier = WearClassifier()
        classifier.put_on()
        self.assertEqual(run(classifier, SITTING_STILL * 20), [])

    def test_still_on_a_desk_the_right_way_up_is_not_a_removal_either(self):
        # Stillness can't tell a desk from a still head, so without the wear sensor the glasses
        # stay on until turned over or worn again.
        self.assertEqual(run(WearClassifier(), WORN_STILL + [(0.004, 20)] * 120), [])

    def sensor_says_taken_off(self, removal):
        before, after = removal
        classifier = WearClassifier()
        classifier.put_on()
        self.assertEqual(run(classifier, before), [])
        return classifier, classifier.taken_off(), after

    def test_the_sensor_needs_a_removal_to_turn_them_off(self):
        classifier, (state, reason), after = self.sensor_says_taken_off(SENSOR_WRONG)
        self.assertEqual(state, None)
        self.assertEqual(run(classifier, after[:-1]), [])
        state, reason = classifier.second(*after[-1])
        self.assertEqual(state, None)
        self.assertIn('no removal', reason)
        self.assertTrue(classifier.worn)
        # It no longer waits on that word: later stillness changes nothing.
        self.assertEqual(run(classifier, SITTING_STILL * 4), [])

    def test_a_fast_removal_beside_the_sensor_turns_them_off_at_once(self):
        classifier, (state, reason), _ = self.sensor_says_taken_off(REMOVED)
        self.assertEqual(state, 'off')
        self.assertIn('rad/s', reason)

    def test_a_gentle_removal_turns_them_off_by_its_angle(self):
        classifier, (state, _), after = self.sensor_says_taken_off(REMOVED_GENTLY)
        self.assertEqual(state, None)
        self.assertEqual(run(classifier, after), [(2, 'off')])

    def test_put_on_again_before_the_removal_shows(self):
        classifier, (state, _), after = self.sensor_says_taken_off(REMOVED_GENTLY)
        self.assertEqual(classifier.put_on()[0], None)
        self.assertEqual(run(classifier, after), [])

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
        run(classifier, REMOVED[0])
        self.assertEqual(classifier.taken_off()[0], 'off')
        self.assertEqual(classifier.taken_off()[0], None)
        # Handled the right way up after coming off: not taken for a head.
        self.assertEqual(run(classifier, [(2.0, 40), (1.5, 38), (0.5, 20), (0.3, 30), (0.2, 31)]), [])
        self.assertEqual(classifier.put_on()[0], 'on')
        # The safety net: turned over is off even if the sensor missed it.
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
