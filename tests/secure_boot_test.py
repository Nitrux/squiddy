#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

"""Exercise the installed GRUB generator with a substitute for 10_linux.

Run with: python3 tests/secure_boot_test.py
No installation, firmware access, or root privileges are required.
"""

import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

SOURCE = (Path(__file__).resolve().parents[1] / "src/privileged/InstallationExecutor.cpp").read_text()
GENERATOR = SOURCE.split('R"GRUB(', 1)[1].split(')GRUB"', 1)[0]


class SecurityBootTest(unittest.TestCase):
    def generate(self, linux="", default="", failure=False):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            script = directory / "11_nitrux_security_test"
            script.write_text(GENERATOR)
            script.chmod(0o755)
            linux_script = directory / "10_linux"
            linux_script.write_text('''#!/bin/sh
set -e
[ "${GENERATOR_FAIL:-0}" = 0 ] || exit 7
[ "$GRUB_DISABLE_RECOVERY" = true ]
[ "$GRUB_DISABLE_SUBMENU" = true ]
printf "menuentry '%s' --id 'gnulinux-7.3.5-advanced-uuid' {\\n" "$GRUB_DISTRIBUTOR"
printf ' linux /boot/vmlinuz-7.3.5 root=/dev/mapper/gnulinux-root ro %s %s\\n' "$GRUB_CMDLINE_LINUX" "$GRUB_CMDLINE_LINUX_DEFAULT"
printf ' initrd /boot/initrd.img-7.3.5\\n}\\n'
''')
            linux_script.chmod(0o755)
            environment = os.environ.copy()
            environment.update(GRUB_CMDLINE_LINUX=linux, GRUB_CMDLINE_LINUX_DEFAULT=default,
                               GRUB_DEFAULT="saved", GENERATOR_FAIL="1" if failure else "0")
            return subprocess.run([str(script)], env=environment, capture_output=True, text=True)

    def test_shell_syntax(self):
        result = subprocess.run(["sh", "-n"], input=GENERATOR, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_test_entry_preserves_storage_and_apparmor(self):
        result = self.generate("cryptdevice=UUID=disk:root rootflags=subvol=@",
                               "quiet apparmor=1 lsm=capability,yama,bpf,apparmor,landlock")
        self.assertEqual(result.returncode, 0, result.stderr)
        output = result.stdout
        self.assertIn("Nitrux (EACv2)", output)
        self.assertIn("'nitrux-security-test-7.3.5-advanced-uuid'", output)
        for argument in ("root=/dev/mapper/gnulinux-root", "cryptdevice=UUID=disk:root",
                         "rootflags=subvol=@", "quiet", "apparmor=1", "lockdown=integrity",
                         "module.sig_enforce=1", "iommu.passthrough=0", "intel_iommu=on",
                         "sysctl.kernel.kexec_load_disabled=1"):
            self.assertIn(argument, output)
        self.assertIn("lsm=capability,yama,bpf,apparmor,landlock,lockdown,integrity", output)
        self.assertIn("initrd /boot/initrd.img-7.3.5", output)
        self.assertNotIn("set default", output)

    def test_conflicting_security_arguments_are_replaced(self):
        result = self.generate("lockdown=none lsm=yama module.sig_enforce=0",
                               "lsm=apparmor,bpf iommu.passthrough=1 intel_iommu=off sysctl.kernel.kexec_load_disabled=0")
        self.assertEqual(result.returncode, 0, result.stderr)
        for argument in ("lockdown=none", "module.sig_enforce=0", "iommu.passthrough=1",
                         "intel_iommu=off", "sysctl.kernel.kexec_load_disabled=0"):
            self.assertNotIn(argument, result.stdout)
        self.assertEqual(result.stdout.count("lsm="), 1)
        self.assertIn("lsm=apparmor,bpf,lockdown,integrity", result.stdout)

    def test_security_lsms_are_not_duplicated(self):
        result = self.generate(default="lsm=landlock,lockdown,yama,integrity,apparmor,bpf")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("lsm=landlock,lockdown,yama,integrity,apparmor,bpf ", result.stdout)

    def test_kernel_generator_failure_is_propagated(self):
        result = self.generate(failure=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")

    def test_mok_fingerprint_pattern(self):
        # Exercise the exact production pattern against mokutil listing formats.
        literal = re.search(r'QStringLiteral\("(\(\?im\).*?)"\)', SOURCE).group(1)
        pattern = re.compile(json.loads('"' + literal + '"'))
        first = "01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67"
        second = "ab:" * 19 + "ab"
        listing = f"[key 1]\nSHA1 Fingerprint: {first}\nSubject: CN=Nitrux\n[key 2]\nSHA1 Fingerprint: {second}\n"
        self.assertEqual(pattern.findall(listing), [first, second])
        self.assertEqual(pattern.findall("No new keys\n"), [])
        self.assertEqual(pattern.findall(f"Subject: SHA1 Fingerprint: {first}\n"), [])


if __name__ == "__main__":
    unittest.main()
