# Insta360 X5 ROS Workspace

This repository is a ROS catkin workspace for an Insta360 X5 camera driver.
The driver package in
`catkin_ws/src/insta360_ros_driver` is forked from
[`ai4ce/insta360_ros_driver`](https://github.com/ai4ce/insta360_ros_driver)
and adapted here for the Insta360 X5.

The recommended way to use this workspace is through a Docker container. The
native build path is still documented below, but Docker is easier because the
Insta360 SDK, MediaSDK, ROS Noetic, USB access, display forwarding, and library
paths all need to line up.

## What This Fork Does

The upstream driver targets Ubuntu 20.04 / ROS Noetic and publishes raw YUV
frames plus optional front/back compressed images for older Insta360 cameras.
This workspace keeps that ROS package structure, but the X5-adapted C++ node
uses the Insta360 SDK realtime stitcher and publishes a stitched ERP image:

- `/insta_image_stitched`: `sensor_msgs/Image`, BGR, stitched panorama.
- `/insta_image_yuv`: legacy raw YUV topic from the upstream flow. The old
  decode-and-publish path is currently commented out in the X5 node.
- `/front_camera_image/compressed` and `/back_camera_image/compressed`: legacy
  split-image outputs produced only when `/insta_image_yuv` is available.

For the X5 path, start by checking `/insta_image_stitched`.

## Repository Layout

```text
.
+-- catkin_ws/
|   +-- src/
|       +-- insta360_ros_driver/
|           +-- launch/              # ROS launch files
|           +-- config/config.yaml   # bag paths and camera intrinsics
|           +-- src/main.cpp         # X5 camera + realtime stitcher node
|           +-- scripts/             # ROS processing and recording helpers
|           +-- lib/                 # SDK/runtime libraries staged for build
|           +-- rundocker.sh         # Docker runtime helper
+-- scripts/
    +-- split_erp.py                 # standalone ERP panorama splitter
    +-- split_usage.md
```

## Docker Quick Start

The checked-in runtime helper expects a Docker image named `insta_ros:v4`.
This repository does not include the Dockerfile. The intended image is built
from a Docker base image that already has ROS 1 installed, then the driver is
built inside that container by following the original
`catkin_ws/src/insta360_ros_driver/README.md` installation steps.

In practice, the Docker build should do the same setup as the original README:

- Start from a ROS 1 image, normally Ubuntu 20.04 with ROS Noetic.
- Put this package under a catkin workspace at `catkin_ws/src/`.
- Add the Insta360 SDK `camera` and `stream` headers under the package
  `include/` directory.
- Add `libCameraSDK.so` under the package `lib/` directory.
- Install the ROS/system dependencies with `rosdep install --from-paths src
  --ignore-src -r -y`.
- Build the workspace with `catkin build`.
- Install MediaSDK in the image, since the X5 stitcher links against it.
- Add NVIDIA runtime support if your image uses GPU acceleration.

If your Dockerfile is outside this repository, build the image from that build
context:

```bash
docker build -t insta_ros:v4 <path-to-docker-build-context>
```

Then connect the Insta360 X5 over USB and allow local X11 clients if you want
GUI tools such as RViz or `rqt_image_view`:

```bash
xhost +local:root
```

Run the driver container:

```bash
cd catkin_ws/src/insta360_ros_driver
chmod +x rundocker.sh
./rundocker.sh
```

`rundocker.sh` starts:

```bash
sudo docker run -it --rm \
  --name insta_ros \
  --network host \
  --privileged \
  --gpus all \
  --env DISPLAY=$DISPLAY \
  --env QT_X11_NO_MITSHM=1 \
  --env NVIDIA_DRIVER_CAPABILITIES=all \
  --volume="/tmp/.X11-unix:/tmp/.X11-unix:rw" \
  -v /dev/bus/usb:/dev/bus/usb \
  insta_ros:v4 \
  bash -ic "roslaunch insta360_ros_driver bringup.launch"
```

If you only need the X5 stitched ERP output, you can launch with the legacy
compression node disabled:

```bash
roslaunch insta360_ros_driver bringup.launch compress:=false
```

## Check The Camera Stream

In another terminal inside the same ROS environment:

```bash
rostopic list | grep insta
rostopic hz /insta_image_stitched
```

Preview the stitched image:

```bash
rqt_image_view /insta_image_stitched
```

or record the stitched output directly:

```bash
rosbag record -O x5_stitched.bag /insta_image_stitched
```

## ROS Launch Files

From a sourced catkin workspace:

```bash
source /opt/ros/noetic/setup.bash
source /path/to/catkin_ws/devel/setup.bash
```

Common launch commands:

```bash
# Start the camera driver.
roslaunch insta360_ros_driver bringup.launch

# Start the X5 stitcher without the legacy raw-YUV compression helper.
roslaunch insta360_ros_driver bringup.launch compress:=false

# Enable legacy live undistortion if the raw-YUV path is active.
roslaunch insta360_ros_driver bringup.launch undistort:=true

# Record legacy raw/compressed topics using config/config.yaml paths.
roslaunch insta360_ros_driver bag_record.launch bag_type:=compressed
```

The inherited `bag_record.launch` records the upstream raw/compressed topics.
For the current X5 stitched ERP output, use `rosbag record
/insta_image_stitched` unless the recording script has been updated for the new
topic.

## Configuration

Edit:

```text
catkin_ws/src/insta360_ros_driver/config/config.yaml
```

This file controls:

- `raw_bag_folder`
- `compressed_bag_folder`
- `undistorted_bag_folder`
- `K` camera matrix used by the legacy undistortion helper
- `D` distortion coefficients used by the legacy undistortion helper

The X5 stitched output size is currently set in
`catkin_ws/src/insta360_ros_driver/src/main.cpp`:

```cpp
stitcher->SetOutputSize(1920, 960);
```

## Native Host Build

Use Docker first unless you specifically need a host build.

Host assumptions:

- Ubuntu 20.04.
- ROS Noetic.
- `catkin_tools`.
- Insta360 SDK headers copied into
  `catkin_ws/src/insta360_ros_driver/include/`.
- `libCameraSDK.so` available in
  `catkin_ws/src/insta360_ros_driver/lib/`.
- MediaSDK installed on the host. This repository stages a MediaSDK `.deb`
  under `catkin_ws/src/insta360_ros_driver/lib/`.

Install ROS and system dependencies:

```bash
sudo apt-get update
sudo apt-get install -y \
  python3-catkin-tools \
  ros-noetic-camera-info-manager \
  ros-noetic-cv-bridge \
  ros-noetic-image-transport \
  ros-noetic-rqt-image-view \
  ros-noetic-rviz \
  libavcodec-dev \
  libavformat-dev \
  libavutil-dev \
  libswscale-dev
```

Build:

```bash
cd catkin_ws
source /opt/ros/noetic/setup.bash
rosdep install --from-paths src --ignore-src -r -y
catkin build
source devel/setup.bash
```

Set up USB permissions if you are not running through a privileged container:

```bash
rosrun insta360_ros_driver setup.sh
```

Then launch:

```bash
roslaunch insta360_ros_driver bringup.launch compress:=false
```

## ERP Panorama Splitting Utility

The root `scripts/split_erp.py` utility is standalone and does not require ROS.
It splits one RGB equirectangular panorama into perspective crops.

Install its Python dependencies in your preferred environment:

```bash
pip install numpy opencv-python Pillow
```

Run:

```bash
python scripts/split_erp.py input_pano.jpg /tmp/pano_views
```

Default outputs:

```text
/tmp/pano_views/
  pano_0_rgb.png
  pano_1_rgb.png
  pano_2_rgb.png
  pano_vertical_stack_rgb.png
```

See `scripts/split_usage.md` for more options.

## Troubleshooting

`no device found.`

- Check that the X5 is connected over USB and visible with `lsusb`.
- The run container must use `--privileged` and mount `/dev/bus/usb`.
- If running on the host, run `rosrun insta360_ros_driver setup.sh`.

GUI tools do not open.

- Check that `DISPLAY` is set.
- Run `xhost +local:root` on the host before starting the container.
- Make sure `/tmp/.X11-unix` is mounted into the container.

Linker errors for `CameraSDK` or `MediaSDK`.

- Confirm the Insta360 SDK headers are available under the package `include/`
  directory.
- Confirm `libCameraSDK.so` is available under the package `lib/` directory or
  another linker-visible location.
- Install the MediaSDK runtime/development package inside the Docker image or
  on the host.

No images on `/front_camera_image/compressed`.

- That topic belongs to the legacy raw-YUV processing path.
- For the current X5 stitcher flow, check `/insta_image_stitched` first.

## Upstream

Original project:
[`ai4ce/insta360_ros_driver`](https://github.com/ai4ce/insta360_ros_driver)

This workspace keeps the upstream ROS package organization while adapting the
camera bringup path for the Insta360 X5.
