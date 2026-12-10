# Feature Validation — SAM 3.1 native video tracker

> **Historical record.** The checks below were written **before** implementation,
> so success could not be defined to fit whatever got built. The Results section
> is filled in afterwards.

Every check is a command whose output is recorded, or an inspection with a
stated pass condition. A check that could not be run is recorded as
**not executed**, never as a pass.

## Placeholders

```bash
APP=build/scoreboard/neuriplo-track          # default build, SAM3 disabled
SAM3_BUILD=build/sam3                        # build with NEURIPLO_TRACK_WITH_SAM3=ON
SAM3_APP=$SAM3_BUILD/neuriplo-track
ENGINES=assets/sam3.1-multiplex              # user-supplied manifest + .plan files
CLIP=assets/clip-300.mp4                     # user-supplied clip
CLIP1=assets/one-frame.mp4                   # user-supplied single-frame clip
PROMPT=person
REFERENCE=tools/sam3/reference/reference.json # Python reference dump, gated assets
```

`$ENGINES`, `$CLIP` and `$REFERENCE` are external assets. Nothing below
requires `sudo`, writes outside the build tree or the repository's git-ignored
tool directories, or downloads a checkpoint automatically.

## Traceability

| Requirement | Checks |
|---|---|
| R-1 native CLI mode | V-4, V-14 |
| R-2 native TensorRT, no Python at runtime | V-2, V-3, V-14 |
| R-3 manifest and engine assets | V-0, V-3, V-5 |
| R-4 C++ prompt tokenisation | V-6 |
| R-5 `BaseVideoTracker`, `BaseTracker` untouched | V-20, V-21 |
| R-6 tracking semantics and identity parity | V-0, V-7, V-8, V-9, V-10, V-11, V-12, V-13, V-16 |
| R-7 build gating and separate target | V-1, V-2, V-3, V-17 |
| R-8 testability without assets | V-1, V-4, V-5, V-6, V-11, V-14 |
| R-9 actionable failures | V-5, V-13, V-14, V-15 |
| R-10 docs, constitution, licensing | V-18, V-19, V-22 |

## Checks

### V-0 — Group 0 graph gate

Run the Group 0 export and reference scripts with the official Python model and
the TensorRT engine builder. Compare each graph's output to the Python
reference.

**Pass:**

- every graph listed in `tools/sam3/GRAPH_CONTRACT.md` loads and executes under
  TensorRT;
- the PCS detector on one reference image reproduces boxes within 1 px and
  masks at IoU ≥ 0.98;
- one object propagates across 10 frames with mean mask IoU ≥ 0.95 and min
  ≥ 0.90;
- no unsupported op remains without a documented workaround.

**Fail:** record the failing graph, op and tensor, update `validation.md` and
`roadmap.md`, and stop before Group 1. A failed gate is a valid result.

### V-1 — The default scoreboard still passes with SAM3 off

```bash
cmake --workflow --preset scoreboard
```

**Pass:** exit 0; the seven existing suites plus the new GPU-free
`sam3_config`, `sam3_manifest`, `sam3_preprocess` and `sam3_association`
suites pass. No TensorRT, CUDA, checkpoint or network is used.

### V-2 — Requesting SAM3 without TensorRT fails clearly

On a machine with no TensorRT and no CUDA:

```bash
cmake -S . -B "$SAM3_BUILD" -G Ninja -DNEURIPLO_TRACK_WITH_SAM3=ON
```

**Pass:** configure exits non-zero and names TensorRT and CUDA; no
`neuriplo-track-sam3` target is left half-configured; the message says how to
turn the option off.

### V-3 — The native target builds and links

On a machine with TensorRT and CUDA:

```bash
cmake -S . -B "$SAM3_BUILD" -G Ninja \
  -DNEURIPLO_TRACK_WITH_SAM3=ON \
  -DCMAKE_PREFIX_PATH=/opt/tensorrt \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$SAM3_BUILD" --target neuriplo-track
ldd "$SAM3_APP" | grep -i nvinfer
"$SAM3_APP" --help | grep -i sam3
```

**Pass:** the CLI builds, `ldd` resolves TensorRT, and the help text lists
`--tracker=SAM3`, `--sam3_prompt`, `--sam3_engines`, `--sam3_max_objects`,
`--sam3_checkpoint`, `--sam3_bpe` and the offload flags.

### V-4 — CLI and configuration rules

```bash
ctest --preset scoreboard -R sam3_config --output-on-failure
```

**Pass:** the suite covers and rejects:

- `--tracker=SAM3` without `--sam3_prompt` or `--sam3_engines`;
- `--tracker=SAM3` combined with `--weights`, `--type`, `--labels`,
  `--classes`, `--save_detections` or `--detections`;
- `--sam3_max_objects` not a positive multiple of the bucket size, or above 64;
- a prompt longer than the 32-token input (rejected, not silently truncated);
- `--tracker=SAM3` on a replay file;
- every accepted spelling (`SAM3`, `SAM-3`, `SAM3.1`, `SAM-3.1`) resolving to
  `SAM3`.

It also asserts that a valid configuration resolves the expected
`Sam3Config` fields without touching `TrackConfig`.

### V-5 — Manifest validation and integrity

```bash
ctest --preset scoreboard -R sam3_manifest --output-on-failure
```

**Pass:** the suite covers missing manifest, missing engine file, missing
tensor, wrong dtype/shape, wrong checkpoint SHA-256, and a TensorRT major
mismatch. Each error names the offending file or key. The checked-in sample
manifest (produced by the Group 0 tooling) validates.

### V-6 — Tokenizer matches Python

```bash
ctest --preset scoreboard -R sam3_preprocess --output-on-failure
```

The fixture contains ten prompts and the exact `input_ids` / `attention_mask`
from the Python processor.

**Pass:** every prompt produces identical token IDs and mask; padding to 32
tokens is exact; a 33-token prompt is rejected; punctuation, case and a
non-ASCII phrase are covered.

### V-7 — Preprocessing matches Python

Same suite as V-6.

The fixture contains one image and the Python-preprocessed tensor, plus the
scale/offset needed to map back.

**Pass:** the C++ tensor matches within 1e-5 in every element; the inverse
mapping returns the original box coordinates within 1 px.

### V-8 — Detector parity on one frame

Requires `$ENGINES` and the Python reference (optional, GPU):

```bash
python tools/sam3/dump_reference.py --video "$CLIP1" \
  --prompt "$PROMPT" --out tools/sam3/reference/image.json
"$SAM3_APP" --tracker=SAM3 --source "$CLIP1" \
  --sam3_prompt="$PROMPT" --sam3_engines="$ENGINES" --mot_output=/tmp/image.mot
```

**Pass:** boxes within 1 px, scores within 0.01, mask IoU ≥ 0.98 per matched
instance. Record the comparison.

### V-9 — Single-object propagation parity

Requires `$ENGINES`, a 10-frame clip and the Python reference (optional, GPU):

```bash
python tools/sam3/dump_reference.py --video "$CLIP" --frames 10 \
  --prompt "$PROMPT" --out tools/sam3/reference/ten.json
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" \
  --sam3_prompt="$PROMPT" --sam3_engines="$ENGINES" --mot_output=/tmp/ten.mot
python tools/sam3/compare_mot.py tools/sam3/reference/ten.json /tmp/ten.mot
```

**Pass:** mean mask IoU ≥ 0.95, min ≥ 0.90, one identity preserved.

### V-10 — Object Multiplex parity

Requires a 16-object reference clip (optional, GPU). Repeat V-9's procedure
with a prompt that yields at least 16 instances.

**Pass:** per-object mean mask IoU ≥ 0.95 against Python; object-to-bucket
mapping is stable; no identity changes caused by bucket allocation.

### V-11 — Association fixtures

```bash
ctest --preset scoreboard -R sam3_association --output-on-failure
```

The fixtures are small synthetic masks and scores generated from the Python
`_associate_det_trk` for cases: no tracks, no detections, one-to-one match,
many-to-one, unmatched track, empty track, low-confidence detection, high-IoU
reconditioning.

**Pass:** every case produces exactly the Python result for new-detection
indices, matched ids, unmatched ids, empty ids and max-IoU high-confidence
mapping. No GPU.

### V-12 — End-to-end identity parity

Requires a 300-frame clip, `$ENGINES` and the Python reference (optional, GPU):

```bash
python tools/sam3/dump_reference.py --video "$CLIP" --prompt "$PROMPT" \
  --out "$REFERENCE"
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" --sam3_prompt="$PROMPT" \
  --sam3_engines="$ENGINES" --mot_output=/tmp/cpp.mot
python tools/sam3/compare_mot.py "$REFERENCE" /tmp/cpp.mot --report
```

**Pass:** IDF1 ≥ 0.98, IDSW ≤ 1 per 300 frames, p95 box IoU ≥ 0.98. The report
states the matching rule and the number of reference tracks.

### V-13 — Determinism

Run the same C++ command twice with the same engine and clip:

```bash
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" --sam3_prompt="$PROMPT" \
  --sam3_engines="$ENGINES" --mot_output=/tmp/run-a.mot
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" --sam3_prompt="$PROMPT" \
  --sam3_engines="$ENGINES" --mot_output=/tmp/run-b.mot
diff /tmp/run-a.mot /tmp/run-b.mot
```

**Pass:** empty diff. If TensorRT cannot guarantee this, record the observed
variation (IDSW, box delta) and the accepted tolerance; do not call it
deterministic without the diff.

### V-14 — Application integration and detector bypass

```bash
# Fails before opening the video:
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" --sam3_prompt="$PROMPT" \
  --mot_output=/tmp/x.mot

# Fake-engine integration test, no GPU (needs TensorRT at build time only):
ctest --test-dir "$SAM3_BUILD" -R sam3_integration --output-on-failure
```

**Pass:** the missing-engines run exits non-zero with the manifest path in the
message and no video-open log; the fake-engine test writes the expected MOT
rows with 1-based frame numbers. A real run's log states that no detector,
inference engine or backend was constructed. If TensorRT is not installed, the
second command is recorded as **not executed**.

### V-15 — Capacity and error paths

Inspect or drive each R-9 case: missing manifest, missing engine, hash
mismatch, wrong TensorRT major, long prompt, 17th object with
`--sam3_max_objects=16`, unreadable video, OOM.

**Pass:** every case is a startup/per-frame error naming the file, flag, or
value; no case crashes, hangs, or silently produces an empty MOT file. Record
the messages verbatim.

### V-16 — Memory and latency record

Requires a GPU and a 300-frame 1080p clip with 16 objects:

```bash
timeout 1800s nvidia-smi --query-gpu=memory.used --format=csv -l 1 > /tmp/mem.log &
"$SAM3_APP" --tracker=SAM3 --source "$CLIP" --sam3_prompt="$PROMPT" \
  --sam3_engines="$ENGINES" --mot_output=/tmp/mem-run.mot
```

**Pass (record, not a gate):** report mean and p95 per-frame latency, peak GPU
memory, and memory after session close. Flag any growth above 200 MB across
300 frames; do not fail the packet on FPS.

### V-17 — Strict warnings

```bash
cmake --build --preset strict
cmake -S . -B build/sam3-strict -G Ninja \
  -DNEURIPLO_TRACK_WITH_SAM3=ON -DWERROR=ON \
  -DCMAKE_PREFIX_PATH=/opt/tensorrt
cmake --build build/sam3-strict --target neuriplo-track
```

**Pass:** the default strict build is clean. The SAM3 strict build is clean when
TensorRT is present; if the environment has no TensorRT, record the second
configure/build as not executed.

### V-18 — Documentation and constitution

**Pass:** `README.md` contains the build flag, gated-weights warning, asset
layout, exact command, and the boxes-only/one-prompt/offline limits.
`docs/Tracking_Algorithms.md` explains detector + tracker + Object Multiplex.
`docs/System_Architecture.md` documents `BaseVideoTracker` and the
detector-bypass path. `tech-stack.md` lists the option, TensorRT/CUDA,
targets, build-tree caveat and SAM License. `mission.md` names the video-tracker
user and second interface. `AGENTS.md` has the video-tracker procedure.
`roadmap.md` links this packet.

### V-19 — No gated assets or missing notices

```bash
git ls-files | grep -Ei '\.(onnx|plan|engine|pt|pth|ckpt)$'
grep -Rni "SAM License\|sam3-trt" LICENSES/ NOTICE* third_party* 2>/dev/null
```

**Pass:** the first command prints nothing. The second finds the SAM License
reproduction and the MIT notice for any sam3-trt-derived code. The README says
the weights are gated and not distributed by this repository.

### V-20 — Existing tracker behaviour is unchanged

```bash
ctest --preset scoreboard -R 'trackers|mask_overlap|track_config|mot_file|eval_options|replay|utils'
git diff --stat "$(git merge-base master HEAD)" -- \
  include/BaseTracker.hpp include/TrackedObject.hpp include/TrackConfig.hpp
```

**Pass:** all existing suites pass unchanged, and the interface diff is empty.
Any edit to `include/BaseTracker.hpp`, `include/TrackedObject.hpp` or
`include/TrackConfig.hpp` in this packet's diff is a review rejection.

### V-21 — `BaseVideoTracker` is additive

**Pass:** `include/BaseVideoTracker.hpp` exists, `BaseTracker` has no new
virtual or field, and `TrackedObject` still satisfies
`static_assert(std::is_trivially_copyable_v<TrackedObject>)`. `Sam3VideoTracker`
implements the new contract through a `BaseVideoTracker` reference in the app.

### V-22 — Links resolve

Per the hyperlink rule in [../../AGENTS.md](../../AGENTS.md): every relative
link in the touched documents resolves to an existing file; every absolute
GitHub URL returns a non-error status.

```bash
# relative links, resolved from each file's own directory
for f in README.md docs/*.md specs/*.md specs/*/*.md; do
  grep -oE '\]\([^)#]+' "$f" | sed 's/^](//' | while read -r l; do
    case "$l" in http*|mailto*) continue;; esac
    [ -e "$(dirname "$f")/$l" ] || echo "missing: $f -> $l"
  done
done
# absolute URLs
curl -sI https://github.com/facebookresearch/sam3/blob/main/RELEASE_SAM3p1.md | head -1
curl -sI https://huggingface.co/facebook/sam3.1 | head -1
curl -sI https://github.com/yimin-pan/sam3-trt | head -1
```

**Pass:** no missing relative path; every URL returns 200 or a redirect to 200.

## Results

*Filled in during implementation. Each entry: date, command, outcome, and the
commit it was run at. Not executed is a valid outcome and must be written as
such.*

| Check | Date | Outcome | Evidence |
|---|---|---|---|
| V-0 … V-22 | — | not executed | No checkpoint, engine set, CUDA GPU or TensorRT install in this session. |

Packet written 2026-12-08; implementation not started. Every check above is
**not executed**, not a pass. The GPU/asset-dependent checks (V-0, V-3, V-8 …
V-10, V-12, V-13, V-15 … V-17) stay not executed until a machine with the
gated checkpoint and TensorRT runs them.
