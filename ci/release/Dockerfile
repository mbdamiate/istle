# Where the built program for Linux is made (ADR-093): a system old enough for its program to run on
# newer ones, as it needs the glibc of the one that built it. It holds only tools: ci/release.sh
# copies the commit into the container.
FROM docker.io/library/ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential libssl-dev libsqlite3-dev zlib1g-dev libzstd-dev pkg-config \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /work
