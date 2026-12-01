# Squiddy | [![License](https://img.shields.io/badge/License-BSD_3--Clause-blue.svg)](https://opensource.org/licenses/BSD-3-Clause)

A modern, simple, focused installer designed specifically for **[Nitrux](https://nxos.org/)**.

## Introduction

Squiddy is a graphical installer for Nitrux built with **[MauiKit](https://mauikit.org/)**. It guides users through system setup and installation with a clean, native UI.

It is developed strictly as a single-purpose utility: an installer, not a universal framework, and built for a modern system architecture without any legacy baggage.

![Squiddy](https://nxos.org/wp-content/uploads/2026/12/screenshot-20261201-015604.png)
> Squiddy, an installer for Nitrux.

> [!WARNING]
> Squiddy is intended to work exclusively in Nitrux OS, and using this installer in other distributions is not supported. Please do not open issues regarding this use case; they will be closed.

## Features

  - Designed specifically for the Nitrux architecture using pure C++ direct calls to specialized tooling and MauiKit; no legacy QtWidgets, KPMCore, or any Python/C++ interop.
  - Guided setup for installation, including suspend options, encryption, and recommended partitioning schemes.
  - Check installation requirements before committing changes to the disk.
  - Support Nitrux images using DwarFS or SquashFS.
  - Use Polkit to authorize installation instead of plain `sudo`.
  - No support for Legacy items; neither BIOS firmware nor MBR disks are supported.
  - Optimized for OpenRC; no systemd support.
  - Build-time optimizations for x86-64-v3 and support for ARM64 builds.
  - Automatic optimized kernel selection depending on the CPU vendor.
  - Support for RAID arrays and LVM volumes as installation targets.
  - Install to existing writable linear or striped LVM logical volumes, with an existing FAT EFI System Partition on a GPT disk. Selected logical volumes are formatted; other volumes, volume groups, and the EFI filesystem are preserved. Thin volumes, snapshots, LVM layout editing, and encrypted physical volumes are not supported.
  - Fully integrated support for Secure Boot with Nitrux.

## Requirements

- Nitrux 7.1.0 or newer.

### Runtime Requirements

```
dbus
dosfstools
dwarfs-tools
efibootmgr
f2fs-tools
libpwquality1
locales
lvm2
mauikit (>= 4.0.0)
polkitd
qml6-module-qtquick
qml6-module-qtquick-controls
qml6-module-qtquick-layouts
qml6-module-qtquick-window
squashfs-tools
tzdata
udev
util-linux
xfsprogs
xkb-data
```

# Usage

Launch Squiddy from the applications menu.

# Licensing

The license for this repository and its contents is **BSD-3-Clause**.

# Issues

If you find a problem with Squiddy, please create an issue using the **🐞 Bug report** template.

## Submitting a bug report

Before submitting a bug, check the [existing bug reports](https://github.com/Nitrux/squiddy/issues) to see whether it has already been reported.

©2026 Nitrux Latinoamericana S.C.
