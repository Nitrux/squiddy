#!/usr/bin/env bash

# SPDX-License-Identifier: BSD-3-Clause
# Copyright 2026 Nitrux

set -euo pipefail

if (( EUID == 0 )); then
    SUDO=()
else
    SUDO=(sudo)
fi

"${SUDO[@]}" apt-get update -q
"${SUDO[@]}" apt-get install -y --no-install-recommends \
    appstream \
    automake \
    autotools-dev \
    build-essential \
    ca-certificates \
    clang \
    cmake \
    curl \
    devscripts \
    dpkg-dev \
    equivs \
    extra-cmake-modules \
    gettext \
    gnupg \
    gnupg2 \
    libkf6bluezqt-dev \
    libkf6calendarcore-dev \
    libkf6colorscheme-dev \
    libkf6config-dev \
    libkf6coreaddons-dev \
    libkf6i18n-dev \
    libkf6notifications-dev \
    libkf6windowsystem-dev \
    libpolkit-gobject-1-dev \
    libpwquality-dev \
    libxcb-icccm4-dev \
    libxcb-shape0-dev \
    libxkbcommon-dev \
    lintian \
    pkg-config \
    qt6-base-dev \
    qt6-base-dev-tools \
    qt6-declarative-dev \
    qt6-declarative-dev-tools \
    qt6-multimedia-dev \
    qt6-svg-dev \
    qt6-wayland-dev

KEYRING_DIR=/etc/apt/keyrings
KEYRING_PATH="$KEYRING_DIR/nitrux-mauikit.gpg"
SOURCE_PATH=/etc/apt/sources.list.d/nitrux-mauikit.sources

"${SUDO[@]}" install -d -m 0755 "$KEYRING_DIR"
curl -fsSL https://packagecloud.io/nitrux/mauikit/gpgkey \
    | "${SUDO[@]}" gpg --dearmor --yes -o "$KEYRING_PATH"
"${SUDO[@]}" chmod 0644 "$KEYRING_PATH"
"${SUDO[@]}" tee "$SOURCE_PATH" >/dev/null <<'SOURCE'
Types: deb
Description: Nitrux MauiKit repository
URIs: https://packagecloud.io/nitrux/mauikit/debian/
Suites: duke
Components: main
Signed-By: /etc/apt/keyrings/nitrux-mauikit.gpg
Enabled: yes
SOURCE

"${SUDO[@]}" apt-get update -q
"${SUDO[@]}" apt-get install -y --no-install-recommends mauikit
