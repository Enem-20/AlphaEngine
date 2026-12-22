ARG UBUNTU_VERSION=22.04
FROM ubuntu:${UBUNTU_VERSION}
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential git ninja-build flex bison texinfo curl wget xz-utils \
    libgmp-dev libmpfr-dev libmpc-dev libisl-dev zlib1g-dev libzstd-dev \
    pkg-config ca-certificates rsync gosu file \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
    libwayland-dev libxkbcommon-dev libgl1-mesa-dev libegl1-mesa-dev \
    libasound2-dev libpulse-dev libudev-dev libdbus-1-dev \
    && rm -rf /var/lib/apt/lists/*
COPY cmake.sh /tmp/alpha-cmake.sh
RUN bash /tmp/alpha-cmake.sh
ENV PATH="/opt/alpha-tools/bin:${PATH}"
COPY entrypoint.sh /usr/local/bin/alpha-entrypoint
ENTRYPOINT ["/bin/bash", "/usr/local/bin/alpha-entrypoint"]
WORKDIR /workspace

USER root
RUN apt-get update && apt-get install -y --no-install-recommends libxss-dev libxtst-dev libxrender-dev libxinerama-dev libxkbcommon-x11-dev libxxf86vm-dev libdrm-dev libgbm-dev libibus-1.0-dev libpipewire-0.3-dev libjack-jackd2-dev libdecor-0-dev libsamplerate0-dev wayland-protocols liburing-dev && rm -rf /var/lib/apt/lists/*

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends glslang-tools spirv-tools libvulkan-dev libfribidi-dev libthai-dev libunwind-dev libusb-1.0-0-dev && rm -rf /var/lib/apt/lists/*


RUN apt-get update && apt-get install -y --no-install-recommends patchelf && rm -rf /var/lib/apt/lists/*
