"""
Train the OctoCRUNCH knob-conditioned NAM model from per-setting reamp captures.

Every capture must be aligned to the same NAM v3 input file. Splits follow the
NAM trainer's v3 layout: training audio is [480000, -432000), validation is the
last 432000 samples.
"""

import argparse
import json
from pathlib import Path

import pytorch_lightning as pl
import torch
from torch.utils.data import DataLoader

from nam.data import Split, apply_joint_dataset_hooks, get_joint_dataset_hooks, init_dataset

import octocrunch_nam

V3_TRAIN_START = 480_000
V3_VALIDATION_START = -432_000
TRAIN_NY = 8192

CONFIG_DIR = Path(__file__).parent / "configs"


def capture_path(outputs_dir: Path, name_format: str, setting: int) -> Path:
    path = outputs_dir / name_format.format(setting=setting)
    if not path.exists():
        raise FileNotFoundError(f"Missing capture for setting {setting}: {path}")
    return path


def build_data_config(args) -> dict:
    train, validation = [], []
    for setting in range(1, 11):
        y_path = str(capture_path(args.outputs_dir, args.name_format, setting))
        held_out = setting in args.holdout
        if not held_out:
            train.append(
                {
                    "y_path": y_path,
                    "knob": setting,
                    "start_samples": V3_TRAIN_START,
                    "stop_samples": V3_VALIDATION_START,
                    "ny": TRAIN_NY,
                }
            )
        validation.append(
            {
                "y_path": y_path,
                "knob": setting,
                "held_out": held_out,
                "start_samples": V3_VALIDATION_START,
                "ny": None,
            }
        )
    return {
        "type": octocrunch_nam.DATASET_TYPE,
        "common": {
            "x_path": str(args.input),
            "delay": args.delay,
            "allow_unequal_lengths": True,
        },
        "train": train,
        "validation": validation,
        "joint": [
            {
                "name": "nam.data.normalize_joint_dataset_output",
                "kwargs": {"level_rms_dbfs": -18.0},
            }
        ],
    }


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, required=True, help="NAM v3 input.wav")
    parser.add_argument("--outputs-dir", type=Path, required=True)
    parser.add_argument(
        "--name-format",
        default="Akai 4000DS Preamp - G{setting:02d}.wav",
        help="Capture file name, formatted with the integer setting",
    )
    parser.add_argument("--delay", type=int, default=60, help="Capture latency in samples")
    parser.add_argument(
        "--holdout", type=int, nargs="*", default=[], help="Settings excluded from training"
    )
    parser.add_argument("--outdir", type=Path, required=True)
    parser.add_argument("--model-config", type=Path, default=CONFIG_DIR / "model.json")
    parser.add_argument("--learning-config", type=Path, default=CONFIG_DIR / "learning.json")
    parser.add_argument("--epochs", type=int, default=None)
    parser.add_argument(
        "--init-from",
        type=Path,
        default=None,
        help="Checkpoint whose weights start the run, for fine-tuning a fitted model",
    )
    parser.add_argument("--lr", type=float, default=None, help="Overrides the configured rate")
    parser.add_argument(
        "--smoothness-weight",
        type=float,
        default=None,
        help="Overrides the knob_smoothness weight; 0 turns the penalty off",
    )
    parser.add_argument(
        "--limit-train-batches", type=int, default=None, help="For timing smoke runs"
    )
    return parser.parse_args()


def main():
    args = parse_args()
    torch.manual_seed(0)
    octocrunch_nam.register()

    model_config = json.loads(args.model_config.read_text())
    learning_config = json.loads(args.learning_config.read_text())
    data_config = build_data_config(args)
    if args.epochs is not None:
        learning_config["trainer"]["max_epochs"] = args.epochs
    if args.lr is not None:
        model_config["optimizer"]["lr"] = args.lr
    if args.smoothness_weight is not None:
        model_config.setdefault("knob_smoothness", {})["weight"] = args.smoothness_weight

    args.outdir.mkdir(parents=True, exist_ok=True)
    for name, config in (("data", data_config), ("model", model_config), ("learning", learning_config)):
        (args.outdir / f"config_{name}.json").write_text(json.dumps(config, indent=2))

    model = octocrunch_nam.KnobLightningModule.init_from_config(model_config)
    if args.init_from is not None:
        checkpoint = torch.load(args.init_from, map_location="cpu", weights_only=False)
        model.load_state_dict(checkpoint["state_dict"])
        print(f"Starting from the weights in {args.init_from}")
    data_config["common"]["nx"] = model.net.receptive_field
    dataset_train = init_dataset(data_config, Split.TRAIN)
    dataset_validation = init_dataset(data_config, Split.VALIDATION)
    apply_joint_dataset_hooks(
        dataset_train, dataset_validation, get_joint_dataset_hooks(data_config["joint"])
    )
    model.net.sample_rate = dataset_train.sample_rate
    for dataset in (dataset_train, dataset_validation):
        octocrunch_nam.handshake(model.net, dataset)

    checkpoint_best = pl.callbacks.ModelCheckpoint(
        filename="{epoch:04d}_{val_loss:.4e}", monitor="val_loss", save_top_k=3
    )
    checkpoint_last = pl.callbacks.ModelCheckpoint(filename="last_{epoch:04d}")
    trainer_config = dict(learning_config["trainer"])
    if args.limit_train_batches is not None:
        trainer_config["limit_train_batches"] = args.limit_train_batches
    trainer = pl.Trainer(
        callbacks=[checkpoint_best, checkpoint_last],
        default_root_dir=args.outdir,
        **trainer_config,
    )
    try:
        trainer.fit(
            model,
            DataLoader(dataset_train, **learning_config["train_dataloader"]),
            DataLoader(dataset_validation, **learning_config["val_dataloader"]),
        )
    except KeyboardInterrupt:
        print("Training interrupted; exporting the best checkpoint so far")

    if checkpoint_best.best_model_path:
        model = octocrunch_nam.KnobLightningModule.load_from_checkpoint(
            checkpoint_best.best_model_path,
            **octocrunch_nam.KnobLightningModule.parse_config(model_config),
        )
        print(f"Exporting best checkpoint: {checkpoint_best.best_model_path}")
    else:
        print("No best checkpoint recorded; exporting the in-memory model")
    model.cpu()
    model.eval()
    model.net.sample_rate = dataset_train.sample_rate
    for dataset in (dataset_train, dataset_validation):
        octocrunch_nam.handshake(model.net, dataset)
    model.net.export(
        args.outdir,
        basename="octocrunch",
        other_metadata={
            "octocrunch": {
                "knob_min": octocrunch_nam.KNOB_MIN,
                "knob_max": octocrunch_nam.KNOB_MAX,
                "held_out_settings": sorted(args.holdout),
            }
        },
    )
    octocrunch_nam.write_loudness_table(args.outdir / "octocrunch.nam", args.input)
    print(f"Exported {args.outdir / 'octocrunch.nam'}")


if __name__ == "__main__":
    main()
