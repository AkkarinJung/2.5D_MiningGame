# Lantern Depths

A pixel-art bestiary of 10 dungeon monsters. All artwork uses transparent 32 × 32 pixel cells.
Each monster has one front or three-quarter view, four idle frames and four attack frames.

## Import the sprites

- The combined PNG atlas is 256 × 320 pixels. Each row contains one monster.
- In each atlas row, columns 1–4 are idle and columns 5–8 are attack.
- Individual 128 × 64 PNG sheets put idle on the first row and attack on the second row.
- The atlas JSON records frame rectangles and individual frame durations in milliseconds.
- Use the frames directory if you want pre-sliced, individual 32 × 32 PNGs.
- For a steady floor anchor, use the shared origin of x=16, y=28 in every cell. The flying and floating creatures sit above that point.
- Use nearest-neighbor filtering to preserve the pixel edges when scaling.
- Aseprite files have named idle and attack tags plus separate Monster and Effects layers. Hide Effects to export clean body animation.
- Loop idle. Play attack once. The second attack frame is the strike or release pose.

## Roster

- Brine Slime · Brine spit
- Gutter Bat · Echo shriek
- Wick Wisp · Ember cast
- Sporecap · Spore burst
- Lockjaw · Snap bite
- Bellbone · Bell swing
- Grout Golem · Stone slam
- Tangle Spider · Web shot
- Ragbound · Ink bolt
- Rust Beetle · Horn rush
