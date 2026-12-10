#!/usr/bin/env python3
"""Analyze a stationary CS20 benchmark directory without modifying its frames."""
from __future__ import annotations

import argparse
import csv
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def load_depth(path: Path, width: int, height: int) -> np.ndarray:
    values = np.fromfile(path, dtype="<u2")
    frame_pixels = width * height
    if values.size % frame_pixels:
        raise ValueError(f"{path} size is not a whole number of {width}x{height} frames")
    return values.reshape(-1, height, width)


def valid_median(frames: np.ndarray, minimum_valid: int) -> np.ndarray:
    valid = frames > 1  # SDK codes 0=no return, 1=saturated
    ordered = np.sort(np.where(valid, frames, np.iinfo(np.uint16).max), axis=0)
    counts = valid.sum(axis=0)
    rank = np.maximum(0, (counts - 1) // 2)
    result = np.take_along_axis(ordered, rank[None, :, :], axis=0)[0]
    result[counts < minimum_valid] = 0
    return result


def frame_deviations(frames: np.ndarray, reference: np.ndarray,
                     tolerance_mm: float) -> tuple[np.ndarray, np.ndarray]:
    reference_valid = reference > 1
    denom = max(1, int(reference_valid.sum()))
    error_pct = np.zeros(len(frames))
    new_invalid_pct = np.zeros(len(frames))
    for i, frame in enumerate(frames):
        valid = frame > 1
        newly_invalid = reference_valid & ~valid
        bad = reference_valid & valid & (np.abs(frame.astype(np.int32) - reference) > tolerance_mm)
        error_pct[i] = 100.0 * bad.sum() / denom
        new_invalid_pct[i] = 100.0 * newly_invalid.sum() / denom
    return error_pct, new_invalid_pct


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--width", type=int, default=320)
    parser.add_argument("--height", type=int, default=240)
    parser.add_argument("--depth-tolerance-mm", type=float, default=50.0)
    parser.add_argument("--corrupt-threshold-pct", type=float, default=5.0,
                        help="Flag frame if depth errors or new invalids exceed this percentage of reference-valid pixels")
    parser.add_argument("--median-window", type=int,
                        help="Also evaluate an odd trailing median window for a stationary scene")
    args = parser.parse_args()
    path = args.directory.resolve()
    frames = load_depth(path / "depth.u16le", args.width, args.height)
    if not len(frames):
        raise ValueError("No depth frames")
    if args.median_window is not None and (
        args.median_window < 3 or args.median_window % 2 == 0 or args.median_window > len(frames)
    ):
        parser.error("--median-window must be odd and between 3 and the frame count")

    timing = path / "frames.csv"
    intervals = np.empty(0)
    if timing.is_file() and timing.stat().st_size:
        with timing.open(newline="") as f:
            host_times = np.array([float(row["host_seconds"]) for row in csv.DictReader(f)])
        if len(host_times) != len(frames) or not np.all(np.isfinite(host_times)):
            raise ValueError("Host timestamp count or values do not match the saved depth stream")
        intervals = np.diff(host_times)
        if np.any(intervals <= 0):
            raise ValueError("Host timestamps must be strictly increasing")
    ir_path = path / "ir.u16le"
    ir = None
    if ir_path.is_file() and ir_path.stat().st_size:
        ir = load_depth(ir_path, args.width, args.height)
        if ir.shape != frames.shape:
            raise ValueError("IR frame count does not match the saved depth stream")

    reference = valid_median(frames, minimum_valid=1).astype(np.int32)
    reference_valid = reference > 1
    denom = max(1, int(reference_valid.sum()))
    error_pct, new_invalid_pct = frame_deviations(frames, reference, args.depth_tolerance_mm)
    flagged = (error_pct > args.corrupt_threshold_pct) | (new_invalid_pct > args.corrupt_threshold_pct)
    median_metrics = None
    if args.median_window:
        window = args.median_window
        merged = np.stack([
            valid_median(frames[end - window:end], minimum_valid=window // 2 + 1)
            for end in range(window, len(frames) + 1)
        ])
        merged_error, merged_invalid = frame_deviations(merged, reference, args.depth_tolerance_mm)
        threshold = args.corrupt_threshold_pct
        median_metrics = (
            len(merged),
            np.count_nonzero(flagged[window - 1:]),
            np.count_nonzero((merged_error > threshold) | (merged_invalid > threshold)),
            merged_error.mean(),
        )
    with (path / "frame_metrics.csv").open("w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["frame", "depth_error_over_tolerance_pct", "newly_invalid_pct", "flagged_corrupt"])
        writer.writerows((i, f"{error_pct[i]:.6f}", f"{new_invalid_pct[i]:.6f}", int(flagged[i]))
                         for i in range(len(frames)))

    # Keep one signed error per comparable pixel for a wrap-offset histogram.
    diffs = []
    for frame in frames:
        comparable = reference_valid & (frame > 1)
        diffs.append(frame[comparable].astype(np.int32) - reference[comparable].astype(np.int32))
    differences = np.concatenate(diffs) if diffs else np.empty(0, dtype=np.int32)
    summary = path / "analysis.txt"
    with summary.open("w") as f:
        f.write(f"frames={len(frames)}\nreference_valid_pixels={denom}\n")
        f.write(f"depth_tolerance_mm={args.depth_tolerance_mm}\nframe_corruption_threshold_pct={args.corrupt_threshold_pct}\n")
        f.write("frame_corruption_rule=depth_error_over_tolerance_pct OR newly_invalid_pct exceeds threshold\n")
        f.write(f"corrupted_frames={int(flagged.sum())}\ncorrupted_frames_pct={100*flagged.mean():.6f}\n")
        f.write(f"mean_depth_error_over_tolerance_pct={error_pct.mean():.6f}\n")
        f.write(f"p95_depth_error_over_tolerance_pct={np.percentile(error_pct,95):.6f}\n")
        f.write(f"mean_newly_invalid_pct={new_invalid_pct.mean():.6f}\n")
        f.write(f"p95_newly_invalid_pct={np.percentile(new_invalid_pct,95):.6f}\n")
        for offset in (-3170, -1585, 1585, 3170):
            f.write(f"signed_pixel_errors_within_75mm_of_{offset}={int(np.sum(np.abs(differences-offset)<=75))}\n")
        if median_metrics is not None:
            count, original, merged, mean_error = median_metrics
            f.write(f"trailing_median_window={args.median_window}\n")
            f.write(f"trailing_median_comparison_frames={count}\n")
            f.write(f"trailing_median_input_flagged_frames={original}\n")
            f.write(f"trailing_median_output_flagged_frames={merged}\n")
            f.write(f"trailing_median_mean_depth_error_pct={mean_error:.6f}\n")
            if intervals.size:
                spans = host_times[args.median_window - 1:] - host_times[:count]
                f.write(f"trailing_median_p50_support_span_ms={1000 * np.median(spans):.6f}\n")
        if intervals.size:
            f.write(f"host_delivery_fps={1 / intervals.mean():.6f}\n")
            for percentile in (0, 50, 90, 100):
                f.write(f"host_interval_p{percentile}_ms={1000 * np.percentile(intervals, percentile):.6f}\n")
        if ir is not None:
            repeated_ir = np.all(ir[1:] == ir[:-1], axis=(1, 2))
            repeated_depth = np.all(frames[1:] == frames[:-1], axis=(1, 2))
            f.write(f"adjacent_identical_ir_pairs={repeated_ir.sum()}\n")
            f.write(f"adjacent_identical_depth_pairs={repeated_depth.sum()}\n")
            f.write(f"adjacent_identical_ir_pairs_with_changed_depth={(repeated_ir & ~repeated_depth).sum()}\n")
        f.write("corruption percentage is a configurable operational threshold, not a sensor ground-truth label\n")

    fig, axes = plt.subplots(1, 2, figsize=(12, 4.5))
    axes[0].plot(error_pct, color="#345995", lw=0.8, label="Depth error > 50 mm")
    axes[0].plot(new_invalid_pct, color="#d1495b", lw=0.8, label="New invalid pixels")
    axes[0].axhline(args.corrupt_threshold_pct, color="black", ls="--", lw=0.8)
    axes[0].set(xlabel="Frame", ylabel="Reference-valid pixels (%)", title="Per-frame stationary deviation")
    axes[0].legend(fontsize=8); axes[0].grid(alpha=0.2)
    axes[1].hist(differences, bins=np.arange(-4000, 4001, 25), color="#345995", log=True)
    for offset in (-3170, -1585, 1585, 3170):
        axes[1].axvline(offset, color="#d1495b", ls="--", lw=0.8)
    axes[1].set(xlim=(-4000, 4000), xlabel="Frame depth − temporal median (mm)", ylabel="Pixel samples (log scale)",
                title="Signed error histogram; dashed lines at wrap offsets")
    axes[1].grid(alpha=0.2)
    fig.suptitle(path.name)
    fig.tight_layout()
    fig.savefig(path / "analysis.png", dpi=160)
    print(summary.read_text(), end="")
    print(f"plot={path / 'analysis.png'}")


if __name__ == "__main__":
    main()
