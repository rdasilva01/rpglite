#!/bin/sh
# Plays rpglite from its Docker image on a Linux desktop (X11, or Wayland through XWayland).
#
#   docker build -t rpglite .      # once, and again after changes
#   ./docker-run.sh [game options] # e.g. ./docker-run.sh --seed 42
#
# The container borrows this desktop's X display, and the GPU through /dev/dri (Intel, AMD).
#   RPGLITE_NVIDIA=1 ./docker-run.sh     # NVIDIA: needs the NVIDIA Container Toolkit
#   RPGLITE_SOFTWARE=1 ./docker-run.sh   # no GPU: Mesa's software renderer (slow, but it works)
# Saves and settings live in the Docker volume "rpglite-saves", so they outlast the container.
set -e

IMAGE="${RPGLITE_IMAGE:-rpglite}"

if [ -z "$DISPLAY" ]; then
    echo "No DISPLAY set: run this from a desktop session (X11 or XWayland)." >&2
    exit 1
fi

# Let local containers draw on this X display while the game runs.
if command -v xhost >/dev/null 2>&1; then
    xhost +local:docker >/dev/null
    trap 'xhost -local:docker >/dev/null' EXIT
fi

if [ -n "$RPGLITE_NVIDIA" ]; then
    GPU="--gpus all -e NVIDIA_DRIVER_CAPABILITIES=all"
elif [ -n "$RPGLITE_SOFTWARE" ] || [ ! -e /dev/dri ]; then
    GPU="-e LIBGL_ALWAYS_SOFTWARE=1"
else
    GPU="--device /dev/dri"
fi

# shellcheck disable=SC2086  # $GPU is several words on purpose
docker run --rm -it \
    -e DISPLAY="$DISPLAY" -e SDL_VIDEODRIVER=x11 \
    -v /tmp/.X11-unix:/tmp/.X11-unix \
    -v rpglite-saves:/root/.local/share \
    $GPU "$IMAGE" ./build/rpglite "$@"
