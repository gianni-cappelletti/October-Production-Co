"""
Export an OctoCRUNCH training checkpoint to a .nam file.

The training-time output normalization is undone exactly as train.py does on
export, by replaying the run's data config.
"""

import argparse
import json
from pathlib import Path

from nam.data import Split, apply_joint_dataset_hooks, get_joint_dataset_hooks, init_dataset

import octocrunch_nam


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True, help="train.py output directory")
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True, help="Output .nam path")
    return parser.parse_args()


def main():
    args = parse_args()
    octocrunch_nam.register()
    model_config = json.loads((args.run / "config_model.json").read_text())
    data_config = json.loads((args.run / "config_data.json").read_text())

    model = octocrunch_nam.KnobLightningModule.load_from_checkpoint(
        args.checkpoint, **octocrunch_nam.KnobLightningModule.parse_config(model_config)
    )
    model.cpu()
    model.eval()
    data_config["common"]["nx"] = model.net.receptive_field
    dataset_train = init_dataset(data_config, Split.TRAIN)
    dataset_validation = init_dataset(data_config, Split.VALIDATION)
    apply_joint_dataset_hooks(
        dataset_train, dataset_validation, get_joint_dataset_hooks(data_config["joint"])
    )
    model.net.sample_rate = dataset_train.sample_rate
    for dataset in (dataset_train, dataset_validation):
        octocrunch_nam.handshake(model.net, dataset)

    held_out = sorted(c["knob"] for c in data_config["validation"] if c.get("held_out"))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    model.net.export(
        args.out.parent,
        basename=args.out.stem,
        other_metadata={
            "octocrunch": {
                "knob_min": octocrunch_nam.KNOB_MIN,
                "knob_max": octocrunch_nam.KNOB_MAX,
                "held_out_settings": held_out,
                "checkpoint": args.checkpoint.name,
            }
        },
    )
    octocrunch_nam.write_loudness_table(args.out, data_config["common"]["x_path"])
    print(f"Exported {args.out}")


if __name__ == "__main__":
    main()
