import unittest

from trajectory import FloorFrame, Predictor


def observation(now=1000, **fields):
    event = dict(type="observation", now_ms=now, observed_ms=now, pedestrian_id=1,
                 x=2.54, y=-0.25, vx=0, vy=0.12)
    event.update(fields)
    return event


class TrajectoryTests(unittest.TestCase):
    def setUp(self):
        self.p = Predictor(FloorFrame(0, 0, 0))

    def test_crossing(self):
        track = self.p.handle(observation())["tracks"][0]
        for sample, expected_y in zip(track["forecast"], (-0.25, -0.13, -0.01, 0.11)):
            self.assertAlmostEqual(sample["y"], expected_y)
            self.assertEqual(sample["x"], 2.54)
        self.assertEqual(track["pedestrian"]["acceleration"], {"x": 0, "y": 0})

    def test_stationary_and_parallel(self):
        for vx in (0, 0.2):
            p = Predictor(FloorFrame(0, 0, 0))
            last = p.handle(observation(vx=vx, vy=0))["tracks"][0]["forecast"][-1]
            self.assertAlmostEqual(last["x"], 2.54 + 3*vx)
            self.assertEqual(last["y"], -0.25)

    def test_calibration(self):
        p = Predictor(FloorFrame(2, 3, 90))
        state = p.handle(observation(x=1, y=2, vx=1, vy=2))["tracks"][0]["pedestrian"]
        for key, x, y in (("position", 0, 4), ("velocity", -2, 1)):
            self.assertAlmostEqual(state[key]["x"], x)
            self.assertAlmostEqual(state[key]["y"], y)

    def test_age_and_loss(self):
        self.p.handle(observation(now=1100, observed_ms=1000))
        at_limit = self.p.handle(dict(type="tick", now_ms=1300))
        self.assertAlmostEqual(at_limit["tracks"][0]["pedestrian"]["position"]["y"], -0.214)
        expired = self.p.handle(dict(type="tick", now_ms=1301))
        self.assertEqual(expired["expired_ids"], [1])
        self.assertEqual(expired["tracks"], [])
        self.assertEqual(self.p.handle(observation(1400, observed_ms=1000))["tracks"], [])

    def test_order_and_independent_ids(self):
        self.p.handle(observation())
        for ms in (999, 1000):
            result = self.p.handle(observation(1001, observed_ms=ms, x=5))
            self.assertEqual(result["status"], "duplicate_or_late")
            self.assertEqual(result["tracks"][0]["pedestrian"]["position"]["x"], 2.54)
        self.p.handle(observation(1200, pedestrian_id=2))
        result = self.p.handle(dict(type="tick", now_ms=1301))
        self.assertEqual([t["pedestrian_id"] for t in result["tracks"]], [2])

    def test_invalid_then_recover(self):
        for fields in (dict(vx=float("nan")), dict(x=1001), dict(observed_ms=1100),
                       dict(pedestrian_id=256)):
            with self.assertRaises(ValueError):
                self.p.handle(observation(**fields))
        self.assertEqual(self.p.handle(observation())["status"], "updated")


if __name__ == "__main__":
    unittest.main()
