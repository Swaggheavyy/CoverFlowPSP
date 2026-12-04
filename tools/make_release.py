#!/usr/bin/env python3
r"""
Builds the public download of Cover Flow PSP:

  release/Cover Flow PSP v1.0/
      Cover Flow PSP Setup.exe        the PC app (Python, Pillow, numpy and the app inside)
      PSP/GAME/CoverFlowPSP/          the app, for copying by hand (no covers: made on the PSP)
      Read Me.txt
      Credits and licences.txt, Licences/
      Setup for Mac and Linux/        the same Setup as Python scripts
  release/Cover-Flow-PSP-v1.0.zip

Nothing personal goes in: no games.idx, no cover pack, no settings.
Usage: python tools/make_release.py            (build the EBOOT first: ./build.sh)
       python tools/make_release.py --no-exe   (skip PyInstaller)
"""
import argparse, os, shutil, subprocess, sys, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
VERSION = "1.0"
REL = ROOT / "release"
PAYLOAD = REL / "payload" / "CoverFlowPSP"
NAME = f"Cover Flow PSP v{VERSION}"
OUT = REL / NAME
TEXTS = ROOT / "release_files"

MUSIC_NOTE = ("Every .mp3 in this folder plays in Cover Flow PSP (Settings > Music).\n"
              "The five built-in stations are here too; add your own songs next to them.\n")
BG_NOTE = ("Put your own .png or .jpg pictures in this folder.\n"
           "They appear in Settings > Background after the names of the built-in ones.\n"
           "Any size works; 480 x 272 looks sharpest.\n")


def copy_tree_files(src, dst, pattern="*"):
    dst.mkdir(parents=True, exist_ok=True)
    for f in sorted(src.glob(pattern)):
        if f.is_file():
            shutil.copyfile(f, dst / f.name)


def stage_app(app):
    """the app itself into an app folder (…/PSP/GAME/CoverFlowPSP): EBOOT, interface, sounds,
    music, plain default covers. Adds and replaces only: covers, settings and your own music
    and pictures already there are left alone."""
    app = Path(app)
    app.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROOT / "EBOOT.PBP", app / "EBOOT.PBP")
    d = ROOT / "data"
    copy_tree_files(d / "ui", app / "data" / "ui")
    copy_tree_files(d / "sounds", app / "data" / "sounds")
    copy_tree_files(d / "music", app / "data" / "music", "*.mp3")
    (app / "data" / "music" / "Your songs go here.txt").write_text(MUSIC_NOTE, "utf-8")
    (app / "data" / "backgrounds").mkdir(parents=True, exist_ok=True)
    (app / "data" / "backgrounds" / "Your pictures go here.txt").write_text(BG_NOTE, "utf-8")
    copy_tree_files(d / "covers" / "default", app / "data" / "covers" / "default")
    shutil.copyfile(d / "support.txt", app / "data" / "support.txt")


def stage_payload():
    if PAYLOAD.exists():
        shutil.rmtree(PAYLOAD)
    stage_app(PAYLOAD)
    size = sum(f.stat().st_size for f in PAYLOAD.rglob("*") if f.is_file())
    print(f"payload: {PAYLOAD} ({size / 1e6:.1f} MB)")


def gather_licences(dst):
    """the licence texts of everything inside the app and the Setup"""
    dst.mkdir(parents=True, exist_ok=True)
    wsl = {"PSPSDK.txt": "pspsdk/LICENSE", "libpng.txt": "libpng/LICENSE", "libjpeg (IJG).txt": "jpeg/README.ijg",
           "zlib.txt": "zlib/README", "newlib.txt": "newlib/COPYING.NEWLIB"}
    for name, rel in wsl.items():
        r = subprocess.run(["wsl.exe", "-d", "Ubuntu", "--", "bash", "-c", f"cat ~/pspdev/psp/share/licenses/{rel}"],
                           capture_output=True, env=dict(os.environ, MSYS_NO_PATHCONV="1"))
        if r.returncode == 0 and r.stdout:
            (dst / name).write_bytes(r.stdout)
        else:
            print("! missing licence", rel)
    import importlib.metadata as md
    for pkg, want, name in (("numpy", "licenses/LICENSE.txt", "numpy.txt"), ("pillow", "LICENSE", "Pillow.txt"),
                            ("pyinstaller", "COPYING.txt", "PyInstaller.txt")):
        dist = md.distribution(pkg)
        for f in dist.files or []:
            if str(f).replace("\\", "/").endswith(want):
                shutil.copyfile(dist.locate_file(f), dst / name)
                break
        else:
            print("! missing licence", pkg)
    py = Path(sys.base_prefix) / "LICENSE.txt"
    if py.exists():
        shutil.copyfile(py, dst / "Python.txt")


def build_exe():
    work = REL / "build"
    sep = os.pathsep
    cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
           "--name", "Cover Flow PSP Setup",
           "--icon", str(HERE / "setup_art" / "setup.ico"),
           "--add-data", f"{PAYLOAD}{sep}payload/CoverFlowPSP",
           "--add-data", f"{HERE / 'setup_db.json.gz'}{sep}.",
           "--add-data", f"{HERE / 'fonts'}{sep}fonts",
           "--add-data", f"{HERE / 'setup_art'}{sep}setup_art",
           "--add-data", f"{TEXTS / 'Read Me.txt'}{sep}.",
           "--paths", str(HERE),
           "--distpath", str(work / "dist"), "--workpath", str(work / "work"), "--specpath", str(work),
           "--exclude-module", "matplotlib", "--exclude-module", "scipy", "--exclude-module", "pandas",
           "--exclude-module", "IPython", "--exclude-module", "pytest",
           str(HERE / "setup_gui.py")]
    subprocess.run(cmd, check=True)
    exe = work / "dist" / "Cover Flow PSP Setup.exe"
    print(f"exe: {exe} ({exe.stat().st_size / 1e6:.1f} MB)")
    return exe


def assemble(exe):
    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True)
    if exe:
        shutil.copyfile(exe, OUT / exe.name)
    shutil.copytree(PAYLOAD, OUT / "PSP" / "GAME" / "CoverFlowPSP")
    for t in ("Read Me.txt", "Credits and licences.txt"):
        shutil.copyfile(TEXTS / t, OUT / t)
    gather_licences(OUT / "Licences")
    mac = OUT / "Setup for Mac and Linux"
    mac.mkdir()
    for f in ("setup_gui.py", "build_covers.py", "setup_db.json.gz"):
        shutil.copyfile(HERE / f, mac / f)
    shutil.copytree(HERE / "fonts", mac / "fonts")
    shutil.copytree(HERE / "setup_art", mac / "setup_art")
    shutil.copyfile(TEXTS / "How to run (Mac and Linux).txt", mac / "How to run.txt")
    z = REL / f"Cover-Flow-PSP-v{VERSION}.zip"
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for f in sorted(OUT.rglob("*")):
            if f.is_file():
                zf.write(f, f.relative_to(REL))
    print(f"release: {OUT}\nzip: {z} ({z.stat().st_size / 1e6:.1f} MB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-exe", action="store_true")
    a = ap.parse_args()
    stage_payload()
    exe = None if a.no_exe else build_exe()
    assemble(exe)


if __name__ == "__main__":
    main()
