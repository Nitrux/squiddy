#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

"""Rootless tests: only disposable regular files are passed to disk tools.

Run with: python3 tests/manual_partition_move_images_test.py
Requires sfdisk; the filesystem test also requires f2fs-tools and blkid.
"""

import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


SFDISK = shutil.which("sfdisk")
OPTIONS = ["--no-reread", "--no-tell-kernel", "--lock=yes", "--wipe", "never",
           "--wipe-partitions", "never", "--force"]


@unittest.skipUnless(SFDISK, "sfdisk is unavailable")
class PartitionMoveImagesTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="squiddy-move-images-")
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)

    def run_tool(self, arguments, text=""):
        result = subprocess.run(arguments, input=text, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def table(self, image):
        return json.loads(self.run_tool([SFDISK, "--json", str(image)]))["partitiontable"]

    def move(self, image, start, count):
        self.run_tool([SFDISK] + OPTIONS + ["--backup", "--backup-file", str(self.directory / "table"),
                      "--move-data=" + str(self.directory / "move"), "--move-use-fsync",
                      "--partno", "2", str(image)], f"start={start},size={count}\n")
        self.assertTrue(list(self.directory.glob("move*.move")))
        self.assertTrue(list(self.directory.glob("table*.bak")))

    def rewrite(self, image, table, count, remove_first=False):
        text = f"label:gpt\nlabel-id:{table['id']}\nunit:sectors\n\n"
        for index, partition in enumerate(table["partitions"]):
            if index == 0 and remove_first:
                continue
            size = count if index == 1 else partition["size"]
            text += (f"{partition['node']} : start={partition['start']},size={size},"
                     f"type={partition['type']},uuid={partition['uuid']}\n")
        self.run_tool([SFDISK] + OPTIONS + [str(image)], text)

    def test_overlapping_moves_shrink_and_growth(self):
        cases = [(12288, 8192, False), (20480, 8192, False),
                 (8192, 16384, True), (12288, 4096, False)]
        for start, final_count, remove_first in cases:
            with self.subTest(start=start, count=final_count):
                image = self.directory / f"disk-{start}-{final_count}.img"
                with image.open("wb") as stream:
                    stream.truncate(64 * 1024 * 1024)
                self.run_tool([SFDISK] + OPTIONS + [str(image)],
                              "label:gpt\nunit:sectors\n\nstart=2048,size=8192\n"
                              "start=16384,size=8192\nstart=49152,size=8192\n")
                table = self.table(image)
                data = hashlib.shake_256(b"kept data").digest(8192 * 512)
                neighbour = hashlib.shake_256(b"neighbour").digest(8192 * 512)
                with image.open("r+b") as stream:
                    stream.seek(16384 * 512)
                    stream.write(data)
                    stream.seek(49152 * 512)
                    stream.write(neighbour)
                count = min(final_count, 8192)
                self.rewrite(image, table, count, remove_first)
                self.move(image, start, count)
                moved = next(row for row in self.table(image)["partitions"]
                             if row["node"] == table["partitions"][1]["node"])
                self.assertEqual((moved["start"], moved["size"], moved["uuid"]),
                                 (start, count, table["partitions"][1]["uuid"]))
                if final_count > count:
                    self.run_tool([SFDISK] + OPTIONS + ["--partno", "2", str(image)],
                                  f"start={start},size={final_count}\n")
                with image.open("rb") as stream:
                    stream.seek(start * 512)
                    self.assertEqual(stream.read(count * 512), data[:count * 512])
                    stream.seek(49152 * 512)
                    self.assertEqual(stream.read(len(neighbour)), neighbour)

    @unittest.skipUnless(all(shutil.which(name) for name in
                         ("mkfs.f2fs", "fsck.f2fs", "resize.f2fs", "sload.f2fs", "blkid")),
                         "F2FS tools or blkid are unavailable")
    def test_f2fs_move_and_grow_preserves_files_label_and_uuid(self):
        for compressed in (False, True):
            with self.subTest(compression=compressed):
                self.exercise_f2fs_move_and_grow(compressed)

    def exercise_f2fs_move_and_grow(self, compressed):
        directory = self.directory / ("compressed" if compressed else "plain")
        directory.mkdir()
        filesystem = directory / "home.img"
        image = directory / "disk.img"
        grown = directory / "grown.img"
        with filesystem.open("wb") as stream:
            stream.truncate(128 * 1024 * 1024)
        features = ["-O", "extra_attr,compression"] if compressed else []
        self.run_tool([shutil.which("mkfs.f2fs"), "-f", "-l", "KEEPTEST"] + features + [str(filesystem)])
        files = directory / "files"
        files.mkdir()
        payload = b"kept-home-file-content-" + hashlib.sha256(b"content").hexdigest().encode()
        (files / "kept-file.txt").write_bytes(payload)
        self.run_tool([shutil.which("sload.f2fs"), "-f", str(files), str(filesystem)])
        def identity(path):
            output = self.run_tool([shutil.which("blkid"), "--probe", "--output", "export", str(path)])
            return {key: value for key, value in (line.split("=", 1) for line in output.splitlines())
                    if key in ("LABEL", "UUID", "TYPE")}
        before_identity = identity(filesystem)
        self.assertEqual(before_identity["LABEL"], "KEEPTEST")
        with image.open("wb") as stream:
            stream.truncate(512 * 1024 * 1024)
        self.run_tool([SFDISK] + OPTIONS + [str(image)],
                      "label:gpt\nunit:sectors\n\nstart=2048,size=262144\nstart=264192,size=262144\n")
        table = self.table(image)
        with filesystem.open("rb") as source, image.open("r+b") as target:
            target.seek(264192 * 512)
            shutil.copyfileobj(source, target)
        self.rewrite(image, table, 262144, remove_first=True)
        self.move(image, 133120, 262144)
        with filesystem.open("rb") as source, image.open("rb") as target:
            target.seek(133120 * 512)
            while chunk := source.read(1024 * 1024):
                self.assertEqual(target.read(len(chunk)), chunk)
        self.run_tool([SFDISK] + OPTIONS + ["--partno", "2", str(image)], "start=133120,size=393216\n")
        with image.open("rb") as source, grown.open("wb") as target:
            source.seek(133120 * 512)
            remaining = 192 * 1024 * 1024
            while remaining:
                chunk = source.read(min(remaining, 1024 * 1024))
                self.assertTrue(chunk)
                target.write(chunk)
                remaining -= len(chunk)
        self.run_tool([shutil.which("fsck.f2fs"), "-f", str(grown)])
        self.run_tool([shutil.which("resize.f2fs"), str(grown)])
        tree = self.run_tool([shutil.which("fsck.f2fs"), "-f", "-t", str(grown)])
        self.assertIn("kept-file.txt", tree)
        self.assertEqual(identity(grown), before_identity)
        with grown.open("rb") as stream:
            self.assertTrue(any(payload in chunk for chunk in iter(lambda: stream.read(1024 * 1024), b"")))


if __name__ == "__main__":
    unittest.main()
