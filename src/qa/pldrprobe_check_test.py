# Exercise the actual map-check recipe without building any images.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import subprocess
import tempfile


def selftest():
    root = pathlib.Path(__file__).resolve().parents[1]
    text = (root / "mk/v95.mk").read_text()
    recipe = text[text.index("pldrprobe-check: $(VMM_IMAGES)"):].split("\n\n", 1)[0]
    build = root / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        tmp = pathlib.Path(tmp)
        probe = tmp / "build/pldrprobe"
        probe.mkdir(parents=True)
        (probe / "WINWDM.386").touch()
        (probe / "WINWDM.map").write_text("_WkPeldrProbe\n")
        (tmp / "release.386").touch()
        (tmp / "Makefile").write_text("VMM_IMAGES = release.386\n" + recipe + "\n")
        release = tmp / "release.map"
        for case in ("clean", "contaminated", "missing", "unreadable"):
            if case == "clean":
                release.write_text("_OtherSymbol\n")
            elif case == "contaminated":
                release.write_text("_WkPeldrProbe\n")
            elif case == "missing":
                release.unlink()
            else:
                # A directory gives a deterministic read error even as root.
                release.mkdir()
            result = subprocess.run(["make", "--no-print-directory", "pldrprobe-check"], cwd=tmp,
                                    text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
            assert (result.returncode == 0) == (case == "clean"), (case, result.stdout)
            if case != "clean":
                assert "release.map" in result.stdout, result.stdout
            if case in ("missing", "unreadable"):
                assert "could not be checked" in result.stdout, result.stdout
            print("pldrprobe_check_test: " + case + " passed")


if __name__ == "__main__":
    selftest()
