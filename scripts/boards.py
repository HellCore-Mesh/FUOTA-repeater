"""Az eszközlista: repeater/boards.json."""
import json, os

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_boards():
    with open(os.path.join(TOP, "repeater", "boards.json"), encoding="utf-8") as f:
        return json.load(f)
