/* The extra heroes' voices (hero_voice.c): the hero's efforts, cries and select line from other characters' sounds. */
#ifndef LOTR_HERO_VOICE_H
#define LOTR_HERO_VOICE_H

/* after a sound bank and its table are loaded: level != 0 = a level's (the voice of the extra hero playing is set up), 0 = the
   menus' (none) */
void hero_voice_bank(int level);
/* extra hero k's line on the character select, as he is shown (0) or chosen (1): the sound id to play and the pitch (octaves)
   to play it at; -1 = none */
int hero_voice_line(int k, int chosen, float *pitch);

#endif
