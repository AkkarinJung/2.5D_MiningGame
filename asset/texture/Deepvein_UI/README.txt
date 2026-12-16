DEEPVEIN   /   160 UI icons

Extract the ZIP before opening Browse.html. Use Ctrl+F to find a name.
Switch between parchment and cave backgrounds or preview the icons at
24, 40 and 64 pixels. The links under each icon open the individual files.
Preview.png shows the atlas in row order.

Files
  png/256 and png/64   Transparent RGBA icons, grouped by category
  atlas/ui_128.png     2048 x 1280, 16 columns by 10 rows
  atlas/ui_32.png       512 x 320, 16 columns by 10 rows
  icons.json            IDs, file paths, rectangles, UVs and cursor hotspots
  icons.csv             The same atlas locations in a spreadsheet-friendly form

Drawing
  Use straight alpha with SRC_ALPHA and INV_SRC_ALPHA for RGB.
  Each cell includes a transparent inset. Keep the full square when drawing.
  Rectangles use x, y, width, height from the top left. UVs are normalized.
  Both atlases have the same layout. Use the 32 px atlas for compact HUDs.
  For ImGui, pass the first two UV numbers as uv0 and the last two as uv1.
  Cursor hotspots are in 256 px space. Multiply by display size / 256.

Coverage
  The weapon and weapon skill folders follow the crafting guide's 15 rows.
  The four class skills are in class_skills. Old Lantern is the base lamp.
  Starter Pick and Starter Armor depict the tier-zero gear slots.
  The cards folder covers the nine active card names found in the supplied
  notes. Those notes mention 22 cards but do not list every card name.
  Other generic effects can be assigned from stats and status.
  The four original concepts are redrawn in the same style in row six.
  This archive contains art assets only. No game files are changed.
