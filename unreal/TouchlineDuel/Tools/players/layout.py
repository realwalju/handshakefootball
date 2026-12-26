"""Where everything sits in the kit texture, in cm of cloth. Shared by the meshes, the textures and the material."""

ATLAS = 192.0

SHIRT_FRONT, SHIRT_BACK, SLEEVE_L, SLEEVE_R, SHORTS_L, SHORTS_R, SOCK_L, SOCK_R, BOOT_L, BOOT_R, GLOVE_L, GLOVE_R, COLLAR = range(13)

# The atlas place of each panel's own zero point.
PLACE = {SHIRT_FRONT: (28.0, 2.5), SHIRT_BACK: (82.0, 2.5), SLEEVE_L: (130.0, 12.0), SLEEVE_R: (170.0, 12.0),
         SHORTS_L: (37.0, 169.0), SHORTS_R: (109.0, 169.0), SOCK_L: (20.0, 164.5), SOCK_R: (58.0, 164.5),
         BOOT_L: (79.0, 120.0), BOOT_R: (138.0, 120.0), GLOVE_L: (152.5, 125.0), GLOVE_R: (178.0, 125.0), COLLAR: (33.0, 164.0)}

# Left, top, right and bottom of each panel's space in the atlas.
BOX = {SHIRT_FRONT: (1, 1, 55, 68), SHIRT_BACK: (55, 1, 109, 68), SLEEVE_L: (109, 1, 150, 68), SLEEVE_R: (150, 1, 191, 68),
       SHORTS_L: (1, 69, 73, 114), SHORTS_R: (73, 69, 145, 114), SOCK_L: (1, 115, 39, 162), SOCK_R: (39, 115, 77, 162),
       BOOT_L: (78, 115, 108, 155), BOOT_R: (108, 115, 139, 155), GLOVE_L: (140, 115, 165, 160), GLOVE_R: (165, 115, 191, 160),
       COLLAR: (1, 163, 70, 170)}

# Glyph sheet: 8 by 8 cells, first the letters, then the digits, then the two crests (outline and emblem).
GLYPHS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
GLYPH_CELLS = 8
CREST_CORAL, CREST_SKY = 40, 42
WIDE, NARROW = {"M": 1.22, "W": 1.28}, {"I": 0.42, "1": 0.7}
SPREAD = 0.09  # how far the distance field reaches from a glyph's edge, in cells
