# A Linux build of rpglite: compiles the engine, the game and the tests, runs the tests, and
# starts the game once on a virtual screen to check it really runs.
#
#   docker build -t rpglite .     # builds, tests and smoke-runs the game (the build fails if any of it fails)
#   docker run --rm rpglite       # runs the tests again
#   ./docker-run.sh               # plays the game from the image on a Linux desktop (see the script)
#
# Playing needs a display: docker-run.sh lends the container the desktop's X display and GPU.
# Without Docker, build natively the same way (the packages below, then the cmake lines).
FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive
# Compilers and build tools, the X11, Wayland and OpenGL headers SDL3 builds against, the Mesa
# drivers that draw (hardware through /dev/dri, or software), and a virtual screen for checks.
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git ca-certificates pkg-config \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
        libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
        libegl1-mesa-dev libgl1-mesa-dev \
        libgl1-mesa-dri libglx-mesa0 libegl-mesa0 xvfb xauth \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . .
# The first configure downloads SDL3 and doctest (CMake FetchContent).
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build \
    && ctest --test-dir build --output-on-failure

# The game itself, for a couple of hundred frames on a virtual screen with Mesa's software
# renderer: the window opens, OpenGL 3.3 comes up, every shader compiles, the world draws.
RUN LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a -s "-screen 0 1280x720x24" \
        ./build/rpglite --foreground --no-vsync --window 1280x720 --quit-after 200 > /tmp/smoke.log 2>&1; \
    code=$?; cat /tmp/smoke.log; \
    test "$code" -eq 0 && ! grep -q "\[error\]" /tmp/smoke.log

CMD ["ctest", "--test-dir", "build", "--output-on-failure"]
