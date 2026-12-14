"""
Add the per-knob loudness table that OctoCRUNCH's Auto Level reads to an
exported model, in place. train.py and export.py already do this on export.
"""

import argparse
from pathlib import Path

import octocrunch_nam


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", type=Path, required=True, help="Exported OctoCRUNCH .nam")
    parser.add_argument("--input", type=Path, required=True, help="NAM v3 input.wav")
    args = parser.parse_args()
    octocrunch_nam.write_loudness_table(args.model, args.input)
    print(f"Wrote loudness table to {args.model}")


if __name__ == "__main__":
    main()
