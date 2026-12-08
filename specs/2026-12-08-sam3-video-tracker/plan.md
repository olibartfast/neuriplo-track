# Feature Plan — SAM 3.1 native video tracker

> **Historical record.** Written before the work and not maintained afterwards.
> For what is true today see the constitution in [../mission.md](../mission.md),
> [../tech-stack.md](../tech-stack.md) and [../roadmap.md](../roadmap.md).

Eleven groups, ordered so the export risk is retired before application work,
and the pure logic is testable before any GPU is required. Each group ends in
something observable.

Every group names the role that should execute it, per
[../orchestration.md](../orchestration.md). The scoreboard,
`cmake --workflow --preset scoreboard`, must pass at every group boundary.
`NEURIPLO_TRACK_WITH_SAM3` stays `OFF` for that command, so the scoreboard
remains GPU-free; the new pure-logic suites still run.

## Group 0 — Graph feasibility and contract (stop/go)

*Role: `architect` with an `implementer` for the export/reference scripts. This
group is not delegated to a cheap worker: a wrong graph boundary invalidates
every later group.*

1. Install the official `sam3` Python package in a throwaway environment and
   run `build_sam3_multiplex_video_predictor` on a 10-frame clip with one text
   prompt. Record the checkpoint hash, Python/PyTorch/CUDA versions, and the
   exact default settings used (`output_prob_thresh`, temporal
   disambiguation, offload flags).
2. Dump per-frame reference tensors and MOT-style boxes/ids to
   `tools/sam3/reference/` (git-ignored, or a checksum plus a small fixture;
   no weights).
3. Export candidate graphs to ONNX with `torch.onnx.export(..., dynamo=True)`:
   vision encoder, PCS detector, box-prompt tracker, memory encoder, mask
   decoder, and the multiplex tracking block. Inventory unsupported ops,
   custom plugins, and dynamic shapes.
4. Build TensorRT engines and run each graph on the reference inputs. Compare
   outputs to the Python reference, not to “it loaded”.
5. Write `tools/sam3/GRAPH_CONTRACT.md` and `manifest.schema.json`: graph
   names, tensor names, shapes, dtypes, state inputs/outputs, bucket size,
   image size, prompt dimension. This is the document the C++ implementation
   codes against.
6. Decide the orchestration split: which steps stay inside a graph, which are
   C++ (association, bucket allocation, hot-start, temporal re-prompt).

**Exit criteria:** the detector graph reproduces a reference image within the
V-0 tolerance, and one object propagates across 10 frames with mean mask IoU
≥ 0.95. If either fails after decomposition, **stop**: record the failure in
`validation.md`, update the roadmap, and replan. Do not start Group 1 on the
assumption that a later export will work.

**Observable:** `tools/sam3/GRAPH_CONTRACT.md` exists, every listed graph loads
and executes under TensorRT, and the 10-frame reference comparison is recorded.

## Group 1 — Build skeleton, config and CLI rules

*Role: `implementer` for the CMake/CLI plumbing; `architect` confirms the
`BaseVideoTracker` boundary before Group 8.*

7. Add `NEURIPLO_TRACK_WITH_SAM3` (default `OFF`). When `ON`, locate TensorRT
   and CUDA with `find_package(TensorRT)` / `find_package(CUDAToolkit)`; when
   absent, fail at configure time with the missing package name.
8. Split targets: `neuriplo-track-sam3-logic` (manifest, tokenizer,
   preprocessing, association, state machine; no TensorRT) and
   `neuriplo-track-sam3` (TensorRT runner + `Sam3VideoTracker`). The CLI links
   the latter only when the option is `ON`.
9. Add `include/Sam3Config.hpp` (or an equivalent options struct) and
   `AppConfig::sam3`; do not add fields to `TrackConfig`.
10. Recognise `SAM3` / `SAM-3` / `SAM3.1` / `SAM-3.1` in
    `canonicalTrackerName` (normalise the `.` as the existing function
    normalises `-`, `_` and spaces); add the mode to `--help`.
11. Add `validateSam3Options` and `makeSam3Config` as pure functions, following
    the existing `validateTrackerOverrides` / `validateEvaluationOptions`
    pattern. Reject detector flags, replay flags, `--classes`, `--labels`,
    missing prompt/engines/source, and capacities that are not a multiple of
    the bucket size. Use the existing `wasProvided` helper for every rejected
    detector flag so a defaulted value is not mistaken for a user override.
    Preserve whether `--min_confidence` was provided, as the replay path does
    with `wasProvided`, so SAM mode can default it to 0.5 without changing the
    other trackers' 0.25. Teach `CommandLineParser::validateArguments` that a
    SAM3 run needs source/prompt/engines instead of `--weights` and `--labels`,
    the same way it already special-cases `--detections`.
12. Add `tests/test_sam3_config.cpp` and register it as `sam3_config`.

**Observable:** the default scoreboard still passes; configuring with
`-DNEURIPLO_TRACK_WITH_SAM3=ON` on a machine without TensorRT fails with a
message naming TensorRT and CUDA; `--help` lists SAM3 and its flags;
`sam3_config` covers every rejection rule.

## Group 2 — Manifest, hashing and the engine seam

*Role: `implementer`.*

13. Parse `manifest.json` with `cv::FileStorage` (OpenCV is already a
    dependency; no JSON library). Validate required keys, graph names, tensor
    names, dtypes, shapes, bucket size, image size, prompt dimension, and the
    TensorRT major version.
14. Implement a small SHA-256 helper for checkpoint/engine integrity and test
    it against published vectors.
15. Define `ISam3Engine` (set inputs, execute, read outputs) and a
    `ScriptedEngine` test double. The pipeline depends on the interface, not on
    TensorRT.
16. Add `tests/test_sam3_manifest.cpp` for missing files, missing tensors,
    wrong dtypes, bad hashes, and a version mismatch.

**Observable:** a deliberately broken manifest fails with the file and key
named; the scripted engine drives the pipeline without a GPU.

## Group 3 — Tokenizer and preprocessing

*Role: `implementer`.*

17. Implement the prompt tokenizer in C++ (BPE, pad to 32 tokens; reject a
    prompt that exceeds 32), matching Python token IDs and attention masks.
    Record the vocabulary provenance and licence, or make its path a required
    asset per the open question.
18. Implement SAM 3.1 preprocessing: RGB, resize to 1008×1008 with the
    model's normalization, preserving the scale and offset needed to map boxes
    and masks back to source pixels.
19. Generate golden token vectors and pixel fixtures from Python; add
    `tests/test_sam3_preprocess.cpp`.

**Observable:** ten prompt strings (including punctuation and a non-ASCII
phrase) tokenise identically to Python; a fixture image's preprocessed tensor
matches the Python array within 1e-5.

## Group 4 — TensorRT runner and detector graph

*Role: `implementer`.*

20. Implement `TensorRtSam3Engine`: load `.plan`, create an execution context,
    set input shapes, bind device buffers, enqueue on a stream, and copy
    outputs back. Surface TensorRT diagnostics with the engine name.
21. Integrate the PCS detector graph: text tokens in; boxes, logits, presence
    scores and masks out; postprocess to `Sam3Detection` (box, score, mask)
    with `--min_confidence`.
22. Add postprocess tests against scripted detector outputs; add an optional
    GPU test against the Python single-image reference.

**Observable:** on a reference image, the detector's boxes are within 1 px and
mask IoU ≥ 0.98 of Python; no detector graph call requires a second engine.

## Group 5 — Single-object tracker and memory state

*Role: `implementer`. Keep this in one context; state bugs here look like
association bugs later.*

23. Integrate the box-prompt tracker graphs: image features, mask memory,
    object pointer, mask decoder. Define state tensors and their lifetime
    explicitly.
24. Implement one-object propagation across frames: conditioning frame,
    memory bank update, mask logits to binary, score filtering, box extraction.
25. Add a 10-frame parity check against the Python reference (optional GPU)
    and a state-machine test with scripted tensors (always-on).

**Observable:** one object propagates over 10 frames with mean mask IoU ≥ 0.95
and min ≥ 0.90 against Python; the scripted state test passes with no GPU.

## Group 6 — Object Multiplex and multi-object state

*Role: `implementer`, with `architect` review of bucket allocation and
lifetime.*

26. Implement bucket allocation: fixed capacity 16, up to four buckets
    (`--sam3_max_objects` ≤ 64), stable object-to-slot mapping, slot reuse only
    after a track is closed, and a clear error when capacity is exceeded.
27. Run the multiplex tracking block over buckets, sharing the memory bank as
    the upstream model does. Keep the per-bucket state independent.
28. Add a multi-object 10-frame parity check (16 objects) and a capacity test
    (17th object fails with the documented message).

**Observable:** a 16-object clip tracks with per-object mask IoU ≥ 0.95 against
Python, and the bucket mapping does not change identities across frames.

## Group 7 — Association, identity and temporal disambiguation

*Role: `architect` + `implementer`. Do not delegate the association cost
matrix or the identity lifecycle to a cheap worker; this is the invariant that
makes the feature useful.*

29. Port `_associate_det_trk`: IoU/IoM thresholds, high-confidence gating,
    one-to-one matching, new-detection indices, matched track ids,
    unmatched/empty masklets. CPU implementation first, masks downsampled to a
    bounded resolution; a GPU version is a later optimisation.
30. Port the hot-start/unmatched lifecycle and temporal re-prompting that the
    upstream default uses. Keep the thresholds in one place with the upstream
    names.
31. Add fixtures generated from Python for synthetic small masks: every
    new/matched/unmatched/empty decision must match exactly.
32. Add `tests/test_sam3_association.cpp`; no GPU.

**Observable:** all synthetic association fixtures match Python exactly; the
10-frame multi-object reference has no identity switches.

## Group 8 — `BaseVideoTracker` and application integration

*Role: `architect` for the interface; `implementer` for the app branch.*

33. Add `include/BaseVideoTracker.hpp` with `VideoFrameTracks` and the
    `next()` contract. Do not add a virtual, field or overload to
    `BaseTracker`.
34. Implement `Sam3VideoTracker`: construct from `Sam3Config`, start the
    session, expose one frame at a time, close cleanly on destruction and on
    error. It owns the prompt, engines, buckets and association state.
35. Add the app branch: when `--tracker=SAM3` and the target was not compiled,
    fail immediately with the `NEURIPLO_TRACK_WITH_SAM3` message; otherwise
    skip detector/engine creation, open the video source once for rendering
    (only when `--output` or `--display` asks for it), drive `next()`, write
    MOT rows with 1-based frame numbers, render boxes with the existing colour
    scheme, and keep `--display`/`--output` working. The rendering decoder is
    separate from SAM's internal clip loader; image-folder sources stay out of
    scope.
36. Add a startup-path test registered as `sam3_integration`: `--tracker=SAM3`
    with no engines fails before the video is opened and names the missing
    manifest; a fake-engine harness in the SAM3-enabled build produces MOT rows
    without a GPU.

**Observable:** the CLI runs the fake-engine path end to end and writes the
expected MOT rows; a real run constructs no detector (the log says so) and
uses the SAM prompt, not `--classes`.

## Group 9 — End-to-end parity, determinism and robustness

*Role: `implementer`, with `reviewer` reading the parity report.*

37. Add `tools/sam3/dump_reference.py` (official Python pipeline → MOT rows and
    per-frame boxes/scores/masks as JSON) and `tools/sam3/compare_mot.py`
    (match a reference dump against a MOT file, or two MOT files, and report
    IDF1/IDSW/box IoU). Both are developer tools, not build dependencies.
38. Run a 300-frame clip with one prompt and compare C++ to Python: IDF1
    ≥ 0.98, IDSW ≤ 1 per 300 frames, p95 box IoU ≥ 0.98.
39. Run the same C++ input twice: byte-identical MOT output with fixed
    engine/tactic settings. If TensorRT makes that impossible, record the
    observed variation and the tolerance instead of claiming determinism.
40. Exercise the error paths from R-9 and record the exact messages: missing
    manifest/engine, hash mismatch, wrong TensorRT major, long prompt, capacity,
    unreadable clip, OOM.
41. Measure a 300-frame 1080p / 16-object run: mean and p95 per-frame latency,
    peak GPU memory, and memory after the run. Record it; do not gate on FPS.

**Observable:** a parity report with the numbers above, a determinism result,
and an error-message transcript. Anything that could not run is recorded as
**not executed**, not as a pass.

## Group 10 — Packaging, docs and constitution

*Role: `implementer`, then `reviewer` for the whole packet.*

42. Add the SAM 3.1 section to `README.md`: build flag, gated-weights warning,
    asset layout, exact command, limitations (boxes only, one prompt, offline
    clip).
43. Update `docs/Tracking_Algorithms.md` with the detector + tracker +
    Object Multiplex design and a comparison table against SORT/ByteTrack/
    BoTSORT/OC-SORT/C-BIoU. Update `docs/System_Architecture.md` with
    `BaseVideoTracker` and the detector-bypass path.
44. Update `tech-stack.md`: `NEURIPLO_TRACK_WITH_SAM3`, TensorRT/CUDA as
    optional dependencies, the two new targets, the build-tree-only caveat,
    and the SAM License. Update `mission.md` with the video-tracker user and
    the second interface. Update `AGENTS.md` with the video-tracker procedure.
45. Add a third-party notices file covering the SAM License and the MIT notice
    for any code derived from sam3-trt. Confirm no weights, ONNX graphs or
    engines are tracked.
46. Update `roadmap.md` (this bullet checked only after Groups 0-10 pass) and
    verify every link per `AGENTS.md`.

**Observable:** a reader who has never seen the repository can build with
SAM3 enabled, lay out the assets, and run the command from the README alone.

## Sequencing notes

- **Group 0 is a stop/go gate.** Groups 1-3 are useful even if the video loop
  fails (the detector path and tooling stand on their own), but Groups 4-9 are
  not. Do not present a partial detector-only delivery as “SAM 3.1 video
  tracker support”.
- **Groups 1-3 can overlap** once Group 0 fixes the manifest contract.
- **Groups 5-7 are the high-risk core.** Keep them in one context and review
  state lifetimes and identity transitions explicitly. A cheap worker can add
  a CMake target or thread a flag; it cannot infer the mask-memory invariant.
- **Group 8 is architect work** because it adds a public interface. It should
  not be bundled with the association port.
- **Group 9 needs the gated checkpoint and a GPU.** If the environment cannot
  provide them, the group ends with “not executed” entries and the roadmap
  stays unchecked; it does not end with a claim of parity.
- **Group 10 is not optional.** The licence and asset rules are part of the
  feature, not paperwork after it.
