#!/usr/bin/env bash
set -euo pipefail
# GitHub-hosted Ubuntu 22.04 only: LLVM 19's clang, lld and sanitizer runtimes for the Steam client host tests
# (ci-pr.yml, steam).
# The same verified apt.llvm.org key as tools/ci/install-runner.sh, and nothing else.
test "$(. /etc/os-release; echo "$VERSION_CODENAME")" = jammy
sudo apt-get update -o Acquire::Retries=3 -o Acquire::http::Timeout=30
sudo apt-get install -y --no-install-recommends ca-certificates curl gnupg
curl --fail --location --retry 3 --connect-timeout 20 --max-time 120 \
  https://apt.llvm.org/llvm-snapshot.gpg.key -o /tmp/orbisdesk-llvm.asc
gpg --show-keys --with-colons /tmp/orbisdesk-llvm.asc | grep -q '6084F3CF814B57C1CF12EFD515CF4D18AF4F7421'
sudo gpg --dearmor --yes --output /usr/share/keyrings/orbisdesk-llvm.gpg /tmp/orbisdesk-llvm.asc
echo 'deb [signed-by=/usr/share/keyrings/orbisdesk-llvm.gpg] https://apt.llvm.org/jammy/ llvm-toolchain-jammy-19 main' \
  | sudo tee /etc/apt/sources.list.d/orbisdesk-llvm.list >/dev/null
sudo apt-get update -o Acquire::Retries=3 -o Acquire::https::Timeout=30
sudo apt-get install -y --no-install-recommends clang-19 lld-19 libclang-rt-19-dev
clang++-19 --version
