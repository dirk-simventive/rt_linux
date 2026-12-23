"""Exercise the paired capture protocol without a camera or GUI."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import pair


class CameraSelection(unittest.TestCase):
    def test_modes(self):
        for argv, expected in [([], "both"), (["both"], "both"), (["single"], "single"),
                               (["dual"], "dual"), (["--single"], "single"), (["--dual"], "dual")]:
            with self.subTest(argv=argv):
                self.assertEqual(pair.parse_args(argv).camera, expected)
        self.assertEqual(pair.parse_args(["--single", "--frames", "60"]).frames, 60)

    def test_conflicting_modes(self):
        for argv in (["--single", "--dual"], ["both", "--single"], ["--dual", "single"]):
            with self.subTest(argv=argv), patch("sys.stderr"), self.assertRaises(SystemExit) as error:
                pair.parse_args(argv)
            self.assertEqual(error.exception.code, 2)


class PairedCapture(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.single, self.dual = Mock(), Mock()

    def run_events(self, events):
        def receive(*_):
            channel, message = next(events)
            channel.recv.return_value = message
            return [channel], [], []

        with patch.object(pair.select, "select", receive):
            pair.coordinate([self.single, self.dual], self.root)

    def test_both_required(self):
        a, b = self.single, self.dual

        def events():
            yield a, b"ready"
            yield a, b"record"
            self.assertFalse(list(self.root.iterdir()))
            yield b, b"ready"
            yield b, b"record"
            start = a.sendall.call_args.args[0]
            self.assertTrue(start.startswith(b"start "))
            self.assertEqual(start, b.sendall.call_args.args[0])
            yield a, b"record"
            yield b, b"done"
            yield a, b"quit"
            self.assertTrue(next(self.root.iterdir()).name.startswith(".pending-"))
            yield a, b"done"

        self.run_events(events())
        self.assertEqual([p.name for p in self.root.iterdir()],
                         [self.single.sendall.call_args_list[1].args[0].decode().split()[2]])
        for viewer in (a, b):
            self.assertEqual([c.args[0].split()[0] for c in viewer.sendall.call_args_list],
                             [b"ready", b"start", b"saved", b"quit"])

    def test_disconnect_leaves_incomplete_pair_hidden(self):
        a, b = self.single, self.dual
        with self.assertRaises(ConnectionError):
            self.run_events(iter([(a, b"ready"), (b, b"ready"), (a, b"record"),
                                  (a, b"done"), (b, b"")]))
        self.assertTrue(next(self.root.iterdir()).name.startswith(".pending-"))


if __name__ == "__main__":
    unittest.main()
