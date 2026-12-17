"""Local desktop console for one operator-managed registry at a time."""
import argparse
import sqlite3
import sys
import tkinter as tk
from contextlib import closing
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

# Isolated Python (-I) omits the script directory.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import manage

BG, CARD, LINE = "#101820", "#192632", "#304353"
INK, MUTED, GOLD, GREEN = "#f4f1e9", "#adc1cd", "#f0bf74", "#81dfbf"
ERRORS = (OSError, sqlite3.Error, ValueError, RecursionError)


def transact(path, command="snapshot", *, package=None, key=None, expected=None):
    # A missing registry must never silently become an empty instance.
    with closing(sqlite3.connect(path.as_uri() + "?mode=rw", uri=True, timeout=1)) as db, db:
        if command == "update":
            manage.require(package["id"] == key, "Choose an update for the selected plugin.")
        result = manage.apply(db, command, package, key, expected=expected)
        return result if command == "snapshot" else manage.snapshot(db)


def label(parent, text="", color=INK, size=10, bold=False, **options):
    return tk.Label(parent, text=text, fg=color, bg=parent["bg"], anchor="w",
                    font=("Segoe UI", size, "bold" if bold else "normal"), **options)


def button(parent, text, callback, color=INK, bg=LINE):
    return tk.Button(parent, text=text, command=callback, fg=color, bg=bg, relief="flat",
                     activebackground=GOLD, activeforeground=BG, disabledforeground="#83949f",
                     font=("Segoe UI", 10, "bold"), cursor="hand2", padx=12, pady=6,
                     highlightthickness=1, highlightcolor=GOLD, borderwidth=0)


class Panel:
    def __init__(self, window):
        self.window = window
        self.path = None
        self.rows = {}
        window.title("Broken Sky  |  Instance plugins")
        window.configure(bg=BG)
        window.geometry("990x610")
        window.minsize(890, 570)
        window.columnconfigure(0, weight=1)
        window.rowconfigure(3, weight=1)
        header = tk.Frame(window, bg=BG)
        header.grid(row=0, column=0, sticky="ew", padx=26, pady=(20, 0))
        label(header, "BROKEN SKY    /    SERVER ADMINISTRATION", GOLD, 9, True).pack(side="left")
        label(header, f"PLUGIN API    {manage.API}", MUTED, 9, True).pack(side="right")
        bar = tk.Frame(window, bg=BG)
        bar.grid(row=1, column=0, sticky="ew", padx=26, pady=(5, 12))
        label(bar, "Instance plugins", INK, 22, True).pack(side="left")
        for text, fn in (("New registry", lambda: self.choose(True)), ("Open registry", self.choose)):
            button(bar, text, fn).pack(side="right", padx=(8, 0))
        self.location = label(window, "Open an existing registry or create one in a private folder.",
                              MUTED, wraplength=825, justify="left")
        self.location.grid(row=2, column=0, sticky="ew", padx=26, pady=(0, 18))
        content = tk.Frame(window, bg=BG)
        content.grid(row=3, column=0, sticky="nsew", padx=26)
        content.columnconfigure(0, weight=1)
        content.rowconfigure(0, weight=1)
        left = tk.Frame(content, bg=CARD, padx=16, pady=16)
        left.grid(row=0, column=0, sticky="nsew")
        left.columnconfigure(0, weight=1)
        left.rowconfigure(1, weight=1)
        tools = tk.Frame(left, bg=CARD)
        tools.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        self.count = label(tools, color=INK, size=12, bold=True)
        self.count.pack(side="left")
        self.install = button(tools, "+ Install JSON", lambda: self.change("install"), BG, GOLD)
        self.install.pack(side="right")
        self.refresh = button(tools, "Refresh", self.reload)
        self.refresh.pack(side="right", padx=8)
        style = ttk.Style(window)
        style.theme_use("clam")
        style.configure("Treeview", background=CARD, fieldbackground=CARD, foreground=INK,
                        bordercolor=LINE, lightcolor=LINE, darkcolor=LINE,
                        borderwidth=0, rowheight=40, font=("Segoe UI", 10))
        style.configure("Vertical.TScrollbar", background=LINE, troughcolor=BG, arrowcolor=MUTED,
                        bordercolor=CARD, lightcolor=LINE, darkcolor=LINE)
        style.configure("Treeview.Heading", foreground=MUTED, background=BG, relief="flat",
                        font=("Segoe UI", 9, "bold"), padding=8)
        style.map("Treeview", background=[("selected", LINE)], foreground=[("selected", INK)])
        self.table = ttk.Treeview(left, columns=("Plugin", "Version", "Next start"),
                                  show="headings", selectmode="browse", height=4)
        for name, width in zip(self.table["columns"], (200, 95, 105)):
            self.table.heading(name, text=name.upper(), anchor="w")
            self.table.column(name, width=width, minwidth=64, stretch=name == "Plugin")
        self.table.tag_configure("active", foreground=GREEN)
        self.table.grid(row=1, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(left, command=self.table.yview)
        scroll.grid(row=1, column=1, sticky="ns")
        self.table.configure(yscrollcommand=scroll.set)
        self.table.bind("<<TreeviewSelect>>", lambda _: self.details())
        right = tk.Frame(content, bg=CARD, width=350, padx=18, pady=16)
        right.grid(row=0, column=1, sticky="nsew", padx=(14, 0))
        right.grid_propagate(False)
        right.columnconfigure(0, weight=1)
        right.rowconfigure(3, weight=1)
        label(right, "QUEST TRACKER", GOLD, 9, True).grid(sticky="ew")
        self.title = label(right, size=13, bold=True, wraplength=308, justify="left")
        self.title.grid(sticky="ew", pady=(6, 2))
        self.info = label(right, color=MUTED, wraplength=305, justify="left")
        self.info.grid(sticky="ew", pady=(0, 10))
        self.settings = label(right, color=GREEN, bold=True, justify="left", wraplength=305)
        self.settings.grid(sticky="new")
        self.actions = {}
        for name in ("enable", "update", "rollback", "uninstall"):
            control = button(right, name.title(), lambda n=name: self.change(n),
                             "#ffb6ab" if name == "uninstall" else INK)
            control.grid(sticky="ew", pady=(5, 0))
            self.actions[name] = control
        self.status = label(window, color=GREEN, bold=True)
        self.status.grid(row=4, column=0, sticky="ew", padx=26, pady=(16, 3))
        label(window, "Changes are saved locally. Refresh the host environment before the next start.",
              MUTED).grid(row=5, column=0, sticky="ew", padx=26, pady=(0, 18))
        self.draw()

    def choose(self, create=False):
        dialog = filedialog.asksaveasfilename if create else filedialog.askopenfilename
        name = dialog(parent=self.window, title="New registry" if create else "Open registry",
                      defaultextension=".sqlite", filetypes=[("Plugin registry", "*.sqlite *.db")])
        if name:
            self.open(Path(name), create)

    def open(self, path, create=False):
        try:
            path = path.resolve()
            if create:
                with path.open("xb"):
                    pass
            elif path.stat().st_size == 0:
                raise ValueError("Empty file. Create a new registry instead.")
            rows = transact(path)
        except ERRORS as error:
            messagebox.showerror("Could not open registry", str(error), parent=self.window)
            return
        self.path, self.rows = path, rows
        self.location.config(text=str(path))
        self.draw()

    def reload(self):
        if self.path:
            self.open(self.path)

    def key(self):
        selected = self.table.selection()
        return selected[0] if selected else None

    def draw(self, select=None, note=""):
        self.table.delete(*self.table.get_children())
        for key, (enabled, package, _) in self.rows.items():
            self.table.insert("", "end", iid=key, values=(key, package["version"],
                              "Enabled" if enabled else "Disabled"), tags=("active" if enabled else "off",))
        if self.rows:
            key = select if select in self.rows else next(iter(self.rows))
            self.table.selection_set(key)
            self.table.see(key)
        self.count.config(text=f"Installed   {len(self.rows)}")
        for control in (self.install, self.refresh):
            control.config(state="normal" if self.path else "disabled")
        self.status.config(text=note or ("Registry ready" if self.path else "No instance selected"))
        self.details()

    def details(self):
        key = self.key()
        enabled, package, old = self.rows.get(key, (False, None, None))
        self.title.config(text=key or "No plugin selected")
        self.info.config(text=f"{package['author']}   /   v{package['version']}" if package else
                         "Select a package to review its settings." if self.rows else
                         "Install a reviewed JSON file to get started.")
        settings = package["settings"] if package else {}
        self.settings.config(text=(f"Quest limit   {settings['max_quests']}     •     Gap   {settings['gap']}"
                                   if settings else ""))
        for control in self.actions.values():
            control.config(state="normal" if key else "disabled")
        self.actions["enable"].config(text="Disable" if enabled else "Enable")
        self.actions["update"].config(text="Update from JSON")
        self.actions["rollback"].config(text=f"Restore v{old['version']}" if old else "No previous version",
                                        state="normal" if old else "disabled")
        # Leave room for long author names and IDs at the current display scale.
        self.window.update_idletasks()
        details = self.title.master
        needed = sum(child.winfo_reqheight() for child in details.winfo_children()) + 85
        self.window.minsize(890, max(570, needed + self.window.winfo_height() - details.winfo_height()))

    def change(self, command):
        key = self.key()
        if not self.path or (not key and command != "install"):
            return
        package = None
        try:
            if command in ("install", "update"):
                filename = filedialog.askopenfilename(parent=self.window, title="Review plugin package",
                                                      filetypes=[("Plugin manifest", "*.json")])
                if not filename:
                    return
                package = manage.read_package(Path(filename))
                if command == "update":
                    manage.require(package["id"] == key, "Choose an update for the selected plugin.")
                key = package["id"]
                info = package["settings"]
                prompt = (f"{command.title()} {key} v{package['version']}?\n\n"
                          f"Author: {package['author']}\nQuest limit: {info['max_quests']}\nGap: {info['gap']}")
            elif command == "uninstall":
                prompt = f"Uninstall {key} and delete its saved versions?\n\nCharacter saves are unaffected."
            elif command == "rollback":
                prompt = f"Restore {key} to v{self.rows[key][2]['version']} and discard the current version?"
            else:
                command = "disable" if self.rows[key][0] else "enable"
                prompt = None
            if prompt and not messagebox.askokcancel("Confirm change", prompt, parent=self.window,
                                                      default=messagebox.CANCEL):
                return
            self.rows = transact(self.path, command, key=key, package=package, expected=self.rows)
        except ERRORS as error:
            messagebox.showerror("Change not saved", str(error), parent=self.window)
            return
        self.draw(key, f"Saved   /   {command.title()}   /   {key}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--db", type=Path, help="existing private registry")
    args = parser.parse_args()
    window = tk.Tk()
    panel = Panel(window)
    if args.db:
        panel.open(args.db)
    window.mainloop()


if __name__ == "__main__":
    main()
