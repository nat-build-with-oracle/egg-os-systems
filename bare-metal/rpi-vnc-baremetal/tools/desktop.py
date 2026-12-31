"""A small desktop for the test computer: a window to type in, one to draw in, and a clock.   desktop.py SECONDS-FROM-UTC
It opens no file and runs no command: whoever can see the Pi's screen can use it."""
import sys, time, tkinter as tk

root = tk.Tk()
root.withdraw()


def window(title, place):
    w = tk.Toplevel(root)
    w.title(title)
    w.geometry(place)
    w.protocol("WM_DELETE_WINDOW", lambda: None)               # stays, whatever is clicked
    return w


paint = window("Paint: hold the left button and move", "540x420+680+50")
colors = ["#111111", "#d62828", "#2a9d3f", "#1f5fd6", "#f08c00"]
canvas = tk.Canvas(paint, bg="white", highlightthickness=0, cursor="pencil")
bar = tk.Frame(paint)
bar.pack(side="bottom", fill="x")
canvas.pack(fill="both", expand=True)
pen = {"color": colors[3], "at": None}
for c in colors:
    tk.Button(bar, bg=c, activebackground=c, width=3, command=lambda c=c: pen.update(color=c)).pack(side="left", padx=4, pady=6)
tk.Button(bar, text="Clear", font=("DejaVu Sans", 12), command=lambda: canvas.delete("all")).pack(side="right", padx=8, pady=6)


def draw(e):
    if pen["at"]:
        canvas.create_line(*pen["at"], e.x, e.y, width=5, fill=pen["color"], capstyle="round")
    pen["at"] = (e.x, e.y)


canvas.bind("<Button-1>", lambda e: pen.update(at=(e.x, e.y)))
canvas.bind("<B1-Motion>", draw)
canvas.bind("<ButtonRelease-1>", lambda e: pen.update(at=None))

clock = window("Clock", "330x120+60+500")
face = tk.Label(clock, font=("DejaVu Sans", 40, "bold"))
face.pack(expand=True)


def tick():
    face["text"] = time.strftime("%H:%M:%S", time.gmtime(time.time() + int(sys.argv[1])))
    root.after(200, tick)


notes = window("Notes", "560x360+60+50")
text = tk.Text(notes, font=("Loma", 20), wrap="word", padx=14, pady=10)
text.pack(fill="both", expand=True)
text.insert("1.0", "Type here.\n\nThis is the desktop of the test computer.\nThe Raspberry Pi only shows it, over VNC.\n\n")
notes.after(500, text.focus_force)
tick()
root.mainloop()
