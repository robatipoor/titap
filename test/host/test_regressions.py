"""Host regressions: python3 -m unittest discover -s test/host -v"""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


class FakeEnv:
    def __init__(self, project, name="test"):
        self.project = project
        self.name = name

    def subst(self, value):
        return str(self.project) if value == "$PROJECT_DIR" else self.name

    def Exit(self, code):
        raise SystemExit(code)


class Regressions(unittest.TestCase):
    def test_rtc_driver(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = str(Path(directory) / "rtc")
            subprocess.run([
                "g++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I" + str(ROOT / "test/host/stubs"),
                "-I" + str(ROOT / "lib/ds3231"),
                "-I" + str(ROOT / "lib/date_time"),
                str(ROOT / "test/host/rtc_regressions.cpp"),
                str(ROOT / "lib/ds3231/ds3231.cpp"),
                str(ROOT / "lib/date_time/date_time.cpp"), "-o", binary,
            ], check=True)
            subprocess.run([binary], check=True)

    def test_missing_secret_aborts_even_with_previous_build(self):
        with tempfile.TemporaryDirectory() as directory:
            project = Path(directory)
            env = FakeEnv(project)
            hook = runpy.run_path(
                str(ROOT / "scripts/generate_secret_header.py"),
                init_globals={"Import": lambda _: None, "env": env},
            )
            header = project / "lib/secret/secret.h"
            self.assertTrue(header.exists())
            env.name = "firmware"
            # A previously compiled image may exist; the pre-hook must stop
            # SCons itself, rather than rely on a missing include to stop it.
            with patch.dict(os.environ, {}, clear=True):
                with self.assertRaises(SystemExit) as error:
                    hook["generate_hook"](env)
                self.assertEqual(error.exception.code, 1)
            self.assertFalse(header.exists())

    def test_missing_secret_aborts_when_stale_header_cannot_be_removed(self):
        with tempfile.TemporaryDirectory() as directory:
            env = FakeEnv(Path(directory))
            hook = runpy.run_path(
                str(ROOT / "scripts/generate_secret_header.py"),
                init_globals={"Import": lambda _: None, "env": env},
            )
            env.name = "firmware"
            with patch.dict(os.environ, {}, clear=True):
                with patch.object(Path, "unlink", side_effect=PermissionError):
                    with self.assertRaises(SystemExit):
                        hook["generate_hook"](env)


if __name__ == "__main__":
    unittest.main()
