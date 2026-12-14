# OctoCRUNCH model training

Trains the knob-conditioned NAM model shipped in `plugins/octocrunch/model/OctoCRUNCH.nam`.

The plugin's preamp is one NAM WaveNet with two input channels: audio and the gain knob
position. The exported file is a standard NAM `WaveNet` with `"in_channels": 2`, which the
pinned NeuralAmpModelerCore runs unchanged.

## Source material

- Hardware: Akai 4000DS (original, not Mk II), monitor switch on SOURCE, so the tape path is
  not in the signal.
- Input: believed to be the MIC input (not confirmed). See "Capture-condition evidence" below.
- One reamp per knob position, 1 through 10, at the tick marks; the same reamp level for
  every position.
- Every capture is aligned to the NAM v3 `input.wav` (48 kHz, 24-bit) with 60 samples of
  latency.
- Discrete A1 NAM models of each position, `G01` to `G10`, trained by the standard NAM
  trainer. Copies are in `tests/data/INPUT_octocrunch_G01.nam` to `G10.nam`.

| Setting | Discrete model validation ESR |
|---|---|
| 1 | 0.0006 |
| 2 | 0.00196 |
| 3 | 0.00488 |
| 4 | 0.00685 |
| 5 | 0.00978 |
| 6 | 0.01427 |
| 7 | 0.0277 |
| 8 | 0.04263 |
| 9 | 0.05814 |
| 10 | 0.0607 |

### Capture-condition evidence

One fixed model plus a pre-gain cannot reproduce the captures. The G10 model, preceded by the
attenuation that best fits each lower setting, reaches ESR 0.05 to 0.07 against captures 2 to
6, where the discrete models reach 0.002 to 0.014. Setting 1 cannot be fitted at all. That
means the nonlinearity itself changes with the knob. On the line input the knob is a passive
attenuator in front of a fixed amplifier (service manual: 50 kA pot before IC1), and a
pre-gain would be enough. On the mic input there is a transistor stage in front of the pot.
The result fits the mic input.

## Setup

```sh
cd plugins/octocrunch/training
uv venv --python-preference only-managed --python 3.12 .venv
uv pip install --python .venv/bin/python -r requirements.txt
```

`nam.train.core` imports `tkinter`. uv-managed Python builds include it; some Homebrew
builds do not.

## Training

The shipped model uses `configs/model_a2.json`: the NAM A2 Full layer layout (one array of
23 layers, 8 channels, LeakyReLU, head kernel 16) with the knob as a second input channel,
and the optimizer, loss and learning-rate decay of the NAM trainer's A2 recipe
(`nam/train/_resources/config_model_packed.json`). The 3-channel A2 Lite network that recipe
trains alongside is left out. `configs/model.json` is the A1 standard layout with the knob
input, kept for comparison.

The shipped model is one run of 100 epochs with the smoothness penalty off. Each epoch passes
over every capture once, so this matches the NAM trainer's default of 100 epochs per capture:

```sh
.venv/bin/python train.py \
  --input "<captures>/input.wav" \
  --outputs-dir "<captures>/Akai 4000DS Preamp/_outputs" \
  --outdir ../../../build/octocrunch-training/a2-stage1 \
  --model-config configs/model_a2.json --smoothness-weight 0 --epochs 100
```

Between settings 1 and 2 the captures rise by 12.3 dB and the model changes abruptly. The
plugin does not run the model between 1 and 2: it blends the model's outputs at settings 1
and 2 so the level rises evenly in dB (`libs/octocrunch-core/src/CrunchProcessor.cpp`). The
penalty fine-tunes tried to spread the change inside the model raised the error at every
setting.

| Option | Default | Meaning |
|---|---|---|
| `--name-format` | `Akai 4000DS Preamp - G{setting:02d}.wav` | Capture file name per setting |
| `--delay` | `60` | Capture latency in samples |
| `--holdout` | none | Settings left out of training and reported separately |
| `--model-config` | `configs/model.json` | Network, loss, optimizer and penalty settings |
| `--epochs` | from `configs/learning.json` | Overrides `max_epochs` |
| `--init-from` | none | Checkpoint whose weights start the run |
| `--lr` | from the model config | Overrides the optimizer learning rate |
| `--smoothness-weight` | from the model config | Overrides the `knob_smoothness` weight; 0 turns it off |

The run writes `config_*.json`, Lightning checkpoints (best three by `val_loss`, plus the last)
and `octocrunch.nam`, exported from the best checkpoint.

- Data splits follow the NAM v3 layout: training is samples `[480000, -432000)`, validation
  is the last 432000.
- Outputs are normalized jointly to -18 dBFS RMS. The export undoes the normalization, so the
  model's output level matches the captures.
- Training loss is MSE weighted by `1 / mean(y^2)` of each capture, so the quiet setting 1
  weighs as much as the loud settings. The MR-STFT term uses the NAM trainer default weight.
- `knob_smoothness` (off in the shipped model) picks a random interval between two captured
  settings for each of `items` training clips, renders it at `steps` + 1 evenly spaced knob
  positions, and adds the sum of the squared relative changes between neighbouring renders.
  For a given total change the sum is smallest when the change is spread evenly in dB. The
  renders at the two captured settings carry no gradient, so the penalty shapes only the
  positions between them. Between captured settings there is no data, so this term decides
  how the sound moves from one tick to the next. `warmup_epochs` ramps its weight up linearly
  over the first epochs of a run.
- `val_loss` is the mean ESR against the captures over the trained settings.

To re-export a specific checkpoint:

```sh
.venv/bin/python export.py --run <outdir> --checkpoint <file.ckpt> --out <file.nam>
```

### Loudness table

The plugin's Auto Level reads `metadata.octocrunch.loudness_db`: the RMS level of the model's
output, in dB, at every `loudness_step` (0.1) from 1 to 10. It is measured on the validation
segment of the NAM v3 input at the level the captures were reamped at (about -32 dBFS RMS).
`train.py` and `export.py` write it on export. To add it to an existing model:

```sh
.venv/bin/python loudness.py --model <file.nam> --input "<captures>/input.wav"
```

How much the knob raises the level depends on the input level and material, so the table
levels its own measurement signal exactly and other material approximately. On the C++ test
stimulus at the same RMS level it holds every position within 2 dB of gain 2. Relative to
gain 2 on the measurement signal, the shipped model is -16.2 dB at setting 1, +1.5 dB at 2.2
and +2.9 dB at 10.

## Evaluation

```sh
.venv/bin/python evaluate.py \
  --model <file.nam> \
  --input "<captures>/input.wav" \
  --outputs-dir "<captures>/Akai 4000DS Preamp/_outputs" \
  --discrete-dir "<captures>/Akai 4000DS Preamp"
```

For each setting it prints the ESR of the discrete model and of the knob model against the
capture, the ESR between the two models, and their level difference. It then sweeps the knob
from 2 to 10 in 0.1 steps and reports the largest level and waveform change between
neighbouring positions.

Shipped model, v3 validation segment:

| Setting | Gk vs capture | Knob model vs capture | Knob model vs Gk | Level difference |
|---|---|---|---|---|
| 1 | 0.0006 | 0.0107 | 0.0097 | -0.07 dB |
| 2 | 0.0020 | 0.0106 | 0.0098 | +0.04 dB |
| 3 | 0.0049 | 0.0127 | 0.0122 | +0.27 dB |
| 4 | 0.0069 | 0.0131 | 0.0121 | +0.27 dB |
| 5 | 0.0098 | 0.0151 | 0.0134 | +0.22 dB |
| 6 | 0.0143 | 0.0167 | 0.0154 | +0.18 dB |
| 7 | 0.0277 | 0.0273 | 0.0163 | 0.00 dB |
| 8 | 0.0426 | 0.0431 | 0.0189 | +0.22 dB |
| 9 | 0.0581 | 0.0468 | 0.0272 | +0.44 dB |
| 10 | 0.0607 | 0.0563 | 0.0275 | +0.28 dB |

Largest 0.1-step change from 2 to 10: 1.17 dB, into 2.2. The rise from 2 to 3 happens
between 2.0 and 2.2.

Interpolation is checked by training with `--holdout 4 7` and comparing the held-out
settings with their neighbours.

## Relation to the C++ tests

`libs/octocrunch-core/tests` and `plugins/octocrunch/juce/tests` run the shipped model through
NeuralAmpModelerCore and compare each integer knob position with its discrete model on
`tests/data/INPUT_octocrunch_stimulus_48k.wav`. The limits are in
`libs/octocrunch-core/tests/support/DiscreteReference.hpp`:

- `kMaxEsrVsDiscrete[k]`: largest ESR allowed between the knob model at `k` and `Gk`: the
  larger of the values measured on the stimulus and on the reversed stimulus (the stereo
  test's right channel), plus 25%. Recalibrate after replacing the model.
- `kMaxLevelDifferenceDb`: largest RMS difference allowed.

`CrunchProcessorTest.EveryTenthOfAStepChangesTheSoundGradually` checks the 0.1-step sweep
from 1 to 10, and `FromSettingOneToTwoTheLevelRisesEvenlyInDb` checks the blend.

After replacing the model, run `make test-octocrunch`.
