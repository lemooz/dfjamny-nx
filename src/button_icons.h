/*
 * button_icons.h -- Runtime visual button icon swapping (A<->B, X<->Y) and
 * Nintendo Switch L/R shoulder icon substitution for Def Jam: Fight for NY.
 *
 * Zero copyrighted artwork is embedded in the binary: original Xbox face-button
 * textures are loaded at startup from the user's own game dump
 * (screens/screens.viv and assets/misc.viv) and matched by FNV-1a 64-bit hash
 * when uploaded through nv2a_dk.c.
 */
#ifndef DEFJAM_BUTTON_ICONS_H
#define DEFJAM_BUTTON_ICONS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize icon lookup table from the user's game directory
 * (e.g. "sdmc:/switch/defjamx_re/game"). Safe to call once at GPU init. */
void defjam_button_icons_init(const char *game_root);

/* Returns a generation counter reflecting the current swap_ab / swap_xy state.
 * When this changes, nv2a_dk evicts cached 32x32 textures so icons swap live. */
uint32_t defjam_button_icons_generation(void);

/* Look up a 32x32 NV2A texture upload (color 0x0F=DXT5, 0x0E=DXT3, 0x0B=PAL8).
 * Returns a pointer to a 32x32 RGBA8 (4096-byte) replacement image if this
 * texture is a swapped face button or an Xbox L/R icon replaced with Switch L/R,
 * or NULL if the texture should be uploaded unmodified. */
const uint8_t *defjam_button_icons_lookup(uint32_t color,
                                          const uint8_t *raw_data,
                                          const uint8_t *pal_bgra);

#ifdef __cplusplus
}
#endif

#endif /* DEFJAM_BUTTON_ICONS_H */
