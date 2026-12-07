# A Linux arm64 build-and-render box for checking the viewer away from Omarchy: Debian's SDL3 and
# Mesa's software renderer (llvmpipe), with Xvfb for a display. tools/check.sh uses it.
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config libsdl3-dev libgles-dev libegl-dev libegl-mesa0 \
      libgl1-mesa-dri mesa-utils xvfb xauth python3 ca-certificates \
    && rm -rf /var/lib/apt/lists/*
