# A Linux build of rpglite: compiles the engine, the game and the tests, and runs the tests.
#
#   docker build -t rpglite .     # builds everything and runs the tests (the build fails if one fails)
#   docker run --rm rpglite       # runs the tests again
#
# The game itself needs a display and an OpenGL 3.3 driver, which a plain container doesn't
# have; this image is for building and testing. To play on Linux, build natively the same way
# (the packages below, then the cmake lines).
FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive
# Compilers and build tools, plus the X11, Wayland and OpenGL headers SDL3 builds against.
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git ca-certificates pkg-config \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
        libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
        libegl1-mesa-dev libgl1-mesa-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . .
# The first configure downloads SDL3 and doctest (CMake FetchContent).
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build \
    && ctest --test-dir build --output-on-failure

CMD ["ctest", "--test-dir", "build", "--output-on-failure"]
