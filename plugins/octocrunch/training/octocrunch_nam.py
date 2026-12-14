"""
Knob-conditioned NAM WaveNet for OctoCRUNCH.

The model takes two input channels: audio and the gain knob position. The
exported .nam is a plain NAM "WaveNet" with "in_channels": 2, which
NeuralAmpModelerCore runs without modification.
"""

import json
import math
from pathlib import Path
from typing import Dict, List, Optional

import torch
import wavio
import torch.nn.functional as F

from nam import data as nam_data
from nam.models import factory as nam_factory
from nam.models.wavenet import WaveNet
from nam.train.lightning_module import LightningModule, _LossItem

KNOB_MIN = 1.0
KNOB_MAX = 10.0
NOMINAL_KNOB = 2.0
DATASET_TYPE = "octocrunch_knob"
NET_NAME = "OctoCrunchKnobWaveNet"


def knob_to_condition(knob: float) -> float:
    return (knob - KNOB_MIN) / (KNOB_MAX - KNOB_MIN)


class KnobDataset(nam_data.Dataset):
    def __init__(self, *args, knob: float, held_out: bool = False, **kwargs):
        super().__init__(*args, **kwargs)
        self._knob = float(knob)
        self._held_out = held_out
        self._loss_weight: Optional[float] = None

    @classmethod
    def parse_config(cls, config):
        config = dict(config)
        knob = config.pop("knob")
        held_out = config.pop("held_out", False)
        parsed = super().parse_config(config)
        return {**parsed, "knob": knob, "held_out": held_out}

    @property
    def knob(self) -> float:
        return self._knob

    @property
    def held_out(self) -> bool:
        return self._held_out

    @property
    def loss_weight(self) -> float:
        if self._loss_weight is None:
            self._loss_weight = 1.0 / torch.mean(torch.square(self.y)).item()
        return self._loss_weight

    def scale_output(self, gain: float):
        super().scale_output(gain)
        self._loss_weight = None

    def __getitem__(self, idx: int):
        x, y = super().__getitem__(idx)
        condition = torch.full_like(x, knob_to_condition(self._knob))
        return (
            torch.stack([x, condition]),
            y,
            torch.tensor(self.loss_weight, dtype=y.dtype),
            torch.tensor(self._knob),
            torch.tensor(self._held_out),
        )


class KnobWaveNet(WaveNet):
    """WaveNet whose input is (B, 2, L): audio on channel 0, knob condition on channel 1."""

    def forward(self, x: torch.Tensor, pad_start: Optional[bool] = None, **kwargs):
        pad_start = self.pad_start_default if pad_start is None else pad_start
        unbatched = x.ndim == 2
        if unbatched:
            x = x[None]
        if x.shape[1] != 2:
            raise ValueError(f"Expected 2 input channels (audio, knob), got {x.shape[1]}")
        if pad_start:
            pad = (self.receptive_field - 1, 0)
            x = torch.cat(
                [F.pad(x[:, :1], pad), F.pad(x[:, 1:], pad, mode="replicate")], dim=1
            )
        if x.shape[-1] < self.receptive_field:
            raise ValueError(
                f"Input has {x.shape[-1]} samples, fewer than the receptive field "
                f"{self.receptive_field}"
            )
        y = self._forward(x, **kwargs)
        return y[0] if unbatched else y

    def at_knob(self, audio: torch.Tensor, knob: float, pad_start: bool = True) -> torch.Tensor:
        condition = torch.full_like(audio, knob_to_condition(knob))
        return self(torch.stack([audio, condition], dim=-2), pad_start=pad_start)

    def _at_nominal_settings(self, x: torch.Tensor) -> torch.Tensor:
        return self.at_knob(x, NOMINAL_KNOB)

    def _get_export_architecture(self) -> str:
        return "WaveNet"

    def _export_config(self):
        config = super()._export_config()
        config["in_channels"] = 2
        return config


class KnobLightningModule(LightningModule):
    """
    Training loss is a file-normalized MSE: each item's squared error is divided
    by the mean power of its capture, so quiet settings (G01 sits ~14 dB below
    the rest) weigh as much as loud ones.

    The optional knob-smoothness term picks a random interval between two
    captured settings, renders it at `steps` + 1 evenly spaced knob positions
    and sums the squared relative change between neighbouring renders. For a
    given total change that sum is smallest when the change is spread evenly
    in dB, and a single step costs about `steps` times as much. The renders at
    the two captured settings carry no gradient, so the term shapes only the
    positions between them and never pulls a captured setting away from its
    data.

    Validation reports ESR per setting; val_loss averages only the settings
    that were trained on.
    """

    def __init__(self, *args, knob_smoothness: Optional[Dict[str, float]] = None, **kwargs):
        super().__init__(*args, **kwargs)
        smoothness = knob_smoothness or {}
        self._smoothness_weight = float(smoothness.get("weight", 0.0))
        self._smoothness_steps = int(smoothness.get("steps", 10))
        self._smoothness_items = int(smoothness.get("items", 2))
        self._smoothness_warmup_epochs = int(smoothness.get("warmup_epochs", 0))
        self._validation_results: List[Dict[str, float]] = []

    @classmethod
    def parse_config(cls, config):
        config = dict(config)
        knob_smoothness = config.pop("knob_smoothness", None)
        return {**super().parse_config(config), "knob_smoothness": knob_smoothness}

    def _knob_smoothness_penalty(self, x: torch.Tensor) -> torch.Tensor:
        audio = x[: self._smoothness_items, :1]
        intervals = int(KNOB_MAX - KNOB_MIN)
        start = torch.randint(0, intervals, (len(audio), 1, 1), device=x.device).to(x.dtype)
        outputs = []
        for step in range(self._smoothness_steps + 1):
            knob = KNOB_MIN + start + step / self._smoothness_steps
            condition = knob_to_condition(knob).expand_as(audio)
            at_captured_setting = step in (0, self._smoothness_steps)
            with torch.set_grad_enabled(torch.is_grad_enabled() and not at_captured_setting):
                outputs.append(self(torch.cat([audio, condition], dim=1), pad_start=False))
        relative_steps = []
        for before, after in zip(outputs, outputs[1:]):
            change = torch.mean(torch.square(after - before), dim=-1)
            level = 0.5 * (torch.mean(torch.square(before), dim=-1) + torch.mean(torch.square(after), dim=-1))
            relative_steps.append(change / (level + 1e-8))
        return torch.mean(torch.stack(relative_steps).sum(dim=0))

    def _current_smoothness_weight(self) -> float:
        if self._smoothness_warmup_epochs <= 0:
            return self._smoothness_weight
        ramp = min(1.0, (self.current_epoch + 1) / self._smoothness_warmup_epochs)
        return self._smoothness_weight * ramp

    def training_step(self, batch, batch_idx):
        x, y, weight, _, _ = batch
        preds = self(x, pad_start=False)
        loss_dict = self._get_loss_dict(preds, y)
        loss_dict["MSE"] = _LossItem(
            1.0, torch.mean(weight[:, None] * torch.square(preds - y))
        )
        if self._smoothness_weight > 0.0:
            loss_dict["knob_smoothness"] = _LossItem(
                self._current_smoothness_weight(), self._knob_smoothness_penalty(x)
            )
            self.log("knob_smoothness", loss_dict["knob_smoothness"].value)
        loss = 0.0
        for item in loss_dict.values():
            if item.weight is not None and item.weight > 0.0:
                loss = loss + item.weight * item.value
        self.log("train_loss", loss, prog_bar=True)
        return loss

    def validation_step(self, batch, batch_idx):
        x, y, _, knob, held_out = batch
        preds = self(x, pad_start=False)
        for i in range(len(y)):
            esr = self._esr_loss(preds[i : i + 1], y[i : i + 1]).item()
            self._validation_results.append(
                {"knob": knob[i].item(), "held_out": bool(held_out[i].item()), "esr": esr}
            )

    def on_validation_epoch_end(self):
        results = self._validation_results
        self._validation_results = []
        if not results:
            return
        trained = [r["esr"] for r in results if not r["held_out"]]
        held_out = [r["esr"] for r in results if r["held_out"]]
        self.log("val_loss", sum(trained) / len(trained), prog_bar=True)
        if held_out:
            self.log("ESR_held_out", sum(held_out) / len(held_out), prog_bar=True)
        for r in results:
            self.log(f"ESR_G{int(round(r['knob'])):02d}", r["esr"])


LOUDNESS_STEP = 0.1
# The validation segment of the NAM v3 input, at the level the captures were reamped at
LOUDNESS_SIGNAL_START = -432_000


def loudness_signal(input_wav) -> torch.Tensor:
    wav = wavio.read(str(input_wav))
    audio = wav.data[LOUDNESS_SIGNAL_START:, 0].astype("float64") / float(2 ** (8 * wav.sampwidth - 1))
    return torch.tensor(audio, dtype=torch.float32)


@torch.no_grad()
def knob_loudness_db(net: KnobWaveNet, signal: torch.Tensor) -> list[float]:
    """RMS level of the model's output for `signal` at every LOUDNESS_STEP from KNOB_MIN to KNOB_MAX."""
    positions = round((KNOB_MAX - KNOB_MIN) / LOUDNESS_STEP) + 1
    table = []
    for i in range(positions):
        y = net.at_knob(signal, KNOB_MIN + i * LOUDNESS_STEP)
        table.append(20.0 * math.log10(torch.sqrt(torch.mean(torch.square(y))).item()))
    return table


def write_loudness_table(nam_path, input_wav) -> None:
    """Adds metadata.octocrunch.loudness_db (and its knob step) to an exported model."""
    path = Path(nam_path)
    net = load_knob_model(path)
    net.eval()
    exported = json.loads(path.read_text())
    octocrunch = exported["metadata"].setdefault("octocrunch", {})
    octocrunch["loudness_step"] = LOUDNESS_STEP
    octocrunch["loudness_db"] = knob_loudness_db(net, loudness_signal(input_wav))
    path.write_text(json.dumps(exported))


def load_knob_model(nam_path) -> KnobWaveNet:
    """Rebuilds an exported OctoCRUNCH .nam as a KnobWaveNet for evaluation."""
    from nam.models._from_nam import _convert_nam_layer_array_config

    exported = json.loads(Path(nam_path).read_text())
    config = exported["config"]
    if config.get("in_channels") != 2:
        raise ValueError(f"{nam_path} is not a knob-conditioned model")
    net = KnobWaveNet.init_from_config(
        {
            "layers_configs": [_convert_nam_layer_array_config(lc) for lc in config["layers"]],
            "head": config["head"],
            "head_scale": config["head_scale"],
            "sample_rate": exported.get("sample_rate"),
        }
    )
    net.import_weights(torch.Tensor(exported["weights"]))
    return net


def handshake(net, dataset) -> None:
    """
    nam.data.ConcatDataset does not forward handshake() to the datasets it
    holds, so the output-normalization undo hook they carry would never reach
    the model and the exported .nam would stay at the normalized level.
    """
    children = getattr(dataset, "datasets", None)
    if children is None:
        dataset.handshake(net)
    else:
        for child in children:
            handshake(net, child)
    net.handshake(dataset)


def register() -> None:
    nam_data.register_dataset_initializer(
        DATASET_TYPE, KnobDataset.init_from_config, overwrite=True
    )
    nam_factory.register(NET_NAME, KnobWaveNet.init_from_config, overwrite=True)
