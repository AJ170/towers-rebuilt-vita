/* The game in another language: its texts (menus, hints, upgrades, every subtitle) from lang/<code>.txt in the data folder
 * (tools/lang_files.py), its spoken lines from the Xbox disc, which has them in German, French, Spanish and Italian beside the English
 * ones (the streams "DE_...", "FR_...", "ES_...", "IT_..."). The films speak English only. */
#ifndef LOTR_LANG_H
#define LOTR_LANG_H

#include <stdint.h>

#define LANGS 48                                /* at most; 0 English */
int lang_find(void);                            /* which have their file: how many may be chosen, English too (1: no choice) */
const char *lang_name(int i);                   /* the i-th of them: its own name when its letters can be drawn now, else in English (UTF-8) */
const char *lang_code(int i);                   /* "en", "de" ... */
void lang_choose(int i);
int lang_chosen(void);
/* a text of the game's in the language chosen; as it is when there is none. The answer stays valid. */
const uint16_t *lang_text(const uint16_t *english);
/* one of the port's own words (UTF-8) */
const char *lang_word(const char *english);

#endif
