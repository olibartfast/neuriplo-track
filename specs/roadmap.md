# Roadmap

Part of the constitution; see [README.md](README.md) for how these
documents fit together.

Status as of 2026-12-08. Phase 0 records what already exists; later phases are
ordered by what unblocks the most downstream work, not by size.

## Phase 0 — Shipped

- [x] **Tracker abstraction** — `BaseTracker` interface with SORT, ByteTrack, and
      BoTSORT wrappers; tracker selection in `MultiObjectTrackingApp::createTracker`.
- [x] **Pluggable inference** — six backends selectable via `DEFAULT_BACKEND`
      (OpenCV DNN, ONNX Runtime, TensorRT, LibTorch, OpenVINO, LibTensorFlow).
- [x] **Detector boundary isolated** — detection flows through
      `neuriplo_tasks::TaskFactory` / `Detection`; no parallel detection types
      in this repo (`77820a3`).
- [x] **Standalone tracker library** — `BUILD_ONLY_LIB=ON` builds `trackers`
      without the CLI.
- [x] **Centralized dependency versions** — `versions.env` + `cmake/versions.cmake`
      + `cmake/DependencyValidation.cmake`.
- [x] **Sibling-checkout override** — local `../neuriplo` / `../neuriplo-tasks`
      trees are used instead of fetching, for cross-repo work.
- [x] **CI and lint** — Release/Ninja build plus a Debug `WERROR=ON` job on
      ubuntu-24.04; clang-format / clang-tidy / pre-commit wired up (`eae7176`).
- [x] **Docker deployment** — GPU and CPU images with compose files.
- [x] **Documentation set** — architecture, algorithms, build, MOT guide,
      code examples, end-to-end test, plus `AGENTS.md`.

## Phase 1 — Make the build trustworthy

The gap that blocks everything else: CI runs `ctest --test-dir build`, but the
project never calls `enable_testing()` or registers a test. The command
currently passes because there is nothing to run.

- [x] **Register a test suite.** `enable_testing()` plus a `tests/` target behind
      `NEURIPLO_TRACK_BUILD_TESTS`; three ctest suites (`trackers`,
      `track_config`, `utils`) covering `splitString` / `generateOutputPath` and
      the CLI → `TrackConfig` resolution
      ([2026-08-18-ocsort-cbiou](2026-08-18-ocsort-cbiou/requirements.md)).
      `CommandLineParser` argument validation is still uncovered: it calls
      `std::exit` on failure, so it needs a seam before it can be tested.
- [x] **Tracker unit tests against synthetic detections.** Every `BaseTracker`
      implementation is driven through scripted `Detection` frames — linear
      motion, occlusion gap, crossing objects, class filtering, degenerate
      input — with identity continuity asserted for OC-SORT and C-BIoU.
- [x] **Pin the floating dependencies.** Every fetched dependency is pinned in
      `versions.env`: neuriplo `v0.11.3`, neuriplo-tasks `v0.8.5`,
      ByteTrack-cpp at commit `d43805d` (still the head of `main`; the repository
      publishes no tags). Caveat: the pins are
      *overridden* by sibling checkouts unconditionally, so a developer machine
      with `../neuriplo-tasks` does not build what the pins say — picked up in
      [2026-09-22-integrations](2026-09-22-integrations/requirements.md), R-5.
- [x] **Move the ONNX Runtime version into `versions.env`.** `ONNXRUNTIME_VERSION`
      (`1.28.0`, matching neuriplo's own pin) is read by `cmake/versions.cmake`;
      `CMakeLists.txt`, CI (`setup-deps`), Docker, and docs all consume that pin
      instead of hardcoding their own copy.

## Phase 2 — Close the CLI gaps

- [ ] **Implement `--input_sizes` parsing.** The flag is documented in
      `README.md` and `AGENTS.md` and accepted by `CommandLineParser`, but the
      parse body is a stub that leaves `config.input_sizes` empty
      (`app/src/CommandLineParser.cpp`). Support `H,W` for fixed-channel models
      and `C,H,W` for fully dynamic ones, with validation and a clear error.
- [x] **Expose tracker tuning parameters.** Every `TrackConfig` field is now a
      CLI flag; unset flags fall back to per-algorithm defaults resolved in
      `makeTrackConfig` (`app/src/utils.cpp`)
      ([2026-08-18-ocsort-cbiou](2026-08-18-ocsort-cbiou/requirements.md)).
- [ ] **Fail fast on BoTSORT config paths.** Missing `--reid_onnx` or an
      unreadable INI should be a startup error naming the missing file, not a
      failure deep in the first frame.

## Phase 3 — Evaluation

Comparing trackers was the stated user need, and there was no way to produce a
number. All three bullets were addressed together in
[2026-08-20-evaluation](2026-08-20-evaluation/requirements.md), which amends the
HOTA part: HOTA needs [TrackEval](https://github.com/JonathonLuiten/TrackEval),
which consumes the MOT files produced here, so it is documented as a route
rather than implemented.

- [x] **MOT-format output.** `--mot_output` writes per-frame tracking results in
      MOTChallenge format; `--save_detections` captures the detections the
      tracker saw, and `--detections` replays them with no detector, no
      inference engine and no backend. Rendering became optional, so an
      evaluation run encodes no video. Verified on real data: capturing a
      300-frame run and replaying it through the same tracker gives **identical**
      MOT output ([2026-08-20-evaluation](2026-08-20-evaluation/validation.md)).
- [x] **Metrics harness.** `scripts/eval_mot.py` reports MOTA / MOTP / IDF1 /
      IDP / IDR / precision / recall / MT / PT / ML / FP / FN / IDsw / FM over a
      MOT file, from a documented command, and prints above every summary that
      these are a regression signal and not MOTChallenge results. HOTA is
      documented as a TrackEval route rather than reimplemented.
      `trackers/BoTSORT/src/mot_metrics_evaluator.py` is superseded and left
      untouched. **Caveat:** the metric computation itself is *not executed* in
      the packet's results — py-motmetrics was not installable in that session,
      so the reader, the error paths and the missing-dependency hint are
      verified but the numbers are not.
- [x] **Reproducible comparison run.** `scripts/compare_trackers.sh` replays one
      detection capture through every tracker and prints one table. Over the
      same 122 detections it shows SORT at 13 track ids (mean length 4.1)
      against ByteTrack at 2 (mean length 34.5) — the fragmentation gap the demo
      reel reported by eye, now as a number. It also surfaced a pre-existing
      crash: BoTSORT's Re-ID cropped the frame with an unclamped ROI, so a
      drifted Kalman prediction aborted the run. Fixed in the same branch.

## Phase 4 — Consumability

The first two bullets are specified together in
[2026-09-22-integrations](2026-09-22-integrations/requirements.md), which found
that `install()` is not the hard part: every `PUBLIC` include directory on
`trackers` is a build-tree absolute path, ONNX Runtime is linked `PUBLIC` by
absolute path, and the fetched `bytetrack` target cannot appear in an export
set. The packet also picks up a defect outside this phase — sibling checkouts
override the `versions.env` pins unconditionally and silently, so a package
built on a developer machine records a version it was not built against.

- [ ] **Install and export targets.** Neither `CMakeLists.txt` nor
      `trackers/CMakeLists.txt` has an `install()` or `export()` rule, so the
      "embed the tracker library elsewhere" use case requires vendoring the
      source tree. Add install rules and a package config so downstream projects
      can `find_package(neuriplo-track)` — split into `core` (motion-only, no
      ONNX Runtime) and `reid` (BoTSORT) components.
- [ ] **Version the tracker library.** Give the components a `SOVERSION` and
      state a stability policy for `BaseTracker` / `TrackedObject` /
      `TrackConfig`. Bounded by neuriplo-tasks: the public interface carries
      `neuriplo_tasks::Detection`, so the pin in `versions.env` is part of the
      ABI contract.
- [ ] **Broaden backend CI coverage.** CI exercises only the default backend;
      the other five can break silently. Add at least an `OPENCV_DNN` job (no
      external download needed) and a configure-only check for the rest.

## Phase 5 — Capability

- [x] **OC-SORT and C-BIoU.** Implemented in-tree from the papers, wrapped behind
      `BaseTracker`, and selectable as `--tracker=OCSORT` / `--tracker=CBIoU`
      ([2026-08-18-ocsort-cbiou](2026-08-18-ocsort-cbiou/requirements.md)).
      Both are motion-only, so neither adds a dependency or a model asset.
- [ ] **Remaining trackers.** McByte extends BoT-SORT with a *temporally
      propagated* mask as an association cue: SAM seeds a tracklet's mask from
      its box, Cutie propagates it across frames. `neuriplo-tasks` already has
      instance segmentation (`InstanceSegmentationTask`), but that yields
      per-frame per-detection masks, not a per-tracklet propagated one — no
      SAM/Cutie-equivalent task exists upstream yet. Its non-mask half
      (clear-match locking around the assignment step) is implementable today.
      StrongSORT would reuse the BoTSORT Re-ID path; it has no row in the
      benchmark table in `docs/Tracking_Algorithms.md`, because the Roboflow
      suite does not implement it. The `MaskPropagator` seam from the
      detector-prompted SAM 3.1 item below is the propagation McByte needs;
      with a SAM 3.1 task upstream, only its association half remains.
- [ ] **SAM 3.1 mask-propagation tracker (detector-prompted).** Identity
      carried by propagating each object's mask with SAM 3.1 (Object
      Multiplex, 16 objects per bucket) instead of a motion model; the detector
      still prompts births, so `Detection` stays the only input type. Shipped:
      the `MaskPropagator` seam (`trackers/common/`), the detector-prompted
      loop (`trackers/SAM3/` + `Sam3Wrapper`), the `sam_*` CLI flags with
      per-algorithm defaults, and scripted-propagator tests — all without
      weights.
      Deferred to a follow-up: the CLI wiring (Group 4), gated on the stateful
      promptable video segmentation task in `neuriplo-tasks`, which does not
      exist yet. Until it lands, `--tracker=SAM3` fails at startup saying the
      propagator is unavailable (not a null-tracker error), and replay still
      needs `--source` because the tracker reads frames. Weights are gated and
      under the SAM License; none are shipped
      ([2026-10-10-sam3-video-tracker](2026-10-10-sam3-video-tracker/requirements.md)).
- [ ] **SAM 3.1 native video tracker.** A `--tracker=SAM3` batch mode that runs
      Meta's SAM 3.1 detector + Object Multiplex tracker natively through
      TensorRT, with no Python at runtime and no external detector. It adds a
      `BaseVideoTracker` seam separate from `BaseTracker`, behind
      `NEURIPLO_TRACK_WITH_SAM3` (default `OFF`). Scope is one text prompt,
      boxes out, masks internal, offline clips, one GPU. The
      [packet](2026-12-08-sam3-video-tracker/requirements.md) fixes the details;
      its Group 0 is a hard export-feasibility gate because no published
      TensorRT export of the 3.1 video loop exists. This is a separate
      capability from the detector-prompted tracker above; which mode owns
      `--tracker=SAM3` is an open question in the packet.
- [ ] **Decide what the mask cue is worth.** Measured for the first time on
      2026-09-22 ([2026-08-20-evaluation](2026-08-20-evaluation/validation.md)):
      the cue changes the tracking result on 43.8% / 56.7% / 71.1% of frames at
      `--mask_iou_weight` 0.25 / 0.5 / 1.0, while distinct identities fall
      38 → 32 → 28 and mean track length rises. A monotonic, dose-dependent
      response. This **overturns** the PR #4 conclusion that it "essentially
      never changes an association decision" — that finding came from eyeballing
      two overlays that were nearly empty because `ocsort_det_thresh` defaults
      to 0.6. Whether the cue *helps* is still unknown: fewer, longer tracks is
      what less fragmentation looks like and equally what merging two objects
      looks like, and telling them apart needs a clip with ground truth, which
      this repository does not have. Until then the default of 0 stands.
- [x] **Let masks reach the tracker.** `BaseTracker` has an
      `InstanceSegmentation` overload (default slices to `Detection`), the app
      extracts segmentation results, and OC-SORT and C-BIoU can blend mask IoU
      into association via `--mask_iou_weight`
      ([2026-08-18-mask-association](2026-08-18-mask-association/requirements.md)).
      The masks are per-frame, not propagated — this is the plumbing McByte
      would need, not McByte.
- [ ] **Batch and multi-stream processing.** `AppConfig::batch_size` exists and
      is parsed, but the pipeline processes one source frame-by-frame.
- [ ] **Performance instrumentation.** Per-stage timing (detect / track / draw)
      surfaced as a summary, so backend and tracker choices can be judged on
      latency and not just accuracy.

## Explicitly out of scope

Per [mission.md](mission.md): model training or export, new detector
implementations, novel tracking algorithms, and any server / VMS layer.
