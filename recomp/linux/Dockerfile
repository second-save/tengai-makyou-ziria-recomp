# Linux x86-64 build environment for the XeniOS + recomp build.
# Same toolchain as XeniOS's Linux CI (.github/workflows/build.yml): Ubuntu
# 22.04 (glibc 2.35, so the binary runs on newer distros and Batocera),
# clang 21, libstdc++ from g++-14.
FROM --platform=linux/amd64 ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates wget gnupg software-properties-common lsb-release \
      python3 git file && \
    wget -qO- https://apt.llvm.org/llvm-snapshot.gpg.key > /etc/apt/trusted.gpg.d/apt.llvm.org.asc && \
    apt-add-repository --no-update "deb http://apt.llvm.org/jammy/ llvm-toolchain-jammy-21 main" && \
    add-apt-repository -y --no-update ppa:ubuntu-toolchain-r/test && \
    apt-get update && apt-get install -y --no-install-recommends \
      clang-21 lld-21 libclang-rt-21-dev llvm-21 g++-14 ninja-build \
      libgtk-3-dev libx11-xcb-dev libfontconfig1-dev libxtst-dev liblz4-dev libvulkan-dev \
      libasound2-dev libpulse-dev libudev-dev libdbus-1-dev libcurl4-openssl-dev \
      libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
      libxss-dev libxkbcommon-dev libxfixes-dev python3-pip && \
    pip3 install cmake==3.31.6 && rm -rf /var/lib/apt/lists/*
# slangc compiles the built-in shaders; version kept in step with SLANG_VERSION
# in thirdparty/XeniOS/xenia-build.py.
RUN mkdir /opt/slang && \
    wget -qO- https://github.com/shader-slang/slang/releases/download/v2026.8/slang-2026.8-linux-x86_64.tar.gz \
      | tar xz -C /opt/slang
# linuxdeploy gathers the binary's libraries into a folder. Its AppImage is
# extracted: the AppImage magic at offset 8 stops emulated amd64 from running it.
RUN cd /opt && wget -q -O ld.AppImage \
      https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage && \
    printf '\0\0\0' | dd of=ld.AppImage bs=1 seek=8 conv=notrunc && chmod +x ld.AppImage && \
    ./ld.AppImage --appimage-extract && rm ld.AppImage && \
    ln -s /opt/squashfs-root/AppRun /usr/local/bin/linuxdeploy
ENV CC=clang-21 CXX=clang++-21 SLANGC_PATH=/opt/slang/bin/slangc
