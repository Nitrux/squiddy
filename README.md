# Squiddy | [![License](https://img.shields.io/badge/License-BSD_3--Clause-blue.svg)](https://opensource.org/licenses/BSD-3-Clause)

A modern, simple, focused installer designed specifically for **[Nitrux](https://nxos.org/)**.

## Introduction

Squiddy is a graphical installer for Nitrux built with **[MauiKit](https://mauikit.org/)**. It guides users through system setup and installation with a clean, native UI and no legacy baggage.

![Squiddy](https://nxos.org/wp-content/uploads/2026/12/screenshot-20261201-015604.png)
> Squiddy, an installer for Nitrux.

> [!WARNING]
> Squiddy is intended to work exclusively in Nitrux OS, and using this installer in other distributions is not supported. Please do not open issues regarding this use case; they will be closed.

## Features

### Installation

- Guided and manual installation, with suspend options and LUKS2 encryption for supported Nitrux partitions.
- Check installation requirements before changing the disk.
- Install Nitrux images in DwarFS or SquashFS format.
- UEFI and GPT only; BIOS and MBR are unsupported.

### Storage

- Install to partitions, RAID arrays, or LVM logical volumes.
- Guided LVM setup erases the selected disk and creates an EFI partition, a volume group, and logical volumes for Nitrux. The LVM physical volume can be encrypted with LUKS2.
- Use existing writable linear or striped LVM logical volumes on a GPT disk with a FAT EFI System Partition. Squiddy formats selected logical volumes and preserves the others, their volume groups, and the EFI filesystem.
- Existing LVM support accepts LUKS2 physical volumes that have already been unlocked. The installed system prompts for their passphrases at boot. Thin volumes, snapshots, and changes to existing LVM layouts are unsupported.
- Manual partitioning can create, format, delete, and keep partitions. Kept supported Linux filesystems and swap can be moved without formatting. XFS and F2FS can be grown but not shrunk; FAT and NTFS cannot be moved while keeping their contents.

### Platform

- Built with MauiKit and C++, using PolicyKit for installation authorization.
- Designed for OpenRC.
- x86-64-v3 optimizations on supported CPUs and ARM64 support.
- Selects an optimized kernel based on the CPU vendor.
- Integrates with Nitrux Secure Boot.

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
