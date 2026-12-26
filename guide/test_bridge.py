import unittest
from unittest.mock import patch

from bridge import Controller, pad_state
from request import resolve
from tags import cv2, np, family
from tracking import decide


def scene(rotation=0):
    frame = np.full((1024, 1000), 255, np.uint8)
    robot = cv2.aruco.generateImageMarker(family, 0, 36)
    frame[702:738, 482:518] = np.rot90(robot, rotation)
    frame[204:276, 464:536] = cv2.aruco.generateImageMarker(family, 1, 72)
    return frame, np.full_like(frame, 255)


class Pad:
    def __init__(self):
        self.written = []
        self.online = 1

    def reset_input_buffer(self):
        pass

    def write(self, data):
        self.written.append(data)

    def readline(self, _):
        if self.written[-1] == b"status\n":
            return (f"PAD v=1 joy=1 guide=1 link={self.online} base=1 motors=1 remote=1 "
                    "output=idle stop=0 ticket=abcdef01\n").encode()
        if self.written[-1] == b"stop\n":
            return b"PAD stopped\n"
        return b"PAD accepted\n"


class GuideTest(unittest.TestCase):
    def test_robot_name(self):
        self.assertEqual(resolve("うりぼっと、こっちに来て"), "come")
        self.assertEqual(resolve("うりぼっと、止まって"), "stop")
        for invalid in ("うりぼっと", "うりぼっと、", "うりぼっと、前進"):
            with self.assertRaises(ValueError):
                resolve(invalid)

    def test_directions(self):
        for i, cmd in enumerate("FRBL"):
            frame, empty = scene(i)
            self.assertEqual(decide(frame, empty).step, cmd)
            self.assertFalse(decide(empty, empty).step)
            self.assertFalse(decide(frame, None).step)

    def test_obstacle(self):
        frame, empty = scene()
        frame[550:570, 490:510] = 0
        self.assertFalse(decide(frame, empty).step)
        self.assertFalse(decide(frame, empty, "report").step)
        self.assertEqual(decide(frame, empty, "right").step, "R")
        self.assertEqual(decide(frame, empty, "left").step, "L")
        frame[715:735, 620:640] = 0
        self.assertFalse(decide(frame, empty, "right").step)

    def test_no_camera_or_link(self):
        pad = Pad()
        self.assertTrue(pad_state(pad)["base"] == "1")
        self.assertFalse(Controller(pad).request("come")["accepted"])
        pad.online = 0
        controller = Controller(pad, True, scene()[1])
        self.assertFalse(controller.request("come")["accepted"])
        self.assertFalse(controller.request("raw")["accepted"])
        self.assertTrue(all(x == b"status\n" for x in pad.written))

    @patch("bridge.time.monotonic", return_value=1000)
    @patch("bridge.take")
    def test_feedback_stop_and_stale(self, take, clock):
        frame, empty = scene()
        pad = Pad()
        c = Controller(pad, True, empty)
        self.assertTrue(c.request("come")["accepted"])
        take.return_value = (1000, frame)
        c.tick()
        self.assertEqual(pad.written[-1], b"step abcdef01 F\n")
        take.return_value = (1000.03, empty)
        c.tick()
        self.assertFalse(c.running)
        self.assertEqual(pad.written[-1], b"stop\n")
        c.request("come")
        take.return_value = (999, frame)
        c.tick()
        self.assertFalse(c.running)
        self.assertEqual(pad.written[-1], b"stop\n")
