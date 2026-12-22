# The Linux environment of the ci-linux-* targets (see docs/tech-stack.md). It holds only tools:
# ci/run.sh copies the commit under test into the container.
FROM docker.io/library/ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential clang libclang-rt-18-dev libssl-dev libsqlite3-dev zlib1g-dev libzstd-dev zstd \
        pkg-config git ca-certificates pipx \
    && rm -rf /var/lib/apt/lists/*

ENV PIPX_HOME=/opt/pipx PIPX_BIN_DIR=/usr/local/bin
RUN pipx install clang-format==22.1.8 && pipx install clang-tidy==22.1.8

WORKDIR /work
