#!/bin/sh
# Builds the Linux x86-64 XeniOS + recomp binary in Docker and packs it as
# build/linux/Ziria-linux-x86_64.tar.gz. Run from anywhere on the Mac.
# Needs recomp/ppc generated and patches/xenios.patch applied (as for macOS).
set -e
REPO=$(cd "$(dirname "$0")/../.." && pwd)
docker build --platform linux/amd64 -t ziria-linux-build - < "$REPO/recomp/linux/Dockerfile"
# -j6: the Docker VM has about 8 GB and the generated files are large.
docker run --rm --platform linux/amd64 -v "$REPO:/src" -w /src ziria-linux-build sh -ec '
  cmake -S thirdparty/XeniOS -B build/linux -G "Ninja Multi-Config" -DXENIA_RECOMP_DIR=/src/recomp/xenia \
    -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++"  # Batocera may have an older libstdc++
  git config --global --add safe.directory "*"
  # version.h normally comes from xenia-build.py; same generator.
  (cd thirdparty/XeniOS && python3 -c "import importlib.util as u; s=u.spec_from_file_location(\"xb\",\"xenia-build.py\"); m=u.module_from_spec(s); s.loader.exec_module(m); m.generate_version_h(\"/src/build/linux\")")
  cmake --build build/linux --config Release --target xenia-app -j6
  cd build/linux
  rm -rf Ziria && mkdir -p Ziria
  # Copies the libraries Batocera may lack into Ziria/usr/lib (rpath set).
  linuxdeploy --appdir Ziria --executable bin/Linux/Release/xenia_edge
  cp /src/recomp/linux/ziria.sh Ziria/
  tar czf Ziria-linux-x86_64.tar.gz Ziria
'
ls -l "$REPO/build/linux/Ziria-linux-x86_64.tar.gz"
