DEEPVEIN   /   176 UI ICONS

Extract the entire folder. Open Browse.html in a browser to search by
name or ID, filter by category, and test each size against parchment,
dark cave or checkerboard backgrounds. Choose a number below an icon to
open its transparent PNG. Preview.png shows the full set in atlas order.

Files
  png/<size>/<category>/<id>.png   Individual icons in five sizes
  atlas/ui_<size>.png              A sheet for each icon size
  icons.json                       File paths, rectangles, UVs and hotspots
  icons.csv                        IDs, paths, cell coordinates and UVs

Each sheet has 16 columns and 11 rows. The cell size includes the margin.
  16 px        256 x 176
  32 px        512 x 352
  64 px       1024 x 704
 128 px       2048 x 1408
 256 px       4096 x 2816

Rendering
Coordinates start at the top left. Rectangles use x, y, width, height.
UVs use normalized left, top, right, bottom. For ImGui, use the first pair
as uv0 and the second pair as uv1. Draw the full square. Use straight
alpha blending with SRC_ALPHA and INV_SRC_ALPHA for RGB. Choose the
sheet closest to the intended display size. Use clamp addressing and
avoid mipmaps that mix adjacent tiles. Cursor hotspots use a 256 px grid.
Multiply both hotspot coordinates by the displayed icon size / 256.

Updating from 160 icons
The first 160 IDs, indices and grid positions are unchanged. Ground Slam has updated art in every size. The extra row changes
the normalized vertical coordinates, so use the new metadata with these
sheets. The same UVs work with all five new sheets.

Coverage
The package has 15 weapons, 15 corresponding skills, 4 classes, 4 class
skills, 5 elements, 14 equipment tiers, and the 11 bag materials and
items. It also includes controls, menus, stats, markers and cursor states.

The notes identify 12 of the 22 level-up cards by name. See cards for
those, including Focus, Leech and Motherlode. The 10 optional illustrations
in effects are suggestions for the remaining slots. Their IDs describe
the artwork. Assign them according to your own CardData.h entries.
The three rarity badges are numbered from the lowest tier to the highest.

