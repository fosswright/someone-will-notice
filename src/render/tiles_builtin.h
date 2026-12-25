#ifndef TW_RENDER_TILES_BUILTIN_H
#define TW_RENDER_TILES_BUILTIN_H

#include <stdint.h>

/* Scene glyphs for the design gate: 8x8, one bit per pixel,
 * 8 bytes each, MSB is the LEFTMOST pixel -- the same convention as the font.
 *
 * These are NOT the placeholder set from tools/png2bin.py. That set is numbered
 * debug tiles and proves the ASSET PIPELINE; it cannot answer whether a screen
 * of tiles reads as a place, because a grid of hex digits reads as a grid of hex
 * digits. The gate needs a wall, a floor, a mined-out wall, a pawn and a
 * designated tile, so those are authored here. Both are exercised: Y toggles
 * between this scene and the loaded tiles.bin atlas.
 *
 * Bitmasks are code, not art. Real art
 * replaces these without touching the blitter -- that is the point of proving
 * the pipeline with placeholders first.
 *
 * ORE IS A GLYPH RATHER THAN A PALETTE CHANGE, and that is a design decision
 * rather than an implementation preference. Recolouring is free, and the
 * renderer already spent it when this was written -- designation was then a
 * palette change (the wash; since retired in favour of badges).
 * A stockpile is a designation that sits ON TILES HOLDING ORE -- so a
 * colour-coded pile and a designated tile would collide on exactly the tiles
 * where both matter most, and the collision would arrive later as a rework. A bottom-heavy mound is deliberately unlike RUBBLE's mid-cell
 * scatter and FLOOR's isolated specks: the three have to be separable at 16x16
 * on a 3.5" panel, which is the only place that question can be answered. */

#define TILE_WALL       0u
#define TILE_FLOOR      1u
#define TILE_RUBBLE     2u
#define TILE_PAWN       3u
#define TILE_DESIGNATE  4u
#define TILE_VEIN       5u
#define TILE_SOLID      6u
#define TILE_EMPTY      7u
#define TILE_ORE        8u
/* The tile the leader would act on. FOUR CORNER BRACKETS, and the
 * shape is chosen to be unlike TILE_DESIGNATE rather than merely different --
 * the cursor is only a menu tool, so a reticle that reads as "the
 * cursor" would conflate two things that are deliberately separate.
 * Appended LAST with a new name, so no existing TILE_* index moves. */
#define TILE_TARGET     9u
#define TILE_COUNT 10u

static const uint8_t TILES_BUILTIN[TILE_COUNT][8] = {
    /* WALL      */ { 0xFF, 0xFF, 0xEE, 0xFF, 0xFF, 0xBB, 0xFF, 0xFF },
    /* ########/########/###.###./########/########/#.###.##/########/######## */
    /* FLOOR     */ { 0x00, 0x20, 0x00, 0x02, 0x00, 0x40, 0x00, 0x08 },
    /* ......../..#...../......../......#./......../.#....../......../....#... */
    /* RUBBLE    */ { 0x00, 0x66, 0x66, 0x00, 0x33, 0x33, 0x00, 0x00 },
    /* ......../.##..##./.##..##./......../..##..##/..##..##/......../........ */
    /* PAWN      */ { 0x18, 0x18, 0x3C, 0x5A, 0x18, 0x18, 0x24, 0x42 },
    /* ...##.../...##.../..####../.#.##.#./...##.../...##.../..#..#../.#....#. */
    /* DESIGNATE */ { 0xE7, 0x81, 0x00, 0x00, 0x00, 0x00, 0x81, 0xE7 },
    /* ###..###/#......#/......../......../......../......../#......#/###..### */
    /* VEIN      */ { 0xFF, 0xFF, 0xE7, 0xC3, 0xC3, 0xE7, 0xFF, 0xFF },
    /* ########/########/###..###/##....##/##....##/###..###/########/######## */
    /* SOLID     */ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
    /* ########/########/########/########/########/########/########/######## */
    /* EMPTY     */ { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
    /* ......../......../......../......../......../......../......../........ */
    /* ORE       */ { 0x00, 0x00, 0x00, 0x18, 0x3C, 0x3C, 0x7E, 0xFF },
    /* ......../......../......../...##.../..####../..####../.######/######## */
    /* TARGET    */ { 0xC3, 0x81, 0x00, 0x00, 0x00, 0x00, 0x81, 0xC3 },
    /* ##....##/#......#/......../......../......../......../#......#/##....## */
};

#endif /* TW_RENDER_TILES_BUILTIN_H */
