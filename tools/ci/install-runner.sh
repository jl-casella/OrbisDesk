#!/usr/bin/env bash
set -euo pipefail
# GitHub-hosted Ubuntu 22.04 and the private NFS runner's Ubuntu 24.04 image.
# Keep the compiler generation fixed while selecting the matching LLVM apt suite.
source /etc/os-release
test "$ID" = ubuntu
case "$VERSION_CODENAME" in
  jammy|noble) ;;
  *) echo "Unsupported product runner OS: $ID $VERSION_CODENAME" >&2; exit 1 ;;
esac
sudo apt-get update -o Acquire::Retries=3 -o Acquire::http::Timeout=30
sudo apt-get install -y --no-install-recommends ca-certificates curl gnupg
curl --fail --location --retry 3 --connect-timeout 20 --max-time 120 \
  https://apt.llvm.org/llvm-snapshot.gpg.key -o /tmp/orbisdesk-llvm.asc
gpg --show-keys --with-colons /tmp/orbisdesk-llvm.asc | grep -q '6084F3CF814B57C1CF12EFD515CF4D18AF4F7421'
sudo gpg --dearmor --yes --output /usr/share/keyrings/orbisdesk-llvm.gpg /tmp/orbisdesk-llvm.asc
echo "deb [signed-by=/usr/share/keyrings/orbisdesk-llvm.gpg] https://apt.llvm.org/$VERSION_CODENAME/ llvm-toolchain-$VERSION_CODENAME-19 main" \
  | sudo tee /etc/apt/sources.list.d/orbisdesk-llvm.list >/dev/null
sudo apt-get update -o Acquire::Retries=3 -o Acquire::https::Timeout=30
sudo apt-get install -y --no-install-recommends \
  build-essential clang-19 clang-tools-19 lld-19 llvm-19 libc++-19-dev libc++abi-19-dev ccache \
  gcc-mingw-w64-i686 ninja-build pkg-config git unzip xvfb xauth \
  libvulkan1 mesa-vulkan-drivers libx11-dev libxext-dev libwayland-dev \
  libdecor-0-dev libxkbcommon-dev libglfw3-dev libgles2-mesa-dev \
  libasound2-dev libpulse-dev libopenal-dev libudev-dev libxcursor-dev \
  libxi-dev libxss-dev libxtst-dev libxrandr-dev
# Ubuntu renamed the FUSE 2 runtime package in Noble for the time64 transition.
if [ "$VERSION_CODENAME" = noble ]; then
  sudo apt-get install -y --no-install-recommends libfuse2t64
else
  sudo apt-get install -y --no-install-recommends libfuse2
fi
# SDL3's CheckX11 requires the RandR headers and library even under Xvfb.
pkg-config --exists xrandr
pkg-config --modversion xrandr
python3 -m pip install --disable-pip-version-check --upgrade --target .deps/linux-tools 'cmake==4.2.3' 'ninja==1.13.0'
clang-19 --version
command -v clang-scan-deps-19
clang-scan-deps-19 --version
.deps/linux-tools/bin/ninja --version
df -h .
