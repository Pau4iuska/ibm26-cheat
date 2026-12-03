#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""IBM 26 — чит-панель.

Два окна в одном:
  МАТЧ      — счёт и полная строка статов каждого игрока (пишет match_cheat.txt)
  МЕНЕДЖЕР  — правка сейва: деньги, усталость, травмы, скиллы, контракты, таблица

Игру запускать через IBM26_Cheat.exe, иначе DLL не загрузится.
Перед правкой сейва игру нужно закрыть: она держит файл и перезапишет его при выходе.
"""

import ctypes
import ctypes.wintypes as wt
import glob
import json
import os
import shutil
import sys
import time
import tkinter as tk
from tkinter import messagebox, ttk
from datetime import datetime

HOME = os.path.expanduser("~")
SAVE_DIR = os.path.join(HOME, "AppData", "LocalLow", "Uplay Basketball", "IBM 2026", "Save")
TOOLS_DIR = os.path.join(HOME, "Documents", "IBM2026-tools")
CFG_PATH = os.path.join(TOOLS_DIR, "match_cheat.txt")
GUI_STATE = os.path.join(TOOLS_DIR, "gui_state.json")
CACHE_PATH = os.path.join(os.environ.get("TEMP", TOOLS_DIR), "ibm26_roster_cache.json")
CACHE_VER = 3

POS_NAMES = {1: "PG", 2: "SG", 3: "SF", 4: "PF", 5: "C"}

BG      = "#0e1116"
CARD    = "#161a21"
CARD2   = "#1b2029"
LINE    = "#252c38"
TEXT    = "#e9eef5"
MUTED   = "#7d8798"
ACCENT  = "#34d399"
ACC_DK  = "#12b981"
DANGER  = "#f87171"
WARN    = "#fbbf24"
BLUE    = "#60a5fa"

POS_COLOR = {"PG": "#60a5fa", "SG": "#34d399", "SF": "#fbbf24", "PF": "#fb923c", "C": "#f472b6"}

SKILLS = [
    ("pass", "Пас"), ("dribling", "Дрибл"), ("mark", "Защита"), ("dunk", "Данк"),
    ("throw1", "Штраф"), ("throw2", "2-очк"), ("throw3", "3-очк"), ("block", "Блок"),
    ("rebound", "Подбор"), ("steal", "Перехв"), ("power", "Сила"), ("speed", "Скорость"),
    ("resistance", "Выносл"), ("jump", "Прыжок"), ("fight", "Характер"), ("leadership", "Лидер"),
]

MONEY_FIELDS = ["budget", "budget_transfers", "budget_salaries",
                "adjustable_budget", "extra_budget_salaries", "extra_budget_transfers"]
BIG_MONEY = "1000000000000"


# ------------------------------------------------------------------ save utils
def fmt_num(value, default=0):
    try:
        return str(int(round(float(value))))
    except (TypeError, ValueError):
        return str(default)


def newest_save():
    files = []
    for p in glob.glob(os.path.join(SAVE_DIR, "*.ibm")):
        base = os.path.basename(p)
        if base.startswith("backup_") or "BEFORE-HANG" in base:
            continue
        files.append(p)
    return max(files, key=os.path.getmtime) if files else None


def game_running():
    TH32CS_SNAPPROCESS = 0x00000002

    class PROCESSENTRY32(ctypes.Structure):
        _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD),
                    ("th32ProcessID", wt.DWORD), ("th32DefaultHeapID", ctypes.c_void_p),
                    ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
                    ("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", ctypes.c_long),
                    ("dwFlags", wt.DWORD), ("szExeFile", ctypes.c_char * 260)]

    k32 = ctypes.windll.kernel32
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap == -1:
        return False
    entry = PROCESSENTRY32()
    entry.dwSize = ctypes.sizeof(entry)
    found = False
    ok = k32.Process32First(snap, ctypes.byref(entry))
    while ok:
        name = entry.szExeFile.decode("mbcs", "ignore").lower()
        if "ibm 2026" in name:
            found = True
            break
        ok = k32.Process32Next(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return found


def backup_save(path):
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    dst = os.path.join(SAVE_DIR, f"backup_{stamp}.ibm")
    shutil.copy2(path, dst)
    backups = sorted(glob.glob(os.path.join(SAVE_DIR, "backup_*.ibm")), key=os.path.getmtime)
    for old in backups[:-8]:
        try:
            os.remove(old)
        except OSError:
            pass
    return dst


def write_save(path, data):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
    os.replace(tmp, path)


def load_save_data(path):
    with open(path, "r", encoding="utf-8") as f:
        data = json.load(f)
    tabs = {t["name"]: t for t in data["tables"]}
    return data, tabs


def find_roster(save_path):
    """(team_id, [(pid, name, pos, dorsal, ovr, minutes)], bench)."""
    st = os.stat(save_path)
    key = f"{save_path}|{st.st_mtime_ns}|{st.st_size}|v{CACHE_VER}"
    if os.path.exists(CACHE_PATH):
        try:
            with open(CACHE_PATH, "r", encoding="utf-8") as f:
                cached = json.load(f)
            if cached.get("key") == key:
                return cached["team_id"], [tuple(x) for x in cached["roster"]], cached["bench"]
        except Exception:
            pass

    data, tabs = load_save_data(save_path)
    sg = tabs["save_game"]
    team_id = int(sg["datos"][0][sg["fields"].index("id_team")])

    bp = tabs["bplayer"]
    bpf = bp["fields"]
    bpd = tabs["bplayer_data"]
    bpdf = bpd["fields"]
    idx = {name: i for i, name in enumerate(bpdf)}
    players_by_id = {int(r[bpf.index("id")]): r for r in bp["datos"]}

    rotation = []
    lu = tabs.get("team_lineup_position")
    if lu:
        luf = lu["fields"]
        li = {n: k for k, n in enumerate(luf)}
        for row in lu["datos"]:
            try:
                if int(row[li["id_team"]]) != team_id or int(row[li["aligned"]]) != 1:
                    continue
                pid = int(row[li["id_bplayer"]])
                if pid <= 0:
                    continue
                rotation.append((int(row[li["num_position"]]), pid,
                                 int(float(row[li["minutes"]] or 0))))
            except Exception:
                continue
        rotation.sort()
    order = [pid for _, pid, _ in rotation]
    minutes = {pid: m for _, pid, m in rotation}

    def num(row, name, default=0.0):
        try:
            return float(row[idx[name]])
        except Exception:
            return default

    info = {}
    for row in bpd["datos"]:
        try:
            if int(row[idx["id_team"]]) != team_id:
                continue
            pid = int(row[idx["id_bplayer"]])
        except Exception:
            continue
        info_row = players_by_id.get(pid)
        if not info_row:
            continue
        surname = (info_row[bpf.index("surname")] or "").strip()
        name = (info_row[bpf.index("name")] or "").strip()
        full = (surname + " " + name).strip() or str(pid)
        pos = int(float(info_row[bpf.index("n_bplayer_position")] or 0))
        dorsal = int(float(row[idx["dorsal"]] or 0))
        skills = [num(row, s) for s, _ in SKILLS[:12]]
        ovr = int(round(sum(skills) / len(skills)))
        info[pid] = (pid, full, POS_NAMES.get(pos, "?"), dorsal, ovr, minutes.get(pid, 0))

    roster = [info[pid] for pid in order if pid in info]
    bench = len(info) - len(roster)
    if not roster:
        pos_order = {"PG": 1, "SG": 2, "SF": 3, "PF": 4, "C": 5}
        roster = sorted(info.values(), key=lambda r: (pos_order.get(r[2], 9), -r[4], r[1]))
        bench = 0

    try:
        with open(CACHE_PATH, "w", encoding="utf-8") as f:
            json.dump({"key": key, "team_id": team_id,
                       "roster": [list(x) for x in roster], "bench": bench}, f)
    except Exception:
        pass
    return team_id, roster, bench


# ------------------------------------------------------------------ widgets
def label(parent, text="", size=10, color=TEXT, bold=False, bg=CARD, **kw):
    fam = "Segoe UI Semibold" if bold else "Segoe UI"
    return tk.Label(parent, text=text, font=(fam, size), fg=color, bg=bg, **kw)


def entry(parent, width=5, size=10, bg=CARD2, justify="center"):
    return tk.Entry(parent, width=width, font=("Segoe UI Semibold", size), justify=justify,
                    bg=bg, fg=TEXT, insertbackground=ACCENT, relief="flat",
                    highlightthickness=1, highlightbackground=LINE, highlightcolor=ACCENT,
                    bd=0, disabledbackground=bg, disabledforeground=MUTED)


def card(parent, **kw):
    return tk.Frame(parent, bg=CARD, highlightthickness=1, highlightbackground=LINE, **kw)


def hover_button(btn, normal, active):
    btn.bind("<Enter>", lambda _e: btn.configure(bg=active))
    btn.bind("<Leave>", lambda _e: btn.configure(bg=normal))


def button(parent, text, cmd, bg=ACCENT, fg="#052e22", size=10, padx=16, pady=8, bold=True):
    fam = "Segoe UI Semibold" if bold else "Segoe UI"
    b = tk.Button(parent, text=text, command=cmd, font=(fam, size), fg=fg, bg=bg,
                  activebackground=bg, activeforeground=fg, relief="flat", bd=0,
                  cursor="hand2", padx=padx, pady=pady)
    hover_button(b, bg, ACC_DK if bg == ACCENT else CARD2)
    return b


def init_style(root):
    st = ttk.Style(root)
    try:
        st.theme_use("clam")
    except tk.TclError:
        pass
    st.configure("Dark.Vertical.TScrollbar", gripcount=0, background=LINE,
                 darkcolor=CARD, lightcolor=CARD, troughcolor=BG, bordercolor=BG,
                 arrowcolor=MUTED, relief="flat", borderwidth=0)
    st.map("Dark.Vertical.TScrollbar", background=[("active", ACCENT)])


class ScrollFrame(tk.Frame):
    def __init__(self, parent, bg=BG):
        super().__init__(parent, bg=bg)
        self.canvas = tk.Canvas(self, bg=bg, highlightthickness=0)
        self.sb = ttk.Scrollbar(self, orient="vertical", command=self.canvas.yview,
                                style="Dark.Vertical.TScrollbar")
        self.inner = tk.Frame(self.canvas, bg=bg)
        self.inner.bind("<Configure>",
                        lambda e: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
        self.win = self.canvas.create_window((0, 0), window=self.inner, anchor="nw")
        self.canvas.bind("<Configure>",
                         lambda e: self.canvas.itemconfigure(self.win, width=e.width))
        self.canvas.configure(yscrollcommand=self.sb.set)
        self.canvas.pack(side="left", fill="both", expand=True)
        self.sb.pack(side="right", fill="y")


# ------------------------------------------------------------------ app
class App:
    def __init__(self, root, team_id, roster, bench, save_path):
        self.root = root
        self.team_id = team_id
        self.roster = roster
        self.bench = bench
        self.save_path = save_path
        self.armed = False
        self.entries = {}          # pid -> dict(field -> Entry)
        self.tab = "match"
        self.mgr = None            # ManagerTab

        init_style(root)
        root.title("IBM 26 — чит-панель")
        root.geometry("1000x930")
        root.minsize(900, 700)
        root.configure(bg=BG)
        root.attributes("-topmost", True)

        # header
        head = tk.Frame(root, bg=BG)
        head.pack(fill="x", padx=18, pady=(14, 8))
        left = tk.Frame(head, bg=BG)
        left.pack(side="left")
        tk.Label(left, text="IBM 26", font=("Segoe UI Semibold", 15), fg=ACCENT, bg=BG).pack(side="left")
        tk.Label(left, text="  чит-панель", font=("Segoe UI", 11), fg=MUTED, bg=BG).pack(side="left")
        self.team_lbl = label(left, f"команда {team_id}  ·  {os.path.basename(save_path)}",
                              size=8, color=MUTED, bg=BG)
        self.team_lbl.pack(anchor="w", pady=(2, 0))

        seg = tk.Frame(head, bg=CARD, highlightthickness=1, highlightbackground=LINE)
        seg.pack(side="right")
        self.tab_btns = {}
        for key, text in (("match", "МАТЧ"), ("manager", "МЕНЕДЖЕР")):
            b = tk.Button(seg, text=text, font=("Segoe UI Semibold", 9),
                          command=lambda k=key: self.switch(k),
                          relief="flat", bd=0, cursor="hand2", padx=18, pady=7)
            b.pack(side="left")
            self.tab_btns[key] = b

        self.body = tk.Frame(root, bg=BG)
        self.body.pack(fill="both", expand=True)

        self.match_tab = tk.Frame(self.body, bg=BG)
        self.manager_tab = tk.Frame(self.body, bg=BG)
        self.manager_tab_holder = tk.Frame(self.manager_tab, bg=BG)
        self.manager_tab_holder.pack(fill="both", expand=True, padx=16, pady=8)

        self.build_match()
        self.switch("match")
        self.restore_state()
        root.bind("<F8>", lambda _e: self.apply())

        self.root.after(600, self.poll)
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)

    # ---------------------------------------------------------------- tabs
    def dbg_dump(self):
        r = self.root
        print("DBG root", r.winfo_width(), r.winfo_height(), r.geometry(),
              "scaling", r.tk.call("tk", "scaling"))
        print("DBG match_tab", self.match_tab.winfo_width())
        for w in self.match_tab.winfo_children():
            print("DBG  child", w.winfo_class(), w.winfo_width(), "req", w.winfo_reqwidth())
        first = next(iter(self.entries))
        row = self.entries[first]["pts"].master.master
        print("DBG row", row.winfo_width(), "req", row.winfo_reqwidth())
        self.root.destroy()

    def switch(self, key):
        self.tab = key
        for f in (self.match_tab, self.manager_tab):
            f.pack_forget()
        if key == "match":
            self.match_tab.pack(fill="both", expand=True)
        else:
            self.manager_tab.pack(fill="both", expand=True)
            if self.mgr is None:
                self.mgr = ManagerTab(self.manager_tab_holder, self.save_path, self.set_status)
                self.mgr.pack(fill="both", expand=True)
        for k, b in self.tab_btns.items():
            active = (k == key)
            b.configure(bg=CARD2 if active else CARD,
                        fg=ACCENT if active else MUTED,
                        activebackground=CARD2)

    # ---------------------------------------------------------------- match tab
    def build_match(self):
        wrap = self.match_tab

        sc = card(wrap)
        sc.pack(fill="x", padx=16, pady=(4, 8))
        top = tk.Frame(sc, bg=CARD)
        top.pack(fill="x", padx=16, pady=(10, 6))

        left = tk.Frame(top, bg=CARD)
        left.pack(side="left")

        def score_box(parent, caption, var):
            f = tk.Frame(parent, bg=CARD)
            f.pack(side="left")
            label(f, caption, size=8, color=MUTED, bold=True).pack(anchor="w", padx=2)
            e = entry(f, width=4, size=20)
            e.configure(textvariable=var)
            e.pack(pady=(2, 0), ipady=3, padx=2)
            return e

        self.mine_var = tk.StringVar()
        self.mine_e = score_box(left, "МОИ ОЧКИ", self.mine_var)
        tk.Label(left, text=":", font=("Segoe UI Semibold", 18), fg=MUTED, bg=CARD).pack(
            side="left", padx=6, pady=(14, 0))
        self.opp_var = tk.StringVar()
        self.opp_e = score_box(left, "СОПЕРНИК", self.opp_var)

        side = tk.Frame(top, bg=CARD)
        side.pack(side="right", fill="x", expand=True, padx=(18, 0))
        self.sum_var = tk.StringVar(value="")
        label(side, textvariable=self.sum_var, size=9, color=WARN, anchor="e",
              justify="right").pack(fill="x", pady=(10, 0))
        label(side, "четверти: ~25% каждую, счёт растёт по ходу матча", size=8,
              color=MUTED, anchor="e", justify="right").pack(fill="x", pady=(2, 0))
        self.mine_var.trace_add("write", lambda *_: self.update_sum())

        # roster card
        pf = card(wrap)
        pf.pack(fill="both", expand=True, padx=16, pady=(0, 8))

        hdr = tk.Frame(pf, bg=CARD)
        hdr.pack(fill="x", padx=14, pady=(10, 2))
        label(hdr, "СОСТАВ", size=9, color=MUTED, bold=True).pack(side="left")
        sub = "пусто = как сыграет" + (f"  ·  вне заявки: {self.bench}" if self.bench else "")
        label(hdr, sub, size=9, color=MUTED).pack(side="right")

        self.stat_spec = (("pts", "ОЧК", 200), ("reb", "ПОДБ", 40), ("ast", "ПЕР", 30),
                          ("stl", "ПЕРХ", 15), ("blk", "БЛК", 15), ("to", "ПОТ", 20),
                          ("pf", "ФОЛ", 6), ("min", "МИН", 40))

        def cell_w(key):
            return 56 if key in ("pts", "min") else 54

        def fixed(parent, text, width, bg, size=9, color=TEXT, bold=False, anchor="center",
                  height=30, pad_left=0):
            f = tk.Frame(parent, bg=bg, width=width, height=height)
            f.pack_propagate(False)
            f.pack(side="left")
            label(f, text, size=size, color=color, bold=bold, bg=bg, anchor=anchor).pack(
                fill="both", expand=True, padx=(pad_left if anchor == "w" else 0, 0))
            return f

        # header: [ПОЗ][ИМЯ ....][ОВР][8 stat columns]
        head_row = tk.Frame(pf, bg=CARD)
        head_row.pack(fill="x", padx=(12, 8), pady=(6, 2))
        fixed(head_row, "ПОЗ", 44, CARD, size=7, color=MUTED, bold=True, anchor="w",
              height=18, pad_left=4)
        head_right = tk.Frame(head_row, bg=CARD)
        head_right.pack(side="right")
        fixed(head_right, "ОВР", 46, CARD, size=7, color=MUTED, bold=True, height=18)
        for key, cap, _mx in self.stat_spec:
            c = tk.Frame(head_right, bg=CARD, width=cell_w(key), height=18)
            c.pack_propagate(False)
            c.pack(side="left", padx=(0, 2))
            label(c, cap, size=7, color=MUTED, bold=True).pack(fill="both", expand=True)
        label(head_row, "ИГРОК", size=7, color=MUTED, bold=True, bg=CARD,
              anchor="w").pack(side="left", fill="x", expand=True, padx=(6, 0))

        scroll = ScrollFrame(pf, bg=CARD)
        scroll.pack(fill="both", expand=True, padx=8, pady=(0, 8))
        self.roster_scroll = scroll

        for i, (pid, name, pos, dorsal, ovr, mins) in enumerate(self.roster):
            bg = CARD if i % 2 == 0 else CARD2
            r = tk.Frame(scroll.inner, bg=bg)
            r.pack(fill="x", pady=1)
            fixed(r, pos, 44, bg, size=9, color=POS_COLOR.get(pos, MUTED), bold=True,
                  anchor="w", pad_left=4)

            right = tk.Frame(r, bg=bg)
            right.pack(side="right")
            fixed(right, str(ovr), 46, bg, size=9, color=ACCENT if ovr >= 75 else MUTED, bold=True)

            fields = {}
            for key, _cap, _mx in self.stat_spec:
                c = tk.Frame(right, width=cell_w(key), height=30, bg=bg)
                c.pack_propagate(False)
                c.pack(side="left", padx=(0, 2), pady=3)
                e = entry(c, width=1, size=9, bg=bg)
                e.pack(fill="both", expand=True, padx=2, pady=2)
                e.bind("<KeyRelease>", lambda _e: self.update_sum())
                e.bind("<FocusIn>", lambda _e, ent=e: ent.select_range(0, "end"))
                fields[key] = e
            self.entries[pid] = fields

            label(r, name, size=10, color=TEXT, bg=bg, anchor="w").pack(
                side="left", fill="x", expand=True, padx=(6, 0))

        hints = tk.Frame(pf, bg=CARD)
        hints.pack(fill="x", padx=14, pady=(0, 8))
        label(hints, "ОЧК очки · ПОДБ подборы · ПЕР передачи · ПЕРХ перехваты · БЛК блоки · "
                     "ПОТ потери · ФОЛ фолы · МИН минуты", size=8, color=MUTED,
              anchor="w", justify="left").pack(fill="x")

        # footer
        foot = tk.Frame(wrap, bg=BG)
        foot.pack(fill="x", padx=16, pady=(0, 6))
        self.apply_btn = button(foot, "ПРИМЕНИТЬ  F8", self.apply)
        self.apply_btn.pack(side="left")
        self.clear_btn = button(foot, "СБРОС", self.clear, bg=CARD, fg=TEXT, padx=14)
        self.clear_btn.pack(side="left", padx=8)
        button(foot, "СОХРАНИТЬ ПРОФИЛЬ", self.save_profile, bg=CARD, fg=MUTED,
               padx=12, bold=False).pack(side="left", padx=(4, 0))
        button(foot, "ЗАГРУЗИТЬ ПРОФИЛЬ", self.load_profile, bg=CARD, fg=MUTED,
               padx=12, bold=False).pack(side="left", padx=6)
        button(foot, "ЗАКРЫТЬ", self.on_close, bg=BG, fg=MUTED, padx=8, bold=False).pack(side="right")

        self.status = label(wrap, "", size=9, color=MUTED, bg=BG, anchor="w", justify="left")
        self.status.pack(fill="x", padx=18, pady=(0, 10))

    # ---------------------------------------------------------------- state
    def set_status(self, text, color=MUTED):
        self.status.configure(text=text, fg=color)

    def update_sum(self):
        total = 0
        used = 0
        for pid, fields in self.entries.items():
            s = fields["pts"].get().strip()
            if not s:
                continue
            try:
                total += max(0, int(s))
                used += 1
            except ValueError:
                self.sum_var.set("в очках игрока не число")
                return
        if used == 0:
            self.sum_var.set("")
            return
        mine_s = self.mine_var.get().strip()
        try:
            mine_v = int(mine_s) if mine_s else None
        except ValueError:
            mine_v = None
        if mine_v is not None and mine_v < total:
            self.sum_var.set(f"игроки дают {total}, а «мои» {mine_v} — победит сумма игроков")
        elif mine_v is not None:
            self.sum_var.set(f"игроки {total} · остальным {max(0, mine_v - total)} до «мои»")
        else:
            self.sum_var.set(f"сумма игроков {total}")

    def read_cfg(self):
        try:
            with open(CFG_PATH, "r", encoding="utf-8") as f:
                return f.read()
        except FileNotFoundError:
            return ""

    def collect(self):
        mine_s = self.mine_var.get().strip()
        opp_s = self.opp_var.get().strip()
        mine = int(mine_s) if mine_s else None
        opp = int(opp_s) if opp_s else None
        if mine is not None and not 0 <= mine <= 400:
            raise ValueError("Мои очки: от 0 до 400")
        if opp is not None and not 0 <= opp <= 400:
            raise ValueError("Очки соперника: от 0 до 400")
        players = {}
        for pid, fields in self.entries.items():
            vals = {}
            for key, (mx) in (("pts", 200), ("reb", 40), ("ast", 30), ("stl", 15),
                              ("blk", 15), ("to", 20), ("pf", 6), ("min", 40)):
                s = fields[key].get().strip()
                if not s:
                    vals[key] = None
                    continue
                try:
                    v = int(s)
                except ValueError:
                    raise ValueError(f"Игрок {pid}: «{s}» не число")
                if not 0 <= v <= mx:
                    raise ValueError(f"Игрок {pid}: значение {v} вне 0..{mx}")
                vals[key] = v
            if any(v is not None for v in vals.values()):
                players[pid] = vals
        return mine, opp, players

    def write_cfg(self, armed, mine, opp, players):
        os.makedirs(TOOLS_DIR, exist_ok=True)
        lines = [f"armed={1 if armed else 0}", f"ts={int(time.time())}",
                 f"team={self.team_id}",
                 "mine=" + ("" if mine is None else str(mine)),
                 "opp=" + ("" if opp is None else str(opp)),
                 "roster=" + ",".join(str(p[0]) for p in self.roster)]
        order = ["pts", "reb", "ast", "stl", "blk", "to", "pf", "min"]
        for pid, vals in players.items():
            cells = [str(vals.get(k)) if vals.get(k) is not None else "" for k in order]
            while cells and cells[-1] == "":
                cells.pop()
            lines.append(f"p={pid}:" + ":".join(cells))
        tmp = CFG_PATH + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        os.replace(tmp, CFG_PATH)

    # ---------------------------------------------------------------- actions
    def apply(self):
        try:
            mine, opp, players = self.collect()
            if mine is None and opp is None and not players:
                self.set_status("Пусто. Заполни счёт или статы игроков.", WARN)
                return
            self.write_cfg(True, mine, opp, players)
            self.armed = True
            self.apply_btn.configure(state="disabled", bg=CARD2, fg=MUTED)
            self.set_status("Принято. Счёт пойдёт по четвертям, статы запишутся на сирене.", ACCENT)
            self.save_profile(silent=True)
            if self.mgr:
                self.mgr.refresh_live()
        except ValueError as e:
            self.set_status(str(e), DANGER)
        except Exception as e:
            self.set_status(f"Не удалось записать конфиг: {e}", DANGER)

    def clear(self):
        try:
            self.write_cfg(False, None, None, {})
            self.armed = False
            self.apply_btn.configure(state="normal", bg=ACCENT, fg="#052e22")
            for fields in self.entries.values():
                for e in fields.values():
                    e.delete(0, "end")
            self.mine_var.set("")
            self.opp_var.set("")
            self.update_sum()
            self.set_status("Сброшено. Матч закончится как обычно.", MUTED)
        except Exception as e:
            self.set_status(f"Не удалось сбросить: {e}", DANGER)

    def save_profile(self, silent=False):
        try:
            mine, opp, players = self.collect()
            state = {"mine": mine, "opp": opp, "players": players}
            os.makedirs(TOOLS_DIR, exist_ok=True)
            with open(GUI_STATE, "w", encoding="utf-8") as f:
                json.dump(state, f, ensure_ascii=False)
            if not silent:
                self.set_status("Профиль сохранён — заполнится сам при следующем запуске.", ACCENT)
        except Exception as e:
            self.set_status(f"Профиль не сохранён: {e}", DANGER)

    def restore_state(self):
        try:
            with open(GUI_STATE, "r", encoding="utf-8") as f:
                st = json.load(f)
        except Exception:
            self.set_status("Заполни счёт и статы, нажми «Применить» (F8).", MUTED)
            return
        if st.get("mine") is not None:
            self.mine_var.set(str(st["mine"]))
        if st.get("opp") is not None:
            self.opp_var.set(str(st["opp"]))
        for pid_s, vals in (st.get("players") or {}).items():
            fields = self.entries.get(int(pid_s))
            if not fields:
                continue
            for k, v in vals.items():
                if v is not None and k in fields:
                    fields[k].insert(0, str(v))
        self.update_sum()
        self.set_status("Заполни счёт и статы, нажми «Применить» (F8).", MUTED)

    def load_profile(self):
        self.restore_state()
        self.set_status("Профиль загружен из последнего сохранения.", ACCENT)

    def poll(self):
        txt = self.read_cfg()
        armed_now = any(line.strip() == "armed=1" for line in txt.splitlines())
        if self.armed and not armed_now:
            self.armed = False
            self.apply_btn.configure(state="normal", bg=ACCENT, fg="#052e22")
            self.set_status("Применено ✓  можно заполнять следующий матч.", ACCENT)
        self.root.after(2000, self.poll)

    def on_close(self):
        try:
            self.save_profile(silent=True)
        except Exception:
            pass
        self.root.destroy()


# ------------------------------------------------------------------ manager tab
class ManagerTab(tk.Frame):
    def __init__(self, parent, save_path, status_cb):
        super().__init__(parent, bg=BG)
        self.save_path = save_path
        self.status_cb = status_cb
        self.data = None
        self.tabs = None
        self.team = None
        self.mtime = None
        self.loaded_name = ""
        self.dirty = False
        self.player_ids = {}
        self.skill_entries = {}
        self.phase_rows = {}

        topbar = tk.Frame(self, bg=BG)
        topbar.pack(fill="x", pady=(0, 6))
        label(topbar, os.path.basename(save_path), size=9, color=MUTED, bg=BG).pack(side="left")
        self.state_lbl = label(topbar, "", size=9, color=MUTED, bg=BG)
        self.state_lbl.pack(side="left", padx=10)
        button(topbar, "ОБНОВИТЬ", self.reload, bg=CARD, fg=TEXT, padx=12, pady=6,
               bold=False).pack(side="right")

        self.scroll = ScrollFrame(self, bg=BG)
        self.scroll.pack(fill="both", expand=True)
        body = self.scroll.inner

        self.build_money(body)
        self.build_team(body)
        self.build_player(body)
        self.build_phase(body)

        foot = tk.Frame(self, bg=BG)
        foot.pack(fill="x", pady=(8, 4))
        button(foot, "СОХРАНИТЬ СЕЙВ", self.save_changes).pack(side="left")
        button(foot, "ОТКАТ", self.rollback, bg=CARD, fg=DANGER, padx=14).pack(side="left", padx=8)
        label(foot, "сейв копируется в backup_*.ibm перед записью", size=8,
              color=MUTED, bg=BG).pack(side="right")

        self.reload()

    # ---------------------------------------------------------------- data
    def reload(self):
        if game_running():
            self.state_lbl.configure(text="игра запущена — закрой её перед правкой сейва", fg=WARN)
        else:
            self.state_lbl.configure(text="игра закрыта — можно писать", fg=MUTED)
        try:
            self.mtime = os.path.getmtime(self.save_path)
            self.data, self.tabs = load_save_data(self.save_path)
        except Exception as e:
            self.state_lbl.configure(text=f"не прочитал сейв: {e}", fg=DANGER)
            return
        sg = self.tabs["save_game"]
        self.team = int(sg["datos"][0][sg["fields"].index("id_team")])
        self.loaded_name = os.path.basename(self.save_path)
        self.dirty = False
        self.fill_money()
        self.fill_players()
        self.fill_phase()
        self.update_dirty_label()

    def mark_dirty(self):
        self.dirty = True
        self.update_dirty_label()

    def update_dirty_label(self):
        self.state_lbl.configure(text=("изменено — нажми «СОХРАНИТЬ СЕЙВ»" if self.dirty
                                       else "изменений нет"), fg=WARN if self.dirty else MUTED)

    # ---------------------------------------------------------------- money
    def build_money(self, body):
        c = card(body)
        c.pack(fill="x", pady=(0, 8))
        head = tk.Frame(c, bg=CARD)
        head.pack(fill="x", padx=14, pady=(10, 4))
        label(head, "ФИНАНСЫ", size=9, color=MUTED, bold=True).pack(side="left")
        label(head, "budget + резервы клубa", size=9, color=MUTED).pack(side="right")

        grid = tk.Frame(c, bg=CARD)
        grid.pack(fill="x", padx=14, pady=(0, 4))
        self.money_entries = {}
        for i, f in enumerate(MONEY_FIELDS):
            cell = tk.Frame(grid, bg=CARD)
            cell.grid(row=i // 3, column=i % 3, sticky="w", padx=(0, 24), pady=2)
            label(cell, f, size=8, color=MUTED, anchor="w").pack(anchor="w")
            e = entry(cell, width=14, size=9, justify="left")
            e.pack(fill="x", ipady=3)
            e.bind("<KeyRelease>", lambda _e: self.on_money_edit())
            self.money_entries[f] = e

        btns = tk.Frame(c, bg=CARD)
        btns.pack(fill="x", padx=14, pady=(0, 8))
        button(btns, "МАКС ДЕНЕГ", self.money_max, padx=12, pady=6).pack(side="left")
        button(btns, "×2 ЗАРПЛАТЫ", self.salary_double, bg=CARD, fg=TEXT, padx=12, pady=6,
               bold=False).pack(side="left", padx=6)

    def finance_row(self):
        t = self.tabs["team_finances"]
        idx = {n: k for k, n in enumerate(t["fields"])}
        for r in t["datos"]:
            if int(r[idx["id_team"]]) == self.team:
                return t, idx, r
        return None, None, None

    def fill_money(self):
        t, idx, r = self.finance_row()
        if not r:
            return
        for f, e in self.money_entries.items():
            e.delete(0, "end")
            e.insert(0, str(r[idx[f]]))

    def on_money_edit(self):
        self.mark_dirty()

    def money_max(self):
        for e in self.money_entries.values():
            e.delete(0, "end")
            e.insert(0, BIG_MONEY)
        self.mark_dirty()

    def salary_double(self):
        t = self.tabs["bplayer_contract"]
        idx = {n: k for k, n in enumerate(t["fields"])}
        bd = self.tabs["bplayer_data"]
        bi = {n: k for k, n in enumerate(bd["fields"])}
        ids = {int(r[bi["id_bplayer"]]) for r in bd["datos"] if int(r[bi["id_team"]]) == self.team}
        n = 0
        for r in t["datos"]:
            if int(r[idx["id_bplayer"]]) in ids:
                r[idx["salary"]] = str(min(int(float(r[idx["salary"]])) * 2, 10 ** 12))
                r[idx["clause"]] = str(min(int(float(r[idx["clause"]])) * 2, 10 ** 13))
                n += 1
        self.mark_dirty()

    # ---------------------------------------------------------------- team
    def build_team(self, body):
        c = card(body)
        c.pack(fill="x", pady=(0, 8))
        head = tk.Frame(c, bg=CARD)
        head.pack(fill="x", padx=14, pady=(10, 4))
        label(head, "СОСТАВ — ФИЗИКА", size=9, color=MUTED, bold=True).pack(side="left")

        row = tk.Frame(c, bg=CARD)
        row.pack(fill="x", padx=14, pady=(0, 12))
        self.stamina_var = tk.StringVar(value="99")
        cell = tk.Frame(row, bg=CARD)
        cell.pack(side="left")
        label(cell, "выносливость", size=8, color=MUTED).pack(anchor="w")
        e = entry(cell, width=4, size=10)
        e.configure(textvariable=self.stamina_var)
        e.pack(ipady=3)
        button(row, "ВЫНОСЛ. ВСЕМ", self.stamina_all, padx=12, pady=6).pack(side="left", padx=(10, 0), pady=(12, 0))
        button(row, "ВЫЛЕЧИТЬ ВСЕХ", self.heal_all, bg=CARD, fg=TEXT, padx=12, pady=6).pack(side="left", padx=6, pady=(12, 0))
        button(row, "МОРАЛЬ 99", self.morale_all, bg=CARD, fg=TEXT, padx=12, pady=6).pack(side="left", padx=0, pady=(12, 0))
        button(row, "+5 ЛЕТ КОНТРАКТЫ", self.extend_contracts, bg=CARD, fg=TEXT, padx=12, pady=6).pack(side="left", padx=6, pady=(12, 0))

    def team_player_rows(self):
        bd = self.tabs["bplayer_data"]
        idx = {n: k for k, n in enumerate(bd["fields"])}
        return [(r, idx) for r in bd["datos"] if int(r[idx["id_team"]]) == self.team]

    def stamina_all(self):
        try:
            v = int(self.stamina_var.get().strip() or "99")
        except ValueError:
            self.state_lbl.configure(text="выносливость: число 0..99", fg=DANGER)
            return
        v = max(0, min(99, v))
        for r, idx in self.team_player_rows():
            r[idx["resistance"]] = str(v)
        bs = self.tabs["bplayer_state"]
        si = {n: k for k, n in enumerate(bs["fields"])}
        ids = {int(r[idx["id_bplayer"]]) for r, idx in self.team_player_rows()}
        for r in bs["datos"]:
            if int(r[si["id_bplayer"]]) in ids:
                r[si["physical_state"]] = str(v)
        self.mark_dirty()

    def heal_all(self):
        bs = self.tabs["bplayer_state"]
        si = {n: k for k, n in enumerate(bs["fields"])}
        ids = {int(r[idx["id_bplayer"]]) for r, idx in self.team_player_rows()}
        for r in bs["datos"]:
            if int(r[si["id_bplayer"]]) in ids:
                r[si["id_injury"]] = "0"
                r[si["date_injury"]] = "0000-00-00 00:00:00"
                r[si["physical_state"]] = "99"
        self.mark_dirty()

    def morale_all(self):
        bs = self.tabs["bplayer_state"]
        si = {n: k for k, n in enumerate(bs["fields"])}
        ids = {int(r[idx["id_bplayer"]]) for r, idx in self.team_player_rows()}
        for r in bs["datos"]:
            if int(r[si["id_bplayer"]]) in ids:
                r[si["mood"]] = "99"
                r[si["trust_coach"]] = "99"
                r[si["trust_teammates"]] = "99"
        self.mark_dirty()

    def extend_contracts(self):
        sg = self.tabs["save_game"]
        cur = sg["datos"][0][sg["fields"].index("current_date")]
        year = datetime.now().year
        try:
            year = int(cur.split("/")[-1].split(" ")[0])
        except Exception:
            pass
        end = f"6/30/{year + 5} 12:00:00 AM"
        t = self.tabs["bplayer_contract"]
        idx = {n: k for k, n in enumerate(t["fields"])}
        ids = {int(r[idx["id_bplayer"]]) for r, idx in self.team_player_rows()}
        for r in t["datos"]:
            if int(r[idx["id_bplayer"]]) in ids:
                r[idx["end_date"]] = end
        self.mark_dirty()
        self.state_lbl.configure(text=f"контракты продлены до {end}", fg=ACCENT)

    # ---------------------------------------------------------------- player
    def build_player(self, body):
        c = card(body)
        c.pack(fill="x", pady=(0, 8))
        head = tk.Frame(c, bg=CARD)
        head.pack(fill="x", padx=14, pady=(10, 4))
        label(head, "ИГРОК — СКИЛЛЫ", size=9, color=MUTED, bold=True).pack(side="left")
        label(head, "0..99, применяется сразу в память сейва", size=9, color=MUTED).pack(side="right")

        inner = tk.Frame(c, bg=CARD)
        inner.pack(fill="x", padx=14, pady=(0, 12))
        left = tk.Frame(inner, bg=CARD)
        left.pack(side="left", fill="y")
        self.player_list = tk.Listbox(left, height=11, width=26, bg=CARD2, fg=TEXT,
                                      selectbackground=ACCENT, selectforeground="#052e22",
                                      font=("Segoe UI", 9), relief="flat", bd=0,
                                      highlightthickness=1, highlightbackground=LINE,
                                      activestyle="none")
        self.player_list.pack(side="left", fill="y")
        self.player_list.bind("<<ListboxSelect>>", self.on_player_select)

        right = tk.Frame(inner, bg=CARD)
        right.pack(side="left", fill="both", expand=True, padx=(12, 0))
        grid = tk.Frame(right, bg=CARD)
        grid.pack(fill="x")
        for i, (key, txt) in enumerate(SKILLS):
            cell = tk.Frame(grid, bg=CARD)
            cell.grid(row=i // 4, column=i % 4, sticky="ew", padx=3, pady=2)
            grid.columnconfigure(i % 4, weight=1)
            label(cell, txt, size=8, color=MUTED, anchor="w").pack(anchor="w")
            e = entry(cell, width=5, size=9)
            e.pack(fill="x", ipady=1)
            self.skill_entries[key] = e

        act = tk.Frame(right, bg=CARD)
        act.pack(fill="x", pady=(8, 0))
        self.skill_btn = button(act, "ПРИМЕНИТЬ ИГРОКУ", self.apply_player, padx=12, pady=6)
        self.skill_btn.pack(side="left")
        button(act, "99 ВСЁ", self.player_max, bg=CARD2, fg=TEXT, padx=10, pady=6,
               bold=False).pack(side="left", padx=6)
        button(act, "99 ВСЕМ", self.all_players_max, bg=CARD2, fg=WARN, padx=10, pady=6,
               bold=False).pack(side="left")

    def fill_players(self):
        bd = self.tabs["bplayer_data"]
        bi = {n: k for k, n in enumerate(bd["fields"])}
        bp = self.tabs["bplayer"]
        pi = {n: k for k, n in enumerate(bp["fields"])}
        names = {}
        for r in bp["datos"]:
            pid = int(r[pi["id"]])
            names[pid] = ((r[pi["surname"]] or "").strip() + " " + (r[pi["name"]] or "").strip()).strip()

        self.player_ids = {}
        self.player_list.delete(0, "end")
        rows = [r for r in bd["datos"] if int(r[bi["id_team"]]) == self.team]
        rows.sort(key=lambda r: -float(r[bi["throw2"]] or 0))
        for r in rows:
            pid = int(r[bi["id_bplayer"]])
            self.player_ids[len(self.player_ids)] = (pid, bi, r)
            dorsal = fmt_num(r[bi["dorsal"]])
            name = (names.get(pid) or str(pid))[:21]
            self.player_list.insert("end", f"#{dorsal:>2}  {name}")
        if self.player_ids:
            self.player_list.selection_set(0)
            self.on_player_select()

    def on_player_select(self, _e=None):
        sel = self.player_list.curselection()
        if not sel:
            return
        entry = self.player_ids.get(sel[0])
        if not entry:
            return
        pid, bi, row = entry
        for key, e in self.skill_entries.items():
            e.delete(0, "end")
            e.insert(0, fmt_num(row[bi[key]]))

    def apply_player(self):
        sel = self.player_list.curselection()
        if not sel:
            return
        pid, bi, row = self.player_ids[sel[0]]
        for key, e in self.skill_entries.items():
            s = e.get().strip()
            if not s:
                continue
            try:
                v = int(s)
            except ValueError:
                self.state_lbl.configure(text=f"{key}: не число", fg=DANGER)
                return
            row[bi[key]] = str(max(0, min(99, v)))
        self.mark_dirty()
        self.state_lbl.configure(text=f"игрок {pid} обновлён", fg=ACCENT)

    def all_players_max(self):
        for _i, (pid, bi, row) in self.player_ids.items():
            for key, _txt in SKILLS:
                row[bi[key]] = "99"
        self.mark_dirty()
        self.state_lbl.configure(text="все скиллы у всех игроков = 99", fg=ACCENT)
        self.on_player_select()

    def player_max(self):
        for e in self.skill_entries.values():
            e.delete(0, "end")
            e.insert(0, "99")
        self.apply_player()

    # ---------------------------------------------------------------- phase
    def build_phase(self, body):
        c = card(body)
        c.pack(fill="x", pady=(0, 4))
        head = tk.Frame(c, bg=CARD)
        head.pack(fill="x", padx=14, pady=(10, 4))
        label(head, "ТАБЛИЦА", size=9, color=MUTED, bold=True).pack(side="left")
        label(head, "победы/поражения/место в турнирной таблице", size=9, color=MUTED).pack(side="right")

        inner = tk.Frame(c, bg=CARD)
        inner.pack(fill="x", padx=14, pady=(0, 12))
        self.phase_list = tk.Listbox(inner, height=6, width=48, bg=CARD2, fg=TEXT,
                                     selectbackground=ACCENT, selectforeground="#052e22",
                                     font=("Consolas", 9), relief="flat", bd=0,
                                     highlightthickness=1, highlightbackground=LINE,
                                     activestyle="none")
        self.phase_list.pack(side="left", fill="y")
        self.phase_list.bind("<<ListboxSelect>>", self.on_phase_select)

        right = tk.Frame(inner, bg=CARD)
        right.pack(side="left", fill="x", expand=True, padx=(12, 0))
        self.phase_fields = {}
        for i, (key, txt) in enumerate((("wins", "победы"), ("loses", "поражения"),
                                        ("ranking", "место"), ("total_points_favour", "очки +"))):
            cell = tk.Frame(right, bg=CARD)
            cell.grid(row=0, column=i, sticky="ew", padx=3)
            right.columnconfigure(i, weight=1)
            label(cell, txt, size=8, color=MUTED).pack(anchor="w")
            e = entry(cell, width=5, size=9)
            e.pack(fill="x", ipady=2)
            self.phase_fields[key] = e
        button(right, "ПРИМЕНИТЬ ТАБЛИЦУ", self.apply_phase, padx=12, pady=6).grid(
            row=1, column=0, columnspan=4, sticky="w", pady=(8, 0))

    def fill_phase(self):
        t = self.tabs["competition_phase_team"]
        ti = {n: k for k, n in enumerate(t["fields"])}
        self.phase_rows = {}
        self.phase_list.delete(0, "end")
        mine = [r for r in t["datos"] if int(r[ti["id_team"]]) == self.team]
        mine.sort(key=lambda r: (int(r[ti["id_competition"]]), int(r[ti["id_phase"]])))
        for r in mine:
            self.phase_rows[len(self.phase_rows)] = (r, ti)
            self.phase_list.insert("end", "comp %-4s фаза %-4s  %2s-%s  место %s" % (
                r[ti["id_competition"]], r[ti["id_phase"]], r[ti["wins"]],
                r[ti["loses"]], r[ti["ranking"]]))
        if self.phase_rows:
            self.phase_list.selection_set(0)
            self.on_phase_select()

    def on_phase_select(self, _e=None):
        sel = self.phase_list.curselection()
        if not sel or sel[0] not in self.phase_rows:
            return
        row, ti = self.phase_rows[sel[0]]
        for key, e in self.phase_fields.items():
            e.delete(0, "end")
            e.insert(0, str(row[ti[key]]))

    def apply_phase(self):
        sel = self.phase_list.curselection()
        if not sel or sel[0] not in self.phase_rows:
            return
        row, ti = self.phase_rows[sel[0]]
        try:
            wins = int(self.phase_fields["wins"].get().strip() or 0)
            loses = int(self.phase_fields["loses"].get().strip() or 0)
            ranking = int(self.phase_fields["ranking"].get().strip() or 1)
            favour = self.phase_fields["total_points_favour"].get().strip()
        except ValueError:
            self.state_lbl.configure(text="таблица: только целые числа", fg=DANGER)
            return
        row[ti["wins"]] = str(wins)
        row[ti["loses"]] = str(loses)
        row[ti["played"]] = str(wins + loses)
        row[ti["ranking"]] = str(ranking)
        if favour:
            try:
                row[ti["total_points_favour"]] = str(max(0, int(favour)))
            except ValueError:
                pass
        self.mark_dirty()
        self.state_lbl.configure(text="таблица обновлена", fg=ACCENT)

    # ---------------------------------------------------------------- save
    def collect_changes(self):
        t, idx, row = self.finance_row()
        if row:
            for f, e in self.money_entries.items():
                s = e.get().strip()
                if not s:
                    continue
                try:
                    v = int(s)
                except ValueError:
                    raise ValueError(f"{f}: не число")
                row[idx[f]] = str(v)

    def save_changes(self):
        if game_running():
            self.state_lbl.configure(text="закрой игру — она перезапишет сейв при выходе", fg=DANGER)
            return
        try:
            if abs(os.path.getmtime(self.save_path) - self.mtime) > 0.001:
                self.state_lbl.configure(text="сейв изменился — нажми «Обновить» и заполни заново", fg=DANGER)
                return
            self.collect_changes()
            bk = backup_save(self.save_path)
            self.mtime = time.time() + 1
            write_save(self.save_path, self.data)
            self.mtime = os.path.getmtime(self.save_path)
            self.dirty = False
            self.update_dirty_label()
            self.state_lbl.configure(text=f"записано. бэкап: {os.path.basename(bk)}", fg=ACCENT)
            self.status_cb(f"Сейв записан: {os.path.basename(bk)}", ACCENT)
        except Exception as e:
            self.state_lbl.configure(text=f"не записал: {e}", fg=DANGER)

    def rollback(self):
        backups = sorted(glob.glob(os.path.join(SAVE_DIR, "backup_*.ibm")), key=os.path.getmtime)
        if not backups:
            self.state_lbl.configure(text="бэкапов нет", fg=DANGER)
            return
        if game_running():
            self.state_lbl.configure(text="закрой игру перед откатом", fg=DANGER)
            return
        src = backups[-1]
        try:
            backup_save(self.save_path)
            shutil.copy2(src, self.save_path)
            self.reload()
            self.state_lbl.configure(text=f"откат из {os.path.basename(src)}", fg=ACCENT)
        except Exception as e:
            self.state_lbl.configure(text=f"откат не удался: {e}", fg=DANGER)


def enable_dpi():
    """Без этого Windows растягивает окно как картинку: координаты и шрифты
    расходятся, а правый край уезжает за экран."""
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
        return
    except Exception:
        pass
    try:
        ctypes.windll.user32.SetProcessDPIAware()
    except Exception:
        pass


def main():
    enable_dpi()
    save = newest_save()
    if not save:
        root = tk.Tk()
        root.withdraw()
        messagebox.showerror("IBM 26", f"Не нашёл сейв в:\n{SAVE_DIR}")
        return
    root = tk.Tk()
    root.withdraw()
    try:
        team_id, roster, bench = find_roster(save)
    except Exception as e:
        messagebox.showerror("IBM 26", f"Не смог прочитать сейв:\n{e}")
        return
    root.deiconify()
    app = App(root, team_id, roster, bench, save)
    if "--tab" in sys.argv:
        if sys.argv[sys.argv.index("--tab") + 1] == "manager":
            app.switch("manager")
    root.mainloop()


if __name__ == "__main__":
    main()
