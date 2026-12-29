#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the thread placement code from the carried ntdll patch and run it on made-up computers."""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PATCH = (ROOT / "proton/wine-ntdll-vkd3d-sibling-affinity.patch").read_text(encoding="utf-8")
TEST = ROOT / "proton/vkd3d-sibling-affinity-test.c"
CC = shutil.which("clang") or shutil.which("cc")
WARNINGS = ["-Wall", "-Wextra", "-Werror"]


def added_code(patch):
    added = "\n".join(line[1:] for line in patch.splitlines() if line.startswith("+") and line[:3] != "+++")
    return re.search(r"^#ifdef __linux__\n.*?^#endif /\* __linux__ \*/\n", added, re.DOTALL | re.MULTILINE)[0]


@unittest.skipUnless(CC, "no C compiler")
class SiblingAffinity(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.tmp = Path(directory.name)

    def run_test(self, code, *flags):
        work = Path(tempfile.mkdtemp(dir=self.tmp))
        (work / "sibling-affinity.inc").write_text(code, encoding="utf-8")
        (work / "sysfs").mkdir()
        subprocess.run([CC, "-std=gnu11", "-g", "-pthread", *WARNINGS, *flags, f"-I{work}", str(TEST),
                        "-o", str(work / "test")], check=True)
        return subprocess.run([work / "test", work / "sysfs"], text=True, capture_output=True, timeout=120)

    def check(self, *flags):
        result = self.run_test(added_code(PATCH), *flags)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_placement(self):
        self.check("-O2")

    def test_placement_with_sanitizers(self):
        self.check("-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")

    def test_cases_notice_missing_guards(self):
        code = added_code(PATCH)
        for old, new in (
            ("if (!CPU_EQUAL( &current, &allowed )) return;", ""),
            ("info->max_freq[cpu] == info->max_freq[other] &&", ""),
            ("info->package[cpu] == info->package[other]", "1"),
            ("info->capacity[cpu] == info->capacity[other]", "1"),
            ("info->cluster[other] != info->cluster[cpu]", "0"),
        ):
            with self.subTest(old=old):
                self.assertIn(old, code)
                result = self.run_test(code.replace(old, new), "-O1")
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn("FAIL", result.stdout)

    def test_hook_follows_the_native_name(self):
        self.assertIn("         close( fd );\n     }\n"
                      "+    set_queue_thread_affinity( unix_tid, nameA, len );\n #elif defined(__APPLE__)\n", PATCH)


if __name__ == "__main__":
    unittest.main()
