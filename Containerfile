# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
# Builds gtavi-menu.elf with the exact tools of a release, into build/:
#
#   podman build -o build .
#   docker build -f Containerfile -o build .
#
# Another compiler, linker or SDK makes a working file with other bytes; only here do versions matter.

# docker.io/library/fedora:45 as it was when this pin was taken. Fedora's own registry refuses some build servers.
ARG MENU_BASE=docker.io/library/fedora@sha256:a7d72ba2745b100a3351087472e5ee7b2450af7cf331e7673007e3817612839c
# Where the SDK is installed: the pin's path, where the build looks for it.
ARG PS5_SDK_PATH=/opt/ps5-payload-sdk

# --- Stage 1: the PS5 payload SDK, built from its source at one commit -------------------------------
FROM ${MENU_BASE} AS sdk
ARG PS5_SDK_PATH

# Fedora's `fedora` and `updates` repositories drop an update when a newer one replaces it; its updates
# archive keeps it. fedora-repos-archive adds that repository, with package signature checks on, and an
# exact version that no repository holds still fails the install.
RUN dnf -y install --setopt=install_weak_deps=False fedora-repos-archive \
    && dnf -y install --setopt=install_weak_deps=False \
      clang-23.1.6-1.fc45 lld-23.1.6-1.fc45 llvm-23.1.6-1.fc45 llvm-devel-23.1.6-1.fc45 \
      make-4.4.1-13.fc45 python3 tar gzip glibc-langpack-en \
    && dnf clean all

# make sorts the SDK's source lists by the locale's collation, and the order of libc.a's members follows.
ENV LC_ALL=en_US.UTF-8

# SDK v0.50-6-gdfcd88c. This commit is untagged. Build its objects with the menu compiler.
ARG PS5_SDK_COMMIT=dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0
ARG PS5_SDK_SOURCE_SHA256=f7c0c8f221c4634355576b4e12d83bda072df0f0614e77147828bc43c6cb1955
# SHA-256 over the sorted `sha256sum` lines of every regular file the install puts under bin, ldscripts
# and target: the built SDK must be the one the pins describe, byte for byte.
ARG PS5_SDK_INSTALL_SHA256=9f0a316f800bdc8270594eafa51a6cd50e09b3c7ae68c15372542b2c2345bae0
RUN curl -fsSL -o /tmp/sdk.tar.gz "https://github.com/ps5-payload-dev/sdk/archive/${PS5_SDK_COMMIT}.tar.gz" \
    && echo "${PS5_SDK_SOURCE_SHA256}  /tmp/sdk.tar.gz" | sha256sum -c - \
    && mkdir /tmp/sdk && tar -xzf /tmp/sdk.tar.gz -C /tmp/sdk --strip-components=1 \
    && make -C /tmp/sdk DESTDIR="${PS5_SDK_PATH}" install \
    && rm -rf /tmp/sdk /tmp/sdk.tar.gz \
    && cd "${PS5_SDK_PATH}" \
    && find bin ldscripts target -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum > /tmp/sdk.sums \
    && echo "${PS5_SDK_INSTALL_SHA256}  /tmp/sdk.sums" | sha256sum -c - \
    && rm /tmp/sdk.sums

# --- Stage 2: the tools of the menu build ---------------------------------------------------------------
FROM ${MENU_BASE} AS toolchain
ARG PS5_SDK_PATH

RUN dnf -y install --setopt=install_weak_deps=False fedora-repos-archive \
    && dnf -y install --setopt=install_weak_deps=False \
      clang-23.1.6-1.fc45 lld-23.1.6-1.fc45 llvm-23.1.6-1.fc45 llvm-devel-23.1.6-1.fc45 \
      make-4.4.1-13.fc45 python3-3.15.2-1.fc45 git-core-2.56.1-1.fc45 \
    && dnf clean all

COPY --from=sdk ${PS5_SDK_PATH} ${PS5_SDK_PATH}

# A checkout mounted or copied here belongs to another user.
RUN git config --system --add safe.directory /workspace
WORKDIR /workspace

# --- Stage 3: the menu, without a network ----------------------------------------------------------------
FROM toolchain AS menu
COPY . .
RUN --network=none make menu OUT=/out

FROM scratch
COPY --from=menu /out/gtavi-menu.elf /
