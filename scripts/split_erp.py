"""Standalone panorama image splitter.

This file intentionally does not import openpi. It contains a copy of the
equirectangular-panorama projection logic used by SplitPanoramaIntoViews and can
be run directly on a panorama PNG/JPG.
"""

from __future__ import annotations

import argparse
import pathlib
from collections.abc import Sequence

import cv2
import numpy as np
from PIL import Image


NumericPair = float | int | str | tuple[float, float] | tuple[int, int]
PatchSize = int | str | tuple[int, int]


def _parse_numeric_pair(value: NumericPair) -> tuple[float, float]:
    if isinstance(value, tuple):
        if len(value) != 2:
            raise ValueError(f"Expected a pair, got {value}.")
        return float(value[0]), float(value[1])

    if isinstance(value, str):
        text = value.strip()
        for separator in (",", "x", " "):
            if separator in text:
                parts = [part for part in text.replace("X", "x").split(separator) if part]
                if len(parts) != 2:
                    raise ValueError(f"Expected a scalar or pair, got {value!r}.")
                return float(parts[0]), float(parts[1])
        return float(text), float(text)

    return float(value), float(value)


def _parse_int_pair(value: PatchSize) -> tuple[int, int]:
    height, width = _parse_numeric_pair(value)
    return int(height), int(width)


def resolve_panorama_patch_size(
    value: PatchSize,
    *,
    panorama_shape: tuple[int, int, int],
    fov: tuple[float, float],
) -> tuple[int, int]:
    """Return output crop size as (height, width).

    If value is "native", the crop size is derived from the panorama dimensions
    and field of view.
    """

    if isinstance(value, str) and value.strip().lower() == "native":
        panorama_height, panorama_width = panorama_shape[:2]
        fov_height, fov_width = fov
        native_height = max(1, int(round(panorama_height * (fov_height / 180.0))))
        native_width = max(1, int(round(panorama_width * (fov_width / 360.0))))
        return native_height, native_width
    return _parse_int_pair(value)


def extract_panorama_view(
    panorama: np.ndarray,
    *,
    yaw_degrees: float,
    pitch_degrees: float,
    fov: tuple[float, float],
    patch_size: tuple[int, int],
) -> np.ndarray:
    """Project one perspective view from an RGB equirectangular panorama."""

    pano = np.asarray(panorama)
    if pano.ndim != 3 or pano.shape[-1] != 3:
        raise ValueError(f"Expected panorama image with shape (H, W, 3), got {pano.shape}.")

    out_h, out_w = patch_size
    fov_h, fov_w = np.deg2rad(np.asarray(fov, dtype=np.float32))

    xs = np.linspace(-1.0, 1.0, out_w, dtype=np.float32)
    ys = np.linspace(-1.0, 1.0, out_h, dtype=np.float32)
    grid_x, grid_y = np.meshgrid(xs, ys)

    x = np.ones_like(grid_x)
    y = np.tan(fov_w / 2.0) * grid_x
    z = -np.tan(fov_h / 2.0) * grid_y
    dirs = np.stack([x, y, z], axis=-1)
    dirs /= np.linalg.norm(dirs, axis=-1, keepdims=True)

    yaw = np.deg2rad(np.float32(yaw_degrees))
    pitch = np.deg2rad(np.float32(pitch_degrees))
    cos_yaw, sin_yaw = np.cos(yaw), np.sin(yaw)
    cos_pitch, sin_pitch = np.cos(pitch), np.sin(pitch)

    rot_yaw = np.asarray(
        [[cos_yaw, -sin_yaw, 0.0], [sin_yaw, cos_yaw, 0.0], [0.0, 0.0, 1.0]],
        dtype=np.float32,
    )
    rot_pitch = np.asarray(
        [[cos_pitch, 0.0, sin_pitch], [0.0, 1.0, 0.0], [-sin_pitch, 0.0, cos_pitch]],
        dtype=np.float32,
    )
    dirs = dirs @ rot_pitch.T @ rot_yaw.T

    longitude = np.arctan2(dirs[..., 1], dirs[..., 0])
    latitude = np.arcsin(np.clip(dirs[..., 2], -1.0, 1.0))

    pano_h, pano_w = pano.shape[:2]
    map_x = ((longitude / (2.0 * np.pi)) + 0.5) * pano_w
    map_y = (0.5 - latitude / np.pi) * (pano_h - 1)
    map_x = np.mod(map_x, pano_w).astype(np.float32, copy=False)
    map_y = np.clip(map_y, 0.0, pano_h - 1).astype(np.float32, copy=False)

    return cv2.remap(pano, map_x, map_y, interpolation=cv2.INTER_LINEAR, borderMode=cv2.BORDER_WRAP)


def split_panorama_into_views(
    panorama: np.ndarray,
    *,
    num_views: int = 3,
    yaw_centers: Sequence[float] | None = None,
    pitch: float = 45.0,
    fov: NumericPair = "120",
    patch_size: PatchSize = "224",
) -> list[np.ndarray]:
    """Split one RGB panorama into perspective crops.

    Defaults match the repo transform: three views centered at -120, 0, and
    120 degrees.
    """

    if yaw_centers is None:
        if num_views != 3:
            raise ValueError("yaw_centers must be provided when num_views is not 3.")
        yaw_centers = (-120.0, 0.0, 120.0)
    if len(yaw_centers) != num_views:
        raise ValueError(f"Expected {num_views} yaw centers, got {len(yaw_centers)}.")

    fov_pair = _parse_numeric_pair(fov)
    resolved_patch_size = resolve_panorama_patch_size(
        patch_size,
        panorama_shape=np.asarray(panorama).shape,
        fov=fov_pair,
    )
    return [
        extract_panorama_view(
            panorama,
            yaw_degrees=float(yaw),
            pitch_degrees=float(pitch),
            fov=fov_pair,
            patch_size=resolved_patch_size,
        )
        for yaw in yaw_centers
    ]


def vertical_stack_views(views: Sequence[np.ndarray]) -> np.ndarray:
    if not views:
        raise ValueError("Expected at least one view to stack.")
    return np.concatenate([np.asarray(view) for view in views], axis=0)


def load_rgb_image(path: str | pathlib.Path) -> np.ndarray:
    return np.asarray(Image.open(path).convert("RGB"))


def save_rgb_image(path: str | pathlib.Path, image: np.ndarray) -> None:
    Image.fromarray(np.asarray(image, dtype=np.uint8), mode="RGB").save(path)


def write_split_views(
    panorama: np.ndarray,
    output_dir: str | pathlib.Path,
    *,
    num_views: int = 3,
    yaw_centers: Sequence[float] | None = None,
    pitch: float = 45.0,
    fov: NumericPair = "120",
    patch_size: PatchSize = "224",
    view_prefix: str = "pano",
    write_stacked: bool = True,
    stacked_filename: str = "pano_vertical_stack_rgb.png",
) -> list[np.ndarray]:
    output_path = pathlib.Path(output_dir)
    output_path.mkdir(parents=True, exist_ok=True)

    views = split_panorama_into_views(
        panorama,
        num_views=num_views,
        yaw_centers=yaw_centers,
        pitch=pitch,
        fov=fov,
        patch_size=patch_size,
    )
    for index, view in enumerate(views):
        save_rgb_image(output_path / f"{view_prefix}_{index}_rgb.png", view)
    if write_stacked:
        save_rgb_image(output_path / stacked_filename, vertical_stack_views(views))
    return views


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Split an RGB equirectangular panorama into perspective views.")
    parser.add_argument("input_image", help="Input panorama PNG/JPG path.")
    parser.add_argument("output_dir", help="Directory where view images will be written.")
    parser.add_argument("--num-views", type=int, default=3)
    parser.add_argument("--yaw-centers", type=float, nargs="+", default=None)
    parser.add_argument("--pitch", type=float, default=45.0)
    parser.add_argument("--fov", default="120", help="Scalar FOV or pair like '45,120' as height,width degrees.")
    parser.add_argument("--patch-size", default="224", help="Scalar size, pair like '224,448', or 'native'.")
    parser.add_argument("--view-prefix", default="pano", help="Output prefix for split views.")
    parser.add_argument("--no-stacked", action="store_true", help="Do not write the vertical stacked image.")
    parser.add_argument("--stacked-filename", default="pano_vertical_stack_rgb.png")
    return parser


def main(argv: Sequence[str] | None = None) -> None:
    args = _build_parser().parse_args(argv)
    panorama = load_rgb_image(args.input_image)
    write_split_views(
        panorama,
        args.output_dir,
        num_views=args.num_views,
        yaw_centers=args.yaw_centers,
        pitch=args.pitch,
        fov=args.fov,
        patch_size=args.patch_size,
        view_prefix=args.view_prefix,
        write_stacked=not args.no_stacked,
        stacked_filename=args.stacked_filename,
    )


if __name__ == "__main__":
    main()
