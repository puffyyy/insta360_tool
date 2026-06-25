# Split ERP Panorama Into Views

Use `scripts/split_erp.py` to split one RGB equirectangular panorama image into
perspective crops. By default, it writes three views centered at yaw angles
`-120`, `0`, and `120` degrees, plus one vertically stacked image.

## Requirements

The script is standalone and does not depend on ROS or the Insta360 ROS driver.
It does require:

- `numpy`
- `opencv-python` / `cv2`
- `Pillow`

## Basic Usage

```bash
python scripts/split_erp.py <input_pano.png> <output_dir>
```

Example:

```bash
python scripts/split_erp.py input_pano.jpg /tmp/pano_views
```

This creates:

```text
/tmp/pano_views/
  pano_0_rgb.png
  pano_1_rgb.png
  pano_2_rgb.png
  pano_vertical_stack_rgb.png
```

## Native-Resolution Crops

Use `--patch-size native` when you want each crop size to be derived from the
input panorama dimensions and field of view instead of forcing a fixed square
size.

```bash
python scripts/split_erp.py input_pano.jpg /tmp/pano_views \
  --pitch 55 \
  --fov 45,120 \
  --patch-size native
```

For an input panorama with shape `(H, W, 3)`, native mode computes:

- crop height: `H * fov_height / 180`
- crop width: `W * fov_width / 360`

## Common Options

```bash
python scripts/split_erp.py input_pano.jpg /tmp/pano_views \
  --yaw-centers -120 0 120 \
  --pitch 45 \
  --fov 120 \
  --patch-size 224 \
  --view-prefix pano
```

Options:

- `--num-views`: number of output views. Default: `3`.
- `--yaw-centers`: yaw center angles in degrees. Required when `--num-views`
  is not `3`.
- `--pitch`: pitch angle in degrees. Default: `45`.
- `--fov`: scalar FOV, or `height,width` degrees. Default: `120`.
- `--patch-size`: scalar size, `height,width`, or `native`. Default: `224`.
- `--view-prefix`: prefix for per-view output files. Default: `pano`.
- `--no-stacked`: skip writing the vertical stack image.
- `--stacked-filename`: output filename for the stacked image. Default:
  `pano_vertical_stack_rgb.png`.

## Python API

The script can also be imported from Python:

```python
from scripts.split_erp import load_rgb_image, write_split_views

panorama = load_rgb_image("input_pano.jpg")
views = write_split_views(
    panorama,
    "/tmp/pano_views",
    pitch=55,
    fov="45,120",
    patch_size="native",
)
```

Useful functions:

- `extract_panorama_view(...)`: project one perspective crop from an RGB ERP
  panorama.
- `split_panorama_into_views(...)`: return multiple perspective crops.
- `vertical_stack_views(...)`: concatenate views vertically.
- `write_split_views(...)`: write per-view PNGs and optionally the stacked PNG.

## Notes

- Input images are converted to RGB before projection.
- Output images are saved as RGB PNG files.
- Longitude wraps around horizontally; latitude is clamped at the panorama
  poles.
