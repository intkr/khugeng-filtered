import unittest
from dataclasses import replace

from ..app.config import AlgorithmType, LostnessConfig
from ..app.runtime import LostnessRuntime
from ..app.types import IntentMode, IntentState, TelemetryFrame, Vec3


class GoalProgressTests(unittest.TestCase):
    def setUp(self):
        self.runtime = LostnessRuntime(LostnessConfig(algorithm=AlgorithmType.GOAL_PROGRESS))

    def tick(self, t, *, goal="tower", epoch=1, distance=None, yaw=None, session="s"):
        frame = TelemetryFrame(
            session, t, float(t), Vec3(t * 200, 0, 0), Vec3(200, 0, 0),
            t * 90 if yaw is None else yaw, 0, None,
            {goal: 10000 + t * 200 if distance is None else distance} if goal else {},
        )
        intent = IntentState(session, t, float(t),
                             IntentMode.COMMITTED if goal else IntentMode.EXPLORING, goal, epoch)
        return frame, intent

    def update(self, t, **kwargs):
        return self.runtime.update(*self.tick(t, **kwargs))

    def test_marked_behaviour_and_recovery_within_one_goal(self):
        for t in range(12):
            result = self.update(t)
        self.assertTrue(result.is_lost)
        # Move directly back towards the objective with a steady view.
        for t in range(12, 29):
            result = self.update(t, distance=12200 - (t - 11) * 200, yaw=990)
        self.assertTrue(result.enabled)
        self.assertFalse(result.is_lost)

    def test_stale_input_and_goal_boundaries(self):
        for t in range(8):
            last = self.update(t)
        self.assertEqual(self.update(5, goal=None), last)
        self.assertFalse(self.update(8, epoch=2).enabled)
        frame, intent = self.tick(9, goal="old", epoch=1)
        result = self.runtime.update(frame, replace(intent, based_on_sequence=7))
        self.assertEqual((result.goal_id, result.goal_epoch), ("tower", 2))
        self.assertFalse(self.update(10, goal=None, epoch=2).enabled)
        self.assertTrue(self.update(11, epoch=2).in_grace_period)

    def test_invalid_route_gap_and_sessions(self):
        for t in range(8):
            last = self.update(t)
        self.assertTrue(last.enabled)
        self.assertFalse(self.update(8, session="new").enabled)
        self.assertFalse(self.update(8, distance=-1).enabled)
        self.assertFalse(self.update(9).enabled)
        for t in range(10, 16):
            last = self.update(t)
        self.assertTrue(last.enabled)
        self.assertFalse(self.update(30).enabled)
        self.runtime.reset("s")
        self.assertTrue(self.update(0).in_grace_period)
