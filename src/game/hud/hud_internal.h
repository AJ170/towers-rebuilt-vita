/* ClHud's own helpers, shared by hud.c and hud_elements.c. */
#ifndef LOTR_HUD_INTERNAL_H
#define LOTR_HUD_INTERNAL_H

#include "hud.h"

#define HUD_RECORDS 160
extern HudControl hud_rec[HUD_RECORDS];

HudControl *R(int e, int i);                    /* record i of element e */
static inline void alpha(HudControl *r, int a) { r->argb = (r->argb & 0x00ffffffu) | (uint32_t)(uint8_t)a << 24; }

int32_t hud_ftol(double v);                     /* __ftol 0xff7bc */
void hud_itoa(uint16_t *dst, int v);            /* 0xC91A0: "%ld" as UTF-16 */
void hud_update_meter(int cur, int last, int max, int width, HudControl *r);           /* 0xCBA90 */
void hud_update_reverse_meter(int cur, int last, int max, int width, HudControl *r);   /* 0xCBCD0 */
uint32_t hud_ability_string(int ability, int column);   /* saAbilityStringMap 0x1babe4 */
int hud_bard_draws_player_hud(void);            /* ClBard::drawPlayerHud 0x175b0 */

void hud_update_aux(int i, uint8_t shifted, float dt);  /* 0xCD650 */
void hud_update_17top(float dt);                /* 0xCE110 */
void hud_update_villagers(float dt);            /* 0xCE330 */
void hud_update_controller(float dt);           /* 0xCE470 */
void hud_update_orc_health(float dt);           /* 0xCE770 */
void hud_update_boss(int e, float dt);          /* 0xCED00 0xCEE90 0xCE810 0xCE9C0 0xCF020 0xCEB50 */
void hud_update_orthanc(float dt);              /* 0xCF1B0 */
uint8_t hud_data_take_shifted(void);            /* getAuxShifted 0xD34B0 */
int hud_data_aux_hp(int i);                     /* 0xD3010 */
int hud_data_aux_max(int i);                    /* 0xD3080 */
const char *hud_data_aux_name(int i);           /* 0xD2FA0 */

#endif
