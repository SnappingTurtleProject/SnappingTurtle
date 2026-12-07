import os
from pathlib import Path
import subprocess
import unittest

import chess


ENGINE = Path(
    os.environ.get(
        "SNAPPING_TURTLE_ENGINE_PATH",
        Path(__file__).with_name(
            "snapping-turtle.exe" if os.name == "nt" else "snapping-turtle"
        ),
    )
)


@unittest.skipUnless(ENGINE.is_file(), "Build Snapping Turtle before testing")
class SnappingTurtleUciTests(unittest.TestCase):
    def setUp(self):
        self.engine = subprocess.Popen(
            [str(ENGINE)],
            cwd=ENGINE.parent,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
        )
        self.send("uci")
        uci_lines = self.read_until("uciok")
        self.assertTrue(
            any("id name Snapping Turtle 1.0" in line for line in uci_lines)
        )
        self.send("isready")
        self.read_until("readyok")

    def tearDown(self):
        if self.engine.poll() is None:
            self.send("quit")
            self.engine.wait(timeout=5)
        self.engine.stdin.close()
        self.engine.stdout.close()

    def send(self, command):
        self.engine.stdin.write(command + "\n")
        self.engine.stdin.flush()

    def read_until(self, marker):
        lines = []
        while True:
            line = self.engine.stdout.readline()
            if not line:
                self.fail(f"Engine exited before {marker}")
            lines.append(line.rstrip())
            if marker in line:
                return lines

    def test_returns_legal_moves_in_normal_and_winning_positions(self):
        positions = (
            ("startpos", chess.Board()),
            (
                "fen 7k/8/8/8/8/1Q6/Q7/4K3 w - - 0 1",
                chess.Board("7k/8/8/8/8/1Q6/Q7/4K3 w - - 0 1"),
            ),
        )
        for setup, board in positions:
            with self.subTest(position=setup):
                self.send(f"position {setup}")
                self.send("go depth 4")
                lines = self.read_until("bestmove")
                bestmove = next(
                    line.split()[1]
                    for line in lines
                    if line.startswith("bestmove ")
                )
                final_pv = next(
                    line
                    for line in reversed(lines)
                    if line.startswith("info ") and " pv " in line
                )
                self.assertEqual(final_pv.split(" pv ", 1)[1].split()[0], bestmove)
                self.assertIn(" score ", final_pv)
                self.assertIn(chess.Move.from_uci(bestmove), board.legal_moves)

    def test_reports_en_passant_as_a_standard_pv_move(self):
        fen = "k7/8/8/3pP3/8/8/8/4K3 w - d6 0 1"
        self.send(f"position fen {fen}")
        self.send("go depth 4")
        lines = self.read_until("bestmove")
        bestmove = next(
            line.split()[1] for line in lines if line.startswith("bestmove ")
        )
        final_info = next(
            line for line in reversed(lines) if line.startswith("info depth ")
        )
        pv = final_info.split(" pv ", 1)[1].split()
        self.assertEqual(pv[0], bestmove)
        self.assertGreater(len(pv), 1)
        self.assertTrue(
            any(line.startswith("info ") and "pv e5d6" in line for line in lines),
            lines,
        )

    def test_plays_the_goring_double_gambit_from_scotch_positions(self):
        positions = (
            (
                "r1bqkbnr/pppp1ppp/2n5/8/3pP3/5N2/PPP2PPP/"
                "RNBQKB1R w KQkq - 0 4",
                "c2c3",
            ),
            (
                "r1bqkbnr/pppp1ppp/2n5/8/4P3/2p2N2/PP3PPP/"
                "RNBQKB1R w KQkq - 0 5",
                "f1c4",
            ),
        )
        for fen, expected_move in positions:
            with self.subTest(fen=fen):
                self.send(f"position fen {fen}")
                self.send("go depth 8")
                lines = self.read_until("bestmove")
                bestmove = next(
                    line.split()[1]
                    for line in lines
                    if line.startswith("bestmove ")
                )
                self.assertEqual(bestmove, expected_move, lines)


if __name__ == "__main__":
    unittest.main()
