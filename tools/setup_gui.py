#!/usr/bin/env python3
"""
Cover Flow PSP Setup - the PC app that puts Cover Flow PSP on a PSP and gets the box art.

It works on the memory card, whichever way the PC sees it:
  - the PSP plugged in with its USB cable (Settings > USB Connection on the PSP), or
  - the memory card itself in the PC's card reader.

Then:
  1. finds your games, the same way Cover Flow PSP does on the PSP (ISO, PSP/GAME, ROMS...)
  2. installs (or updates) Cover Flow PSP in PSP/GAME/CoverFlowPSP, keeping your settings
  3. online: downloads the real box art for every game it can match, in all four tabs
  4. every other game (or every game, offline) gets a cover made from its own XMB
     pictures; those PSP games show as UMD discs
  5. tells you, in plain words, what it did and anything it couldn't do

Run it as "Cover Flow PSP Setup.exe", or with Python 3 (pip install pillow numpy):
  python setup_gui.py
"""
import ctypes, errno, os, queue, shutil, string, sys, threading, time, traceback, webbrowser
from pathlib import Path

import tkinter as tk
from tkinter import filedialog, messagebox, ttk

import build_covers as bc

VERSION = "1.0"
SUPPORT_URL = "https://ko-fi.com/swaggheavyy"
APP_FOLDER = "CoverFlowPSP"

HERE = Path(__file__).resolve().parent
FROZEN = getattr(sys, "frozen", False)
EXE_DIR = Path(sys.executable).resolve().parent if FROZEN else HERE


def cache_dir():
    base = os.environ.get("LOCALAPPDATA") or os.path.join(Path.home(), ".cache")
    d = Path(base) / "Cover Flow PSP"
    d.mkdir(parents=True, exist_ok=True)
    return d


def find_payload():
    """the app to install: bundled in the .exe, or the PSP folder beside this script"""
    for c in (bc.RES / "payload" / APP_FOLDER,
              EXE_DIR / "PSP" / "GAME" / APP_FOLDER,
              HERE.parent / "PSP" / "GAME" / APP_FOLDER,
              HERE.parent / "release" / "payload" / APP_FOLDER):
        if (c / "EBOOT.PBP").exists():
            return c
    return None


def find_snapshot():
    for c in (bc.RES / "setup_db.json.gz", HERE / "setup_db.json.gz"):
        if c.exists():
            return c
    return None


def find_readme():
    for c in (EXE_DIR / "Read Me.txt", HERE.parent / "Read Me.txt", bc.RES / "Read Me.txt"):
        if c.exists():
            return c
    return None


# --------------------------------------------------------------------------
# finding the PSP
# --------------------------------------------------------------------------

class Drive:
    def __init__(self, root, label, total, free, removable, has_psp):
        self.root, self.label, self.total, self.free = root, label, total, free
        self.removable, self.has_psp = removable, has_psp

    def describe(self):
        name = self.label or ("Removable drive" if self.removable else "Drive")
        size = f"{gb(self.free)} free of {gb(self.total)}" if self.total else ""
        extra = "" if self.has_psp else "   (no PSP folder)"
        return f"{self.root}   {name}   {size}{extra}"


def gb(n):
    return f"{n / 1e9:.1f} GB" if n >= 1e9 else f"{n / 1e6:.0f} MB"


def list_drives():
    """memory cards and PSPs the PC can see: anything with a PSP folder, plus removable drives"""
    out = []
    if os.name == "nt":
        k = ctypes.windll.kernel32
        k.SetErrorMode(1)                      # no "please insert a disk" pop-ups for empty slots
        mask = k.GetLogicalDrives()
        for i, letter in enumerate(string.ascii_uppercase):
            if not (mask >> i) & 1:
                continue
            root = f"{letter}:\\"
            kind = k.GetDriveTypeW(root)       # 2 removable, 3 fixed
            if kind not in (2, 3):
                continue
            label = ctypes.create_unicode_buffer(261)
            fsname = ctypes.create_unicode_buffer(261)
            if not k.GetVolumeInformationW(root, label, 261, None, None, None, fsname, 261):
                continue                       # a card reader slot with no card in it
            total, free = ctypes.c_ulonglong(0), ctypes.c_ulonglong(0)
            k.GetDiskFreeSpaceExW(root, None, ctypes.byref(total), ctypes.byref(free))
            has_psp = os.path.isdir(root + "PSP")
            if has_psp or kind == 2:
                out.append(Drive(root, label.value, total.value, free.value, kind == 2, has_psp))
    else:
        user = os.environ.get("USER", "")
        for base in ("/Volumes", f"/media/{user}", f"/run/media/{user}", "/media", "/mnt"):
            try:
                for d in sorted(Path(base).iterdir()):
                    if d.is_dir() and (d / "PSP").is_dir():
                        u = shutil.disk_usage(d)
                        out.append(Drive(str(d), d.name, u.total, u.free, True, True))
            except OSError:
                pass
    out.sort(key=lambda d: (not d.has_psp, not d.removable, d.root))
    return out


# --------------------------------------------------------------------------
# the work (in a thread; talks to the window through a queue)
# --------------------------------------------------------------------------

class Cancelled(Exception):
    pass


TAB_OF = {"psp": "PSP", "hb": "PSP", "ps1": "PS1", "gba": "Game Boy", "gb": "Game Boy", "gbc": "Game Boy",
          "nes": "NES"}
TABS = ("PSP", "PS1", "Game Boy", "NES")


def same_file(src, dst):
    try:
        ss, ds = src.stat(), dst.stat()
    except OSError:
        return False
    if ss.st_size != ds.st_size:
        return False
    if ss.st_size > 4 << 20:
        return True                            # big files (music): same size is the same file
    return src.read_bytes() == dst.read_bytes()


# your own files in the app folder: never overwritten
KEEP = {"settings.ini", "data/looks.txt", "data/found.txt", "data/games.idx"}


class Job(threading.Thread):
    def __init__(self, root, want_boxart, events):
        super().__init__(daemon=True)
        self.root = Path(root)
        self.want_boxart = want_boxart
        self.ev = events
        self.cancel = False
        self.report = []
        self.app_dir = None

    # -- messages to the window
    def step(self, n, text):
        self.ev.put(("step", n, text))
        self.log(f"\n== {text}")

    def progress(self, phase, done, total, what=""):
        if self.cancel:
            raise Cancelled()
        self.ev.put(("progress", done, total, what))

    def note(self, level, text):
        """level: ok, info, warn, error"""
        self.ev.put(("note", level, text))
        self.log(("" if level == "info" else level.upper() + ": ") + text)

    def log(self, s):
        self.report.append(s)

    # -- the steps
    def run(self):
        try:
            self.work()
        except Cancelled:
            self.note("warn", "Stopped. Nothing is broken: run Setup again whenever you like to finish.")
            self.ev.put(("finished", False))
        except OSError as e:
            self.note("error", friendly_os_error(e, self.root))
            self.log(traceback.format_exc())
            self.ev.put(("finished", False))
        except Exception as e:
            self.note("error", f"Something went wrong: {e}. Please run Setup again; if it keeps happening, "
                               "send me the Setup report.")
            self.log(traceback.format_exc())
            self.ev.put(("finished", False))
        finally:
            self.save_report()

    def work(self):
        t0 = time.time()
        root = self.root
        self.log(f"Cover Flow PSP Setup {VERSION}  -  {time.strftime('%Y-%m-%d %H:%M')}")
        self.log(f"Memory card: {root}")

        # 1. the card
        self.step(1, "Checking your PSP")
        if not root.exists():
            self.note("error", f"I can't open {root} any more. Is the PSP still connected (USB Connection on)?")
            self.ev.put(("finished", False))
            return
        payload = find_payload()
        if not payload:
            self.note("error", "The Cover Flow PSP app files are missing from this download. Please download "
                               "Cover Flow PSP again and run Setup from the unzipped folder.")
            self.ev.put(("finished", False))
            return
        if not (root / "PSP").is_dir():
            (root / "PSP" / "GAME").mkdir(parents=True, exist_ok=True)
            self.note("info", f"{root} had no PSP folder, so I made one.")
        probe = root / "PSP" / ".cfp_write_test"
        try:
            probe.write_bytes(b"ok")
            probe.unlink()
        except OSError:
            self.note("error", f"I can't write to {root}. If it's a card in an adapter, check the adapter's lock "
                               "switch. If it's the PSP, make sure USB Connection is still on, then try again.")
            self.ev.put(("finished", False))
            return

        # 2. the games
        self.step(2, "Finding your games")
        games, info = bc.scan_device(root, self.log, self.progress)
        bc.mark_duplicates(games)
        self.log(f"{len(games)} games; emulators {info['emulators']}; skipped {info['skipped']}")
        for g in games:
            self.log(f"  [{g['plat']}{' psn' if g.get('psn') else ''}] {g.get('where', '')}/{g['file']}  "
                     f"id={g.get('serial', '')}")
        app_dir = Path(info["app_folders"][0]) if info.get("app_folders") else root / "PSP" / "GAME" / APP_FOLDER
        self.app_dir = app_dir

        # 3. room, then the app
        self.step(3, "Installing Cover Flow PSP")
        need = sum(f.stat().st_size for f in payload.rglob("*") if f.is_file())
        need += len(games) * 140_000 + (8 << 20)
        have = shutil.disk_usage(root).free
        if app_dir.exists():
            have += sum(f.stat().st_size for f in app_dir.rglob("*") if f.is_file() and f.suffix == ".cvr")
        if have < need:
            self.note("error", f"Your memory card is nearly full: Cover Flow PSP and your covers need about "
                               f"{gb(need - have)} more. Delete something you don't need (or use a bigger "
                               "card), then run Setup again.")
            self.ev.put(("finished", False))
            return
        updating = (app_dir / "EBOOT.PBP").exists()
        files = [f for f in payload.rglob("*") if f.is_file()]
        copied = 0
        for i, f in enumerate(files):
            rel = f.relative_to(payload)
            dst = app_dir / rel
            self.progress("install", i, len(files), str(rel))
            if rel.as_posix().lower() in KEEP and dst.exists():
                continue
            if same_file(f, dst):
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(f, dst)
            copied += 1
        self.log(f"installed into {app_dir}: {copied} files copied")
        self.note("ok", ("Updated Cover Flow PSP (your settings are kept)." if updating else
                         "Installed Cover Flow PSP.") + f"  ({app_dir.relative_to(root)})")

        if not games:
            self.note("warn", f"I couldn't find any games on {root}. Put PSP games (.iso or .cso) in "
                              f"{root / 'ISO'}, PS1 games, PSN games and homebrew in {root / 'PSP' / 'GAME'}, "
                              f"and Game Boy / NES ROMs in {root / 'ROMS'}. Then run Setup again for their covers.")
            bc.write_index([], app_dir / "data" / "games.idx")
            self.finish_notes([], info, online=None, t0=t0)
            self.ev.put(("finished", True))
            return

        # 4. box art
        self.step(4, "Getting box art")
        snap = find_snapshot()
        ref = None
        if snap:
            bc.use_snapshot(snap)
            ref = bc.RefData()
            bc.match_games(games, ref, self.progress)
        else:
            bc.titles_only(games)
            self.note("warn", "The game database is missing from this download, so I can't look up box art. "
                              "Covers are made from the games themselves.")
        online = None
        if ref and self.want_boxart:
            self.progress("download", 0, 0, "checking the internet...")
            online = bc.online()
        if ref:
            bc.fetch_covers(games, cache_dir() / "boxart", self.progress, offline=not online)
        if ref and self.want_boxart and not online:
            saved = sum(1 for g in games if g.get("boxart"))
            if saved:
                self.note("warn", f"I can't reach the internet, so I used the box art saved from your last run "
                                  f"({saved} games) and made the other covers from the games' own XMB pictures. "
                                  "Connect to the internet and run Setup again for the rest.")
            else:
                self.note("warn", "I can't reach the internet, so this time every game's cover is made from its "
                                  "own XMB pictures (PSP games show as UMD discs). Connect to the internet and run "
                                  "Setup again to get the real box art.")

        # 5. covers
        self.step(5, "Making the covers")
        bc.write_pack(games, app_dir / "data", self.progress, ref)
        self.log("")
        bc.summary(games, self.log)
        self.finish_notes(games, info, online, t0)
        self.ev.put(("finished", True))

    def finish_notes(self, games, info, online, t0):
        live = [g for g in games if g["plat"] != "dup"]
        per = {t: [0, 0] for t in TABS}
        for g in live:
            t = TAB_OF[g["plat"]]
            per[t][0] += 1
            per[t][1] += 1 if g.get("cover") and not g.get("xmb") else 0
        boxart = sum(v[1] for v in per.values())
        made = len(live) - boxart
        if live:
            parts = [f"{t} {n}" for t, (n, b) in per.items() if n]
            self.note("ok", f"{len(live)} games found:  " + "  ·  ".join(parts))
            if boxart:
                self.note("ok", f"{boxart} with their real box art, {made} with covers made from the game itself."
                          if made else f"All {boxart} have their real box art.")
            elif made:
                self.note("ok", f"{made} covers made from the games' own XMB pictures.")
        no_art = [g for g in live if g.get("xmb") and online]
        if no_art:
            names = ", ".join(g["title"] for g in no_art[:10])
            more = f", and {len(no_art) - 10} more" if len(no_art) > 10 else ""
            self.note("info", f"No box art online for: {names}{more}. Their covers are made from the game "
                              "itself (PSP ones show as UMD discs). Homebrew never has box art, so that's normal.")
        for g in live:
            if g.get("note") and "PS1 disc image" in g["note"]:
                self.note("warn", f"{g['file']} is a PS1 disc image in the ISO folder. The PSP can't start it "
                                  "like that: convert it to an EBOOT (with pop-fe or PSX2PSP) and put it in "
                                  "PSP/GAME.")
        # emulators for the cartridge tabs
        emus = " ".join(e for _, e in info.get("emulators", []))
        ra = "RetroArch" in emus
        have = {"Game Boy": ra or "gpSP" in emus or bool(info.get("rom_homebrew")),
                "NES": ra or "NesterJ" in emus or bool(info.get("rom_homebrew"))}
        for tab, ok in have.items():
            if per.get(tab, [0])[0] and not ok:
                self.note("warn", f"You have {tab} games but I don't see an emulator for them. Install "
                                  f"RetroArch for PSP (or {'gpSP' if tab == 'Game Boy' else 'NesterJ'}) in "
                                  "PSP/GAME so Cover Flow PSP can start them.")
        if not info.get("ark"):
            self.note("info", "I don't see ARK-4 on this card. Cover Flow PSP needs custom firmware (ARK-4, "
                              "PRO or LME) to start games. If your PSP already runs one, ignore this.")
        self.note("ok", "Done! Now safely eject the PSP or the card in Windows, turn off USB Connection on "
                        "the PSP, and open Game → Memory Stick → Cover Flow PSP.")
        self.log(f"\nfinished in {time.time() - t0:.0f}s")

    def save_report(self):
        text = "\n".join(self.report)
        for d in ([self.app_dir] if self.app_dir and self.app_dir.exists() else []) + [cache_dir()]:
            try:
                (d / "Setup report.txt").write_text(text, "utf-8")
                self.ev.put(("report", str(d / "Setup report.txt")))
                return
            except OSError:
                continue


def friendly_os_error(e, root):
    if e.errno == errno.ENOSPC:
        return "Your memory card is full. Delete something you don't need, then run Setup again."
    if e.errno in (errno.EACCES, errno.EROFS, errno.EPERM):
        return (f"Windows won't let me write to {root}. Check the card's lock switch, or that USB Connection "
                "is still on, then run Setup again.")
    if not Path(root).exists():
        return "The PSP or the card was disconnected. Connect it again and run Setup again."
    return f"I couldn't read or write a file: {e}. Check the connection and run Setup again."


# --------------------------------------------------------------------------
# the window
# --------------------------------------------------------------------------

BG = "#0b111e"
PANEL = "#121b2e"
EDGE = "#22304d"
TEXT = "#e4e9f4"
DIM = "#93a0b8"
BLUE = "#2878ff"
BLUE_HI = "#4c8fff"
OK, WARN, ERR = "#58d68d", "#f4c542", "#ff6b6b"

STEPS = ["Checking your PSP", "Finding your games", "Installing Cover Flow PSP", "Getting box art",
         "Making the covers"]


class App:
    def __init__(self, tk_root):
        self.w = tk_root
        self.events = queue.Queue()
        self.job = None
        self.drives = []
        self.custom = []                   # picked with Browse
        self.report_path = None
        tk_root.title(f"Cover Flow PSP Setup {VERSION}")
        tk_root.configure(bg=BG)
        self.scale = max(1.0, tk_root.winfo_fpixels("1i") / 96.0)
        try:
            for ico in (bc.RES / "setup_art" / "setup.ico", HERE / "setup_art" / "setup.ico"):
                if ico.exists() and os.name == "nt":
                    tk_root.iconbitmap(default=str(ico))
                    break
        except tk.TclError:
            pass
        self.style()
        self.build()
        self.refresh_drives()
        tk_root.protocol("WM_DELETE_WINDOW", self.close)
        tk_root.after(100, self.pump)
        tk_root.after(2500, self.watch_drives)

    def px(self, n):
        return int(n * self.scale)

    def style(self):
        st = ttk.Style(self.w)
        st.theme_use("clam")
        st.configure(".", background=BG, foreground=TEXT, fieldbackground=PANEL, bordercolor=EDGE,
                     lightcolor=EDGE, darkcolor=EDGE, troughcolor=PANEL, font=("Segoe UI", 10))
        st.configure("TLabel", background=BG, foreground=TEXT)
        st.configure("Dim.TLabel", foreground=DIM)
        st.configure("H.TLabel", font=("Segoe UI Semibold", 11))
        st.configure("TCheckbutton", background=BG, foreground=TEXT)
        st.map("TCheckbutton", background=[("active", BG)], indicatorcolor=[("selected", BLUE), ("!selected", PANEL)])
        st.configure("TButton", background=PANEL, foreground=TEXT, padding=(12, 5), relief="flat")
        st.map("TButton", background=[("active", EDGE), ("disabled", BG)], foreground=[("disabled", "#55607a")])
        st.configure("Go.TButton", background=BLUE, foreground="white", font=("Segoe UI Semibold", 12),
                     padding=(28, 9))
        st.map("Go.TButton", background=[("active", BLUE_HI), ("disabled", "#26324d")],
               foreground=[("disabled", "#7c88a2")])
        st.configure("TCombobox", fieldbackground=PANEL, background=PANEL, foreground=TEXT, arrowcolor=TEXT,
                     padding=4)
        st.map("TCombobox", fieldbackground=[("readonly", PANEL)], foreground=[("readonly", TEXT)],
               selectbackground=[("readonly", PANEL)], selectforeground=[("readonly", TEXT)])
        self.w.option_add("*TCombobox*Listbox.background", PANEL)
        self.w.option_add("*TCombobox*Listbox.foreground", TEXT)
        self.w.option_add("*TCombobox*Listbox.selectBackground", BLUE)
        st.configure("Horizontal.TProgressbar", background=BLUE, troughcolor=PANEL, bordercolor=EDGE,
                     lightcolor=BLUE, darkcolor=BLUE, thickness=self.px(10))

    def build(self):
        w = self.w
        # banner
        self.banner = None
        for p in (bc.RES / "setup_art" / "header.png", HERE / "setup_art" / "header.png"):
            if p.exists():
                try:
                    from PIL import Image, ImageTk
                    im = Image.open(p)
                    if self.scale > 1.05:
                        im = im.resize((int(im.size[0] * self.scale), int(im.size[1] * self.scale)), Image.LANCZOS)
                    self.banner = ImageTk.PhotoImage(im)
                    tk.Label(w, image=self.banner, bg=BG, bd=0).pack(fill="x")
                except Exception:
                    pass
                break
        if self.banner is None:
            tk.Label(w, text="Cover Flow PSP Setup", bg=BG, fg=TEXT, font=("Segoe UI Semibold", 20),
                     pady=16).pack(fill="x")

        foot = ttk.Frame(w, padding=(self.px(22), self.px(6), self.px(22), self.px(12)))
        foot.pack(side="bottom", fill="x")
        ttk.Button(foot, text="Read Me", command=self.open_readme).pack(side="left")
        self.report_btn = ttk.Button(foot, text="Setup report", command=self.open_report, state="disabled")
        self.report_btn.pack(side="left", padx=(8, 0))
        link = tk.Label(foot, text="Cover Flow will always be free. Feel free to support me here", bg=BG, fg="#8fb6ff",
                        cursor="hand2", font=("Segoe UI", 10, "underline"))
        link.pack(side="right")
        link.bind("<Button-1>", lambda e: webbrowser.open(SUPPORT_URL))

        body = ttk.Frame(w, padding=(self.px(22), self.px(14), self.px(22), self.px(4)))
        body.pack(fill="both", expand=True)

        ttk.Label(body, text="1.  Your PSP", style="H.TLabel").pack(anchor="w")
        ttk.Label(body, text="Plug in your PSP with its USB cable and turn on USB Connection (in the PSP's "
                             "Settings), or put its memory card in your PC.", style="Dim.TLabel",
                  wraplength=self.px(660)).pack(anchor="w", pady=(2, 6))
        row = ttk.Frame(body)
        row.pack(fill="x")
        self.drive_var = tk.StringVar()
        self.drive_box = ttk.Combobox(row, textvariable=self.drive_var, state="readonly")
        self.drive_box.pack(side="left", fill="x", expand=True)
        self.drive_box.bind("<<ComboboxSelected>>", lambda e: self.drive_changed())
        ttk.Button(row, text="Refresh", command=self.refresh_drives).pack(side="left", padx=(8, 0))
        ttk.Button(row, text="Browse...", command=self.browse).pack(side="left", padx=(8, 0))
        self.drive_msg = ttk.Label(body, text="", style="Dim.TLabel", wraplength=self.px(660))
        self.drive_msg.pack(anchor="w", pady=(4, 0))

        ttk.Label(body, text="2.  Box art", style="H.TLabel").pack(anchor="w", pady=(self.px(12), 0))
        self.boxart_var = tk.BooleanVar(value=True)
        tk.Checkbutton(body, text="Download the real box art from the internet (recommended)",
                       variable=self.boxart_var, bg=BG, fg=TEXT, selectcolor=PANEL, activebackground=BG,
                       activeforeground=TEXT, font=("Segoe UI", 10), bd=0, highlightthickness=0,
                       cursor="hand2").pack(anchor="w", pady=(4, 0))
        ttk.Label(body, text="Without it, or for games with no box art online, covers are made from each "
                             "game's own XMB pictures, and PSP games show as UMD discs.", style="Dim.TLabel",
                  wraplength=self.px(660)).pack(anchor="w", pady=(2, 0))

        go_row = ttk.Frame(body)
        go_row.pack(fill="x", pady=(self.px(14), self.px(6)))
        self.go = ttk.Button(go_row, text="Install", style="Go.TButton", command=self.start)
        self.go.pack(side="left")
        self.step_lbl = ttk.Label(go_row, text="", style="H.TLabel")
        self.step_lbl.pack(side="left", padx=(self.px(16), 0))

        self.bar = ttk.Progressbar(body, mode="determinate", maximum=1000)
        self.bar.pack(fill="x")
        self.what_lbl = ttk.Label(body, text="", style="Dim.TLabel")
        self.what_lbl.pack(anchor="w", pady=(3, 4))

        box = tk.Frame(body, bg=EDGE, bd=0)
        box.pack(fill="both", expand=True)
        self.notes = tk.Text(box, height=8, bg=PANEL, fg=TEXT, bd=0, highlightthickness=0, wrap="word",
                             font=("Segoe UI", 10), padx=self.px(10), pady=self.px(8), cursor="arrow")
        sb = ttk.Scrollbar(box, command=self.notes.yview)
        self.notes.configure(yscrollcommand=sb.set)
        sb.pack(side="right", fill="y", padx=(0, 1), pady=1)
        self.notes.pack(side="left", fill="both", expand=True, padx=1, pady=1)
        for tag, col in (("ok", OK), ("warn", WARN), ("error", ERR), ("info", "#8fb6ff")):
            self.notes.tag_configure(tag, foreground=col, font=("Segoe UI Semibold", 10))
        self.notes.tag_configure("body", foreground=TEXT, lmargin1=0, lmargin2=self.px(22), spacing3=self.px(5))
        self.notes.configure(state="disabled")

        self.say("info", "Hi! Pick your PSP above and press Install. It's safe to run Setup again any time: "
                         "after adding games, or to get box art once you're online.")
        w.update_idletasks()
        w.minsize(self.px(700), self.px(660))
        w.geometry(f"{self.px(744)}x{self.px(760)}")

    # -- drives
    def refresh_drives(self):
        keep = self.current_drive()
        self.drives = self.custom + list_drives()
        self.drive_box["values"] = [d.describe() for d in self.drives]
        roots = [d.root for d in self.drives]
        if keep and keep.root in roots:
            self.drive_box.current(roots.index(keep.root))
        elif self.drives:
            self.drive_box.current(0)
        else:
            self.drive_var.set("")
        self.drive_changed()

    def watch_drives(self):
        """plugging the PSP in (or a card) shows up by itself"""
        if self.job is None:
            try:
                now = [d.root for d in list_drives()]
                if now != [d.root for d in self.drives if d not in self.custom]:
                    self.refresh_drives()
            except Exception:
                pass
        self.w.after(2500, self.watch_drives)

    def browse(self):
        d = filedialog.askdirectory(title="Choose your PSP's memory card (the drive with the PSP folder)")
        if not d:
            return
        p = Path(d)
        # they picked PSP or PSP/GAME inside the card: use the card itself
        while p.name.upper() in ("PSP", "GAME", "ISO") and p.parent != p:
            p = p.parent
        u = shutil.disk_usage(p)
        drv = Drive(str(p), p.name or str(p), u.total, u.free, False, (p / "PSP").is_dir())
        self.custom = [drv]
        self.drives = self.custom + [x for x in self.drives if x.root != drv.root and x not in self.custom]
        self.drive_box["values"] = [x.describe() for x in self.drives]
        self.drive_box.current(0)
        self.drive_changed()

    def current_drive(self):
        i = self.drive_box.current()
        return self.drives[i] if 0 <= i < len(self.drives) else None

    def drive_changed(self):
        d = self.current_drive()
        if not d:
            self.drive_msg.configure(text="I can't find your PSP. Connect it with USB and choose USB Connection "
                                          "in the PSP's Settings, or put its memory card in your PC. Then press "
                                          "Refresh. (Or press Browse to pick it yourself.)", foreground=WARN)
            self.go.state(["disabled"])
            return
        if self.job is None:
            self.go.state(["!disabled"])
        if d.has_psp:
            app = (Path(d.root) / "PSP" / "GAME" / APP_FOLDER / "EBOOT.PBP").exists()
            msg = "This looks like your PSP." + (" Cover Flow PSP is already on it: Install updates it and keeps "
                                                 "your settings." if app else "")
            self.drive_msg.configure(text=msg, foreground=OK)
        else:
            self.drive_msg.configure(text="This drive has no PSP folder. If it's a new memory card, format it in "
                                          "the PSP first (Settings > System Settings > Format Memory Stick). "
                                          "Otherwise, pick another drive.", foreground=WARN)

    # -- running
    def start(self):
        d = self.current_drive()
        if not d or self.job:
            return
        if not d.has_psp and not messagebox.askyesno(
                "No PSP folder", f"{d.root} doesn't have a PSP folder, so it may not be your PSP's memory card.\n\n"
                                 "Install Cover Flow PSP on it anyway?"):
            return
        self.clear_notes()
        self.go.state(["disabled"])
        self.drive_box.state(["disabled"])
        self.report_btn.state(["disabled"])
        self.bar["value"] = 0
        self.job = Job(d.root, self.boxart_var.get(), self.events)
        self.job.start()

    def pump(self):
        try:
            while True:
                ev = self.events.get_nowait()
                kind = ev[0]
                if kind == "step":
                    self.step_lbl.configure(text=f"Step {ev[1]} of {len(STEPS)}:  {ev[2]}")
                    self.bar.configure(mode="determinate")
                    self.bar["value"] = 0
                    self.what_lbl.configure(text="")
                elif kind == "progress":
                    done, total, what = ev[1], ev[2], ev[3]
                    if total:
                        if str(self.bar.cget("mode")) != "determinate":
                            self.bar.stop()
                            self.bar.configure(mode="determinate")
                        self.bar["value"] = 1000 * done / total
                        self.what_lbl.configure(text=f"{done} of {total}   {what}"[:110])
                    else:
                        if str(self.bar.cget("mode")) != "indeterminate":
                            self.bar.configure(mode="indeterminate")
                            self.bar.start(12)
                        self.what_lbl.configure(text=(f"{done} found   {what}" if done else what)[:110])
                elif kind == "note":
                    self.say(ev[1], ev[2])
                elif kind == "report":
                    self.report_path = ev[1]
                    self.report_btn.state(["!disabled"])
                elif kind == "finished":
                    self.bar.stop()
                    self.bar.configure(mode="determinate")
                    self.bar["value"] = 1000 if ev[1] else self.bar["value"]
                    self.step_lbl.configure(text="All done!" if ev[1] else "Stopped")
                    self.what_lbl.configure(text="")
                    self.job = None
                    self.drive_box.state(["!disabled"])
                    self.drive_box.state(["readonly"])
                    self.go.configure(text="Run again")
                    self.go.state(["!disabled"])
        except queue.Empty:
            pass
        self.w.after(60, self.pump)

    def clear_notes(self):
        self.notes.configure(state="normal")
        self.notes.delete("1.0", "end")
        self.notes.configure(state="disabled")

    def say(self, level, text):
        mark = {"ok": "✔  ", "warn": "!  ", "error": "✖  ", "info": "•  "}[level]
        self.notes.configure(state="normal")
        self.notes.insert("end", mark, level)
        self.notes.insert("end", text + "\n", "body")
        self.notes.configure(state="disabled")
        self.notes.see("end")

    def open_readme(self):
        p = find_readme()
        if p:
            open_file(p)
        else:
            messagebox.showinfo("Read Me", "The Read Me is in the folder you downloaded, next to Setup.")

    def open_report(self):
        if self.report_path:
            open_file(self.report_path)

    def close(self):
        if self.job and self.job.is_alive():
            if not messagebox.askyesno("Setup is still working",
                                       "Setup is still writing to your PSP. Stop now? (Nothing breaks: run Setup "
                                       "again later to finish.)"):
                return
            self.job.cancel = True
            self.job.join(timeout=10)
        self.w.destroy()


def open_file(p):
    try:
        if os.name == "nt":
            os.startfile(str(p))
        elif sys.platform == "darwin":
            os.system(f'open "{p}"')
        else:
            os.system(f'xdg-open "{p}"')
    except OSError:
        pass


def headless(argv):
    """--headless <card> [--offline] [--log file]: the same work without the window (for testing)"""
    card = argv[argv.index("--headless") + 1]
    logf = argv[argv.index("--log") + 1] if "--log" in argv else None
    q = queue.Queue()
    job = Job(card, "--offline" not in argv, q)
    if "--offline" in argv:
        bc.online = lambda: False
    job.run()
    lines = [f"payload={find_payload()} snapshot={find_snapshot()} fonts={bc.FONTS.exists()}"]
    while not q.empty():
        e = q.get()
        if e[0] in ("note", "finished", "report"):
            lines.append(" ".join(str(x) for x in e))
    text = "\n".join(lines)
    if logf:
        Path(logf).write_text(text, "utf-8")
    else:
        print(text)


def main():
    if "--headless" in sys.argv:
        headless(sys.argv)
        return
    if os.name == "nt":
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)      # sharp text on high-DPI screens
        except Exception:
            pass
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
