"""Tyranox - crazy: Exact 1 -> s*s pixel replication for images."""

import argparse
from pathlib import Path
import cv2
import numpy as np


def tyranox_crazy_upscale(img: np.ndarray, scale: int) -> np.ndarray:
    """Replicate every pixel into an exact scale x scale identical block."""
    if scale < 1:
        raise ValueError("scale must be >= 1")
    return np.repeat(np.repeat(img, scale, axis=0), scale, axis=1)


def verify_exact(src: np.ndarray, dst: np.ndarray, scale: int) -> bool:
    """Verify 100% of scale x scale blocks match their source pixel identically."""
    h, w = src.shape[:2]
    blocks = dst.reshape(h, scale, w, scale, *src.shape[2:])
    expected = src[:, None, :, None, ...]
    return bool(np.all(blocks == expected))


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Exact 1 -> s x s image pixel replicator (Tyranox - crazy)"
    )
    parser.add_argument("input", help="Path to input image (.png, .jpg, .bmp, .webp)")
    parser.add_argument(
        "-s",
        "--scale",
        type=int,
        default=2,
        help="Integer scale factor: 2 (1->4), 3 (1->9), 4 (1->16), ...",
    )
    parser.add_argument(
        "-o",
        "--output",
        help="Output PNG path (default: <input>_tyranox_<scale>x.png)",
    )
    args = parser.parse_args()

    in_path = Path(args.input)
    img = cv2.imread(str(in_path), cv2.IMREAD_UNCHANGED)
    if img is None:
        raise FileNotFoundError(f"Could not read image: {in_path}")

    out = tyranox_crazy_upscale(img, args.scale)
    assert verify_exact(img, out, args.scale), "Pixel replication mismatch!"

    out_path = (
        Path(args.output)
        if args.output
        else in_path.with_name(f"{in_path.stem}_tyranox_{args.scale}x.png")
    )
    cv2.imwrite(str(out_path), out)

    h, w = img.shape[:2]
    oh, ow = out.shape[:2]
    print(
        f"Done: {w}x{h} -> {ow}x{oh} ({args.scale}x, 1->{args.scale**2} exact pixels) | Saved: {out_path}"
    )


if __name__ == "__main__":
    main()
