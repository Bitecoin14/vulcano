# src/render: pictures

There are two ways to draw a model, for two purposes:

| File | What is in it |
|---|---|
| [render.hpp](render.hpp), [render.cpp](render.cpp) | `draw()`: a picture calculated by the processor. Needs no window and no graphics card, and looks the same on every computer. For AI programs, `vulcano render`, and the small picture in every file |
| [png.cpp](png.cpp) | `png()`: writes the picture as a PNG file. Declared in `render.hpp` |
| [view.hpp](view.hpp), [view.cpp](view.cpp) | `View`: the 3D view of the window, drawn by the graphics card with OCCT. Turning, zooming, lighting up and selecting. Only built with the window |

## How `draw()` works

1. Turns the triangles so that the view direction points into the picture, and chooses the size so that everything fits.
2. Draws every triangle at twice the size, and remembers for every point what is nearest to the viewer.
3. Adds the edges, dimension lines and axes.
4. Makes the picture half as large, which smooths the lines.
5. Writes the texts and the numbers of the faces. A number goes where its face has the most room, or beside it if the face is too small.

`Drawn::seen` says which face is visible at every point. The tests compare this with rays they calculate themselves.

## How `View` works

- `Ready` holds a body with its triangles. Making it can take a while, so the window does it in its second thread. Showing it is quick.
- `show(visible, selectable)` can show other bodies than those that can be clicked. A preview needs this: you see the new shape, but still
  pick edges of the old one.
- `set_overlay()` draws lines and small pictures (`Sign`) over the model, for sketches. The model itself is not drawn again: `draw()` keeps a
  picture of it and only renews what lies on top.
- `set_section()` cuts all bodies open and fills the cut. Each body has the cutting plane, not the view, so the cube stays whole.
- All functions except those of `Ready` belong to the thread of the window.

Tests: `tests/pictures_test.cpp` and `tests/gui_test.cpp`. The overlay and the section are tested by `prototypes/window_layer`.
