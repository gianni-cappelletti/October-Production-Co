"""
Compare an exported OctoCRUNCH model with the reamp captures and with the
discrete per-setting NAM models, on the v3 validation segment.

For each integer setting k it reports:
  Gk_vs_capture  ESR of the discrete model Gk against capture k
  P_vs_capture   ESR of the knob model at k against capture k
  P_vs_Gk        ESR of the knob model at k against Gk (what the C++ tests check)
  level_diff_dB  RMS of the knob model minus RMS of Gk

It then sweeps the knob from 2 to 10 in 0.1 steps (the plugin blends settings
1 and 2 below 2) and reports the largest level and
waveform change between neighbouring positions.
"""

import argparse
import json
from pathlib import Path

import numpy as np
import torch
import wavio

from nam.models._from_nam import init_from_nam

import octocrunch_nam

V3_VALIDATION_START = -432_000


CROSSFADE_TOP = 2.0


def read_wav(path: Path) -> np.ndarray:
    wav = wavio.read(str(path))
    scale = float(2 ** (8 * wav.sampwidth - 1))
    return wav.data[:, 0].astype(np.float64) / scale


def esr(reference: np.ndarray, estimate: np.ndarray) -> float:
    return float(np.mean((reference - estimate) ** 2) / np.mean(reference**2))


def rms_db(signal: np.ndarray) -> float:
    return float(10.0 * np.log10(np.mean(signal**2) + 1e-30))


def upgrade_legacy_wavenet(exported: dict) -> dict:
    """Rewrites a pre-0.6 .nam WaveNet layer config in the layout the 0.13 loader reads."""
    for layer in exported["config"]["layers"]:
        if "head_size" not in layer:
            continue
        if layer.pop("gated", False):
            raise ValueError("Gated legacy WaveNets are not supported")
        layer["head"] = {
            "out_channels": layer.pop("head_size"),
            "kernel_size": 1,
            "bias": layer.pop("head_bias"),
        }
        num_layers = len(layer["dilations"])
        layer["activation"] = [{"type": layer["activation"]}] * num_layers
        layer["gating_mode"] = ["none"] * num_layers
        layer["secondary_activation"] = [None] * num_layers
    return exported


@torch.no_grad()
def run_discrete(path: Path, audio: torch.Tensor) -> np.ndarray:
    model = init_from_nam(upgrade_legacy_wavenet(json.loads(path.read_text())))
    model.eval()
    return model(audio, pad_start=True).numpy().astype(np.float64)


@torch.no_grad()
def run_knob(model, audio: torch.Tensor, knob: float) -> np.ndarray:
    return model.at_knob(audio, knob).numpy().astype(np.float64)


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--model", type=Path, required=True, help="Exported OctoCRUNCH .nam")
    parser.add_argument("--input", type=Path, required=True, help="NAM v3 input.wav")
    parser.add_argument("--outputs-dir", type=Path, required=True)
    parser.add_argument("--discrete-dir", type=Path, required=True, help="Folder of G01..G10 .nam")
    parser.add_argument("--name-format", default="Akai 4000DS Preamp - G{setting:02d}")
    parser.add_argument("--delay", type=int, default=60)
    parser.add_argument("--sweep-seconds", type=float, default=2.0)
    return parser.parse_args()


def main():
    args = parse_args()
    model = octocrunch_nam.load_knob_model(args.model)
    model.eval()
    held_out = set(
        json.loads(args.model.read_text())
        .get("metadata", {})
        .get("octocrunch", {})
        .get("held_out_settings", [])
    )

    x = read_wav(args.input)
    audio = torch.tensor(x[V3_VALIDATION_START - args.delay : -args.delay], dtype=torch.float32)

    print(f"{'setting':>8} {'':5} {'Gk_vs_capture':>14} {'P_vs_capture':>13} {'P_vs_Gk':>9} {'level_diff_dB':>14}")
    for setting in range(1, 11):
        stem = args.name_format.format(setting=setting)
        capture = read_wav(args.outputs_dir / f"{stem}.wav")[V3_VALIDATION_START:]
        discrete = run_discrete(args.discrete_dir / f"{stem}.nam", audio)
        knob = run_knob(model, audio, float(setting))
        print(
            f"{setting:>8} {'HELD' if setting in held_out else '':5} "
            f"{esr(capture, discrete):>14.5f} {esr(capture, knob):>13.5f} "
            f"{esr(discrete, knob):>9.5f} {rms_db(knob) - rms_db(discrete):>14.2f}"
        )

    sweep_audio = audio[: int(args.sweep_seconds * 48000)]
    previous = run_knob(model, sweep_audio, CROSSFADE_TOP)
    worst_level = (0.0, CROSSFADE_TOP)
    worst_esr = (0.0, CROSSFADE_TOP)
    for tenth in range(int(CROSSFADE_TOP * 10) + 1, 101):
        knob = tenth / 10.0
        current = run_knob(model, sweep_audio, knob)
        level_step = abs(rms_db(current) - rms_db(previous))
        waveform_step = esr(previous, current)
        worst_level = max(worst_level, (level_step, knob))
        worst_esr = max(worst_esr, (waveform_step, knob))
        previous = current
    print(f"\nLargest 0.1-step level change:    {worst_level[0]:.2f} dB into {worst_level[1]:.1f}")
    print(f"Largest 0.1-step waveform change: ESR {worst_esr[0]:.4f} into {worst_esr[1]:.1f}")


if __name__ == "__main__":
    main()
