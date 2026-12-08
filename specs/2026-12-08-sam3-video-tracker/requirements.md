# Feature Requirements — SAM 3.1 native video tracker

> **Historical record.** Written before the work and not maintained afterwards.
> For what is true today see the constitution in [../mission.md](../mission.md),
> [../tech-stack.md](../tech-stack.md) and [../roadmap.md](../roadmap.md), or
> [specs/README.md](../README.md) for how these documents relate.

Roadmap phase: [Phase 5 — Capability](../roadmap.md), the "Remaining trackers"
and "Let masks reach the tracker" neighbourhood. This packet adds a capability
the roadmap did not name: a **video tracker** that detects, segments and tracks
from a text prompt in one model, rather than a tracker that consumes another
model's detections.

## Goal

On a machine with an NVIDIA GPU, CUDA and TensorRT, this command runs Meta's
SAM 3.1 video pipeline natively, with no Python process at runtime:

```bash
./neuriplo-track \
  --tracker=SAM3 \
  --source=clip.mp4 \
  --sam3_prompt="person" \
  --sam3_engines=assets/sam3.1-multiplex \
  --mot_output=tracks.txt
```

It detects every instance of the prompt, tracks them through the clip with
SAM 3.1's Object Multiplex memory, and writes the same MOTChallenge rows the
existing trackers write. `SORT`, `ByteTrack`, `BoTSORT`, `OC-SORT` and
`C-BIoU` keep working exactly as they do today.

The first delivery is deliberately narrow: one text prompt, boxes out (masks
internal), offline clips, one GPU, no interactivity. It is a **native batch
tracker mode**, not a drop-in `BaseTracker` implementation, because SAM 3.1 is
a detector and a stateful tracker over a whole clip, not a per-frame function
from detections to boxes.

## What exists today

Established by inspection on 2026-12-08.

1. **`BaseTracker` cannot express SAM 3.1.** Its contract is
   `update(detections, frame) -> TrackedObject` per frame. SAM 3.1's public
   video API is session-based: start a session on a video path, add a prompt,
   propagate through the clip, close the session. It owns detection,
   segmentation and identity. Forcing that into `BaseTracker` would require
   inventing detections and buffering the whole clip behind one `update` call.
2. **The application has no detector-bypass path except replay.**
   `MultiObjectTrackingApp::processVideo` always constructs a detector through
   `neuriplo_tasks::TaskFactory`; `replayDetections` bypasses it but requires a
   MOT file. Neither path can hand a prompt to a model.
3. **TensorRT is not a tracker dependency.** The six inference backends are
   selected for the *detector* through `DEFAULT_BACKEND`, and the backend
   itself comes from the fetched `neuriplo` tree. No target in this repository
   links or drives TensorRT directly; `trackers` links OpenCV, glog, Eigen,
   ByteTrack, neuriplo-tasks and ONNX Runtime (for BoTSORT Re-ID).
4. **Upstream has no C++ video implementation.** Meta's
   [sam3](https://github.com/facebookresearch/sam3) is Python (3.12+,
   PyTorch 2.7+, CUDA 12.6+). [sam3-trt](https://github.com/yimin-pan/sam3-trt)
   exports the image PCS and interactive box/point graphs to ONNX and runs
   them in C++/TensorRT, but it does **not** implement the video memory loop or
   Object Multiplex. Its MIT-licensed code is a useful reference, not a
   drop-in.
5. **SAM 3.1 is a checkpoint, not a new architecture.** Per the
   [SAM 3.1 release notes](https://github.com/facebookresearch/sam3/blob/main/RELEASE_SAM3p1.md),
   Object Multiplex groups objects into fixed-capacity buckets (16 in
   `build_sam3_multiplex_video_model`) and processes them jointly. It reports
   ~7x speedup at 128 objects on an H100. The release notes frame 3.1 as
   Object Multiplex plus improved checkpoints and inference optimisation, not
   as a new image architecture.
   [Ultralytics](https://docs.ultralytics.com/models/sam-3) supports 3.1 for
   image prediction only and still uses `sam3.pt` for video, so it is not a
   C++ route to the 3.1 video loop either.
6. **Weights are gated and licensed separately.** Checkpoints are on
   [facebook/sam3.1](https://huggingface.co/facebook/sam3.1) behind a Hugging
   Face access request, under the [SAM License](https://github.com/facebookresearch/sam3/blob/main/LICENSE),
   not this repository's MIT license. No checkpoint, ONNX graph or TensorRT
   engine may be committed.

## In Scope

### R-1 — A native SAM 3.1 mode in the CLI

`--tracker=SAM3` selects the native mode; `canonicalTrackerName` recognises
`SAM3`, `SAM-3`, `SAM3.1` and `SAM-3.1` as the same tracker. The mode requires
`--source` (a video file), `--sam3_prompt`, and `--sam3_engines`. It runs no
detector and constructs no inference backend.
`--weights`, `--type`, `--labels`, `--classes`, `--save_detections` and
`--detections` are rejected with a message that names the flag and the reason.
`--mot_output`, `--output`, `--display` and `--min_confidence` keep their
meaning; `--min_confidence` becomes the SAM detection threshold.

The prompt is a single short noun phrase. This is the model's intended input
("person", "yellow school bus"), not a sentence or a list of classes.

The first delivery also exposes two memory controls with the upstream defaults:
`--sam3_offload_video` and `--sam3_offload_state`, both default `false` (frames
and tracker state stay on the GPU) and both opt-in CPU offload for smaller
cards. In SAM3 mode `--min_confidence` defaults to `0.5`, the upstream output
probability threshold, and overrides it when supplied. `--sam3_max_objects`
defaults to 16 and is capped at 64. `--sam3_checkpoint` optionally names the
checkpoint for the provenance hash check, and `--sam3_bpe` optionally overrides
the bundled tokenizer vocabulary path.

### R-2 — Native TensorRT runtime, no Python at runtime

The delivered binary runs the model through TensorRT. Python is build-time
tooling only: exporting ONNX graphs and producing reference outputs happens in
`tools/sam3/`, never inside `neuriplo-track`, the library, or a test that the
scoreboard must run.

A machine without TensorRT or CUDA still configures and builds the project.
`NEURIPLO_TRACK_WITH_SAM3=ON` is what asks for the native target; without it the
CLI reports that SAM3 support was not compiled when `--tracker=SAM3` is used.

### R-3 — An engine manifest, not hard-coded tensor names

`--sam3_engines` points at a directory containing:

- a manifest (`manifest.json`) describing the graph set, tensor names, shapes,
  dtypes, each engine's file name and SHA-256, the SAM checkpoint hash used to
  build them, the TensorRT and CUDA versions, the image size, the bucket size,
  and the prompt token dimension;
- one or more TensorRT `.plan` files named by the manifest.

Startup validates the manifest, every referenced engine (presence, size and
SHA-256), and the runtime TensorRT major version. A missing or mismatched asset
is a startup error naming the file and the expected value, not a failure on the
first frame. The checkpoint hash is provenance; with `--sam3_checkpoint` it is
also verified against the local file. Tensor names are read from the manifest;
no graph tensor name is compiled into the C++ source.

### R-4 — Text prompt handling in C++

The native mode tokenises the prompt in C++, matching the token IDs and
attention mask the Python `Sam3Processor` produces, padded to the model's
32-token prompt input. A prompt that tokenises to more than 32 tokens is
rejected with an error, not silently truncated. Tokenisation is deterministic
and covered by golden vectors, including punctuation, case, and a non-ASCII
phrase.

The tokenizer vocabulary is an asset. Upstream ships it as
`sam3/assets/bpe_simple_vocab_16e6.txt.gz` (the CLIP BPE vocabulary), so the
choice is whether to vendor that file with provenance or require
`--sam3_bpe`; Group 0 settles it. Either way, no model weights are bundled.

### R-5 — A `BaseVideoTracker` seam, with `BaseTracker` untouched

A new contract separates whole-clip, prompt-driven trackers from the existing
detection-driven ones:

```cpp
struct VideoFrameTracks {
    int frame_index;                    // 1-based, matching MOTChallenge
    std::vector<TrackedObject> objects; // boxes; no mask in this delivery
};

class BaseVideoTracker {
  public:
    virtual ~BaseVideoTracker() = default;
    virtual std::optional<VideoFrameTracks> next() = 0;
};
```

The exact signature is fixed by the plan and the architect, but the boundary is
not: `BaseTracker`, `TrackedObject` and `TrackConfig` keep their current
meaning, layout and ABI. A `Sam3VideoTracker` implements the new interface and
owns the session, the prompt, the engine set and the association state.

### R-6 — Tracking semantics and identity parity

The native pipeline reproduces SAM 3.1's default video behaviour, not an
approximation of it:

- the PCS detector runs on frames and produces boxes, scores and masks;
- the tracker propagates masklets and object pointers through a shared memory
  bank;
- the detection/tracker association creates new identities, matches existing
  ones, and marks empty/unmatched masklets using the upstream thresholds;
- temporal disambiguation and the unmatched/hot-start lifecycle are preserved;
- `TrackedObject.track_id` is the SAM identity, never a re-numbering by this
  repository.

Accepted first-delivery limits: one text prompt, bucket size 16,
`--sam3_max_objects` default 16 and maximum 64 (four buckets), masks kept
internal and converted to boxes for output. When capacity is exceeded the run
fails with a message naming `--sam3_max_objects`, rather than silently dropping
objects.

### R-7 — Build gating and a separate target

- `NEURIPLO_TRACK_WITH_SAM3` (default `OFF`) enables the TensorRT target.
- Pure logic (manifest, tokenizer, preprocessing, association, state machine)
  lives in a target that builds with no TensorRT and is tested by the
  scoreboard.
- The TensorRT runner and `Sam3VideoTracker` live in a separate
  `neuriplo-track-sam3` target, linked by the CLI only when enabled.
- `NEURIPLO_TRACK_WITH_SAM3=ON` without TensorRT/CUDA is a configure error
  naming the missing dependency.
- Installation follows the pending component work in
  [2026-09-22-integrations](../2026-09-22-integrations/requirements.md); the
  first delivery is build-tree only. Packaging engine assets is out of scope.

### R-8 — Testability without weights, video or GPU

The scoreboard must not require a checkpoint, an engine, a GPU, or a network.
New always-on suites cover the CLI/config rules, manifest validation and
hashing, tokenizer golden vectors, preprocessing parity, the engine abstraction
with scripted tensors, and the association state machine against fixtures
generated from the Python implementation.

Checks that need the real model are separate, explicitly optional, and recorded
as **not executed** when the assets are absent. They are never a hidden
dependency of `cmake --workflow --preset scoreboard`. The fake-engine
integration suite sits between the two: it needs the SAM3-enabled build (so
TensorRT at configure time) but no GPU, checkpoint, engine or clip.

### R-9 — Actionable failure modes

Every one of these is a startup or per-frame error with the file, flag, or
value named: missing manifest, missing engine, checkpoint hash mismatch,
TensorRT major-version mismatch, prompt tokenisation failure, prompt too long,
capacity exceeded, unreadable video, out-of-memory during engine execution, and
a frame count that disagrees with the decoded clip.

### R-10 — Documentation, constitution and licensing

`README.md` gains a SAM 3.1 section with the exact command, the gated-weights
warning, and the build flag. `docs/Tracking_Algorithms.md` explains the
detector + tracker + Object Multiplex design and how it differs from the five
existing trackers. `docs/System_Architecture.md` documents `BaseVideoTracker`.
`tech-stack.md` records TensorRT/CUDA as an optional dependency and the new
build option. `mission.md` names the video-tracker user and the second
interface. `AGENTS.md` gains the video-tracker procedure. The SAM License and
the MIT notice for any code derived from sam3-trt are reproduced in a
third-party notices file.

## Out of Scope

- **SAM 3 (the November 2025 checkpoint) as a separate mode.** The target is
  SAM 3.1 and Object Multiplex. If Group 0 cannot export the multiplex graph,
  the packet stops and is replanned; it does not silently ship non-multiplex
  SAM 3 under the same flag.
- **Interactive prompts.** Points, boxes, masks, positive/negative exemplars,
  click refinement, and prompt editing mid-clip are out. One text prompt at the
  start.
- **A Python sidecar or subprocess bridge.** Rejected at interview: it is the
  only working 3.1 video implementation today, but it cannot be embedded in the
  tracker library and it puts a Python/CUDA environment in the runtime path.
- **ONNX Runtime, OpenVINO, LibTorch or LibTensorFlow variants.** The stateful
  video loop is TensorRT-first. The other backends stay detector-only.
- **Mask output and mask rendering.** `TrackedObject` stays a trivially
  copyable box aggregate. Exposing per-track masks needs a separate result type
  and a separate packet.
- **Multi-GPU, multi-stream, batch > 1, camera/RTSP sources, and image-folder
  sources.** SAM 3.1's loader expects a video file or image folder and loads
  the clip up front; live streaming changes the design. Image folders are
  deferred because the application's frame source and renderer are built around
  `cv::VideoCapture`.
- **Training, fine-tuning, checkpoint conversion, and ONNX export in CI.**
  Export scripts are developer tooling; the build consumes engines.
- **Distributing checkpoints, ONNX graphs or TensorRT engines.** Gated assets.
- **`scripts/compare_trackers.sh` parity.** SAM 3.1 does not consume the
  capture file and has no external detections to replay, so it cannot join the
  existing five-tracker table. It gets its own parity procedure.
- **Install/export of the `sam3` component.** Blocked on the integrations
  packet; tracked there, not duplicated here.

## Decisions

1. **Native batch mode, not a `BaseTracker` wrapper.** SAM 3.1 owns detection,
   segmentation, memory and identity over a whole clip. A per-frame
   `update(detections, frame)` contract would either fabricate detections or
   buffer the clip and lie about the interface. A second, honest interface is
   cheaper than a dishonest adapter.
2. **TensorRT C++, chosen explicitly.** The alternatives were a Python sidecar
   (works today, not embeddable, adds a runtime process), ONNX Runtime (no
   stateful 3.1 video export), and a spike-first runtime-neutral plan. The
   consequence is accepted: this is a CUDA/NVIDIA-only feature, gated off by
   default, and Group 0 is allowed to stop the work if the graphs do not
   export.
3. **Group 0 is a hard gate.** No published TensorRT export of the 3.1 video
   loop exists. Exporting the image PCS and the interactive tracker is proven;
   the multiplex memory/association loop is not. The packet does not pretend
   otherwise: Group 0 either produces a working graph set and a reference dump,
   or the packet is replanned before application work starts.
4. **One text prompt, boxes out.** This is the smallest useful expression of
   the model and keeps `TrackedObject` unchanged. Masks are computed and used
   internally for association; mask output is a later packet.
5. **The new interface is `BaseVideoTracker`.** It is not folded into
   `BaseTracker`, and `BaseTracker` gains no virtual, field, or overload. This
   preserves the existing ABI policy and every current tracker test.
6. **Assets are external and gated.** The repository ships export tooling,
   manifest schema, and tests; it does not ship weights, ONNX graphs, or
   engines. `NEURIPLO_TRACK_WITH_SAM3=OFF` by default means CI and the
   scoreboard remain asset-free.
7. **The association logic is ported, not reinvented.** SAM 3.1's identity
   behaviour lives in `_associate_det_trk` and the hot-start/unmatched
   heuristics. A cheaper "IoU + Kalman" substitute would produce plausible
   tracks with different identities, which is worse than no support. CPU
   association first, GPU optimisation later.
8. **Detection stays SAM's own.** In this mode `neuriplo_tasks` detections and
   the five existing trackers are not involved. Mixing a YOLO detector with
   SAM's detector would create two competing definitions of the objects.
9. **A failed Group 0 is a valid outcome.** It is recorded in `validation.md`
   and the roadmap, and the next step is a replan (decompose further, relax the
   graph boundary, or revisit the runtime), not a quiet downgrade.

## Constraints and Context

- C++20; clean under `-Wall -Wextra -Wpedantic -Werror`; `.clang-format`
  (4 spaces, 120 columns).
- CMake ≥ 3.20 for the project; presets need 3.25.
- No new runtime dependency for the default build. TensorRT and CUDA are
  optional and only behind `NEURIPLO_TRACK_WITH_SAM3=ON`.
- OpenCV is already a dependency; use `cv::FileStorage` for the manifest rather
  than adding a JSON library.
- The scoreboard uses `DEFAULT_BACKEND=OPENCV_DNN` and must keep working with
  no TensorRT, no CUDA, no weights and no network.
- `trackers/` must not depend on `app/`; `BUILD_ONLY_LIB=ON` must keep building
  the motion trackers.
- SAM 3.1 upstream requirements: Python 3.12+, PyTorch 2.7+, CUDA 12.6+. The
  engine manifest records the exact versions actually used; the supported
  matrix is settled in Group 0.
- The SAM License permits use, reproduction, distribution and modification but
  imposes notice and compliance obligations. It is not MIT.
- Any code derived from [sam3-trt](https://github.com/yimin-pan/sam3-trt)
  (MIT) keeps its copyright and permission notice.
- Documentation hyperlinks follow the rule in [../../AGENTS.md](../../AGENTS.md).

## Open Questions

- **TensorRT and CUDA matrix.** TensorRT 10.x and 11 differ in FP16 handling
  and plugin availability. Group 0 records the version that builds the graphs;
  whether more than one major is supported is a later decision.
- **Graph decomposition.** Can the multiplex tracker be exported as one
  stateful graph with tensor state I/O, or must the vision encoder, detector,
  memory encoder, mask decoder and multiplex controller be separate engines
  orchestrated in C++? Group 0 answers this.
- **Tokenizer vocabulary licensing and packaging.** Bundling the CLIP BPE
  vocabulary needs a provenance and redistribution check; if that is
  unresolved, `--sam3_bpe` becomes a required asset path.
- **`--tracker=SAM3` versus a separate `--video_tracker` flag.** Overloading
  `--tracker` is discoverable but makes `--weights`/`--type` conditional. The
  validation rules in R-1 assume the overload; if review rejects it, the flag
  moves in Group 1 without changing the rest of the packet.
- **Whether `BaseVideoTracker` belongs in the installed public surface or only
  in the build tree** until the integrations packet lands.
- **Default capacity.** 16 objects (one multiplex bucket) is the proposed
  default; 64 is the proposed maximum. A clip with more objects fails loudly.
- **Mask output.** If reviewers decide SAM support is incomplete without
  masks, that is a new result type and a new packet, not a silent expansion of
  `TrackedObject`.
