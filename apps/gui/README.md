# apps/gui: the window

The program `vulcano-gui`, made with Qt. How it should look and behave is in [docs/plan/UI.md](../../docs/plan/UI.md), and what works now in
[docs/M3-STATUS.md](../../docs/M3-STATUS.md).

**The window has no modelling code.** It makes commands, sends them to a `Session`, and shows the result.

| File | What is in it |
|---|---|
| [main.cpp](main.cpp) | Starts the program |
| [window.hpp](window.hpp), [window.cpp](window.cpp) | `Window`: toolbar, model tree, status line, menus, keys. Connects all other parts |
| [viewport.hpp](viewport.hpp), [viewport.cpp](viewport.cpp) | `Viewport`: the 3D view as a part of the window. Turns movements of the mouse into calls of `render::View` |
| [panel.hpp](panel.hpp), [panel.cpp](panel.cpp) | `Panel`: the form on the right. It is built from the command table, so new commands get one by themselves |
| [work.hpp](work.hpp), [work.cpp](work.cpp) | `Work`: owns the part, and does everything slow in a second thread. Also saves, exports and recovers |
| [start_page.hpp](start_page.hpp), [start_page.cpp](start_page.cpp) | `StartPage`: new, open, recent files, examples |
| [look.hpp](look.hpp), [look.cpp](look.cpp) | Colours for light and dark, and the icons, which are drawn by code |
| [heat_panel.hpp](heat_panel.hpp), [heat_panel.cpp](heat_panel.cpp) | `HeatPanel`: the heatmaps at the bottom. Made when somebody opens them, not before |
| [measure.cpp](measure.cpp) | `vulcano-gui --measure`: measures speed and memory in the real window, for `scripts/bench.py` |

The 3D view itself is in [src/render/view.cpp](../../src/render/view.cpp), because it uses OCCT.

## Two threads

| Thread | What it does |
|---|---|
| Window | Drawing, mouse, keyboard. Must never wait for a calculation |
| Worker | Everything that touches the `Session`. One job after the other |

The window calls a function of `Work`, such as `run()`, and gives it a function to call when it is done. `Worker` does the job and hands the
answer back to the window's thread. The answer contains a `Snapshot`: a finished copy of the part with its triangles, which nobody changes any
more. So the two never use the same data at the same time.

`preview()` runs a command on a copy of the part. If you type quickly, only the newest preview is shown, and the others are dropped.

## A tool from start to end

1. A click on "Fillet" calls `Window::start_tool()`. It opens the panel with `starting_values()`, so that a preview appears at once.
2. Clicking edges calls `Window::picked()`, which passes them to `Panel::set_picked()`.
3. Every change in the panel calls `Window::preview()`.
4. "OK" or Enter calls `Window::confirm()`. If the session refuses the command, the panel stays open and shows why.
5. "Cancel" or Esc calls `Window::cancel()`, and the model looks as before.

## How speed is measured

- `Viewport` notes when the mouse moved, and counts the time when the picture is finished. Everything else goes through `Window::answered()`,
  which waits until all that has to be painted is painted.
- Times on the screen contain the wait for its next picture, 13 ms on a screen with 75 pictures a second. Benchmarks therefore use
  `Viewport::time_picture()`, which draws without showing.
- While the heatmaps are closed, nothing is added up for them.

## Work that was not saved

Every open part has a journal `recovery-....jsonl` in the settings folder, and beside it a `.lock` file that shows that it is in use. At the
start, `Work::find_lost()` looks for journals whose program is gone.

## Tests

`tests/gui_test.cpp` drives the real window with mouse and keyboard. With `VULCANO_PICTURES=<folder>` it keeps pictures of what it saw. Look at
them after changing something visible.
