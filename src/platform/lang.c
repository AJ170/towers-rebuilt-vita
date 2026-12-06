/* see lang.h */
#include "lang.h"

#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t key; const uint16_t *text; } Entry;
static struct { const char *code, *name, *voice; Entry *e; int n; } L[LANGS] = {
    { "en", "English", "", NULL, 0 }, { "de", "Deutsch", "DE_", NULL, 0 }, { "fr", "Fran\xc3\xa7" "ais", "FR_", NULL, 0 },
    { "es", "Espa\xc3\xb1ol", "ES_", NULL, 0 }, { "it", "Italiano", "IT_", NULL, 0 },
};
static int have[LANGS] = { 0 }, nhave = 1, now;     /* now: of L */

/* the port's own words, as L */
static const char *const words[][LANGS] = {
    { "Extras:", "Extras:", "Extras :", "Extras:", "Extra:" },
    { "Cheats", "Cheats", "Triches", "Trucos", "Trucchi" },
    { "Characters", "Figuren", "Personnages", "Personajes", "Personaggi" },
    { "Survival", "\xc3\x9c" "berleben", "Survie", "Oleadas", "Ondate" },
    { "Frame Rate:", "Bildrate:", "Images/s :", "Im\xc3\xa1genes/s:", "Fotogrammi:" },
    { "Auto", "Auto", "Auto", "Auto", "Auto" },
    { "Controls", "Steuerung", "Commandes", "Controles", "Comandi" },
    { "Speed attack", "Schneller Angriff", "Attaque rapide", "Ataque r\xc3\xa1pido", "Attacco rapido" },
    { "Fierce attack", "Wuchtiger Angriff", "Attaque puissante", "Ataque fuerte", "Attacco potente" },
    { "Knockback", "Zur\xc3\xbc" "ckstossen", "Repousser", "Empuj\xc3\xb3n", "Respinta" },
    { "Parry", "Parieren", "Parer", "Parar", "Parata" },
    { "Ranged attack", "Fernangriff", "Attaque \xc3\xa0 distance", "Ataque a distancia", "Attacco a distanza" },
    { "Killing move", "Todesstoss", "Coup fatal", "Golpe mortal", "Colpo mortale" },
    { "Jump back", "Zur\xc3\xbc" "cksprung", "Saut arri\xc3\xa8re", "Salto atr\xc3\xa1s", "Salto indietro" },
    { "Left stick", "Linker Stick", "Stick gauche", "Stick izquierdo", "Levetta sinistra" },
    { "Move", "Laufen", "Se d\xc3\xa9placer", "Moverse", "Muoversi" },
    { "Pause", "Pause", "Pause", "Pausa", "Pausa" },
    { "FPS counter", "Bilder-Anzeige", "Compteur i/s", "Contador FPS", "Contatore FPS" },
    { "Right stick", "Rechter Stick", "Stick droit", "Stick derecho", "Levetta destra" },
    { "Camera", "Kamera", "Cam\xc3\xa9ra", "C\xc3\xa1mara", "Telecamera" },
    { "Attacks", "Angriffe", "Attaques", "Ataques", "Attacchi" },
    { "Default buttons", "Standardbelegung", "Touches d'origine", "Botones originales", "Tasti originali" },
    { "Press a button", "Taste dr\xc3\xbc" "cken", "Appuyez sur une touche", "Pulsa un bot\xc3\xb3n", "Premi un tasto" },
    { "Cross", "Kreuz", "Croix", "Equis", "Croce" },
    { "Circle", "Kreis", "Rond", "C\xc3\xadrculo", "Cerchio" },
    { "Square", "Quadrat", "Carr\xc3\xa9", "Cuadrado", "Quadrato" },
    { "Triangle", "Dreieck", "Triangle", "Tri\xc3\xa1ngulo", "Triangolo" },
    { "Down", "Unten", "Bas", "Abajo", "Gi\xc3\xb9" },
    { "Cross: change   Circle: back", "Kreuz: \xc3\xa4ndern   Kreis: zur\xc3\xbc" "ck", "Croix : changer   Rond : retour", "Equis: cambiar   C\xc3\xadrculo: volver", "Croce: cambia   Cerchio: indietro" },
    { "Start: keep it as it was", "Start: wie es war", "Start : laisser tel quel", "Start: dejarlo como estaba", "Start: lascia com'era" },
    { "Now loading", "Wird geladen", "Chargement", "Cargando", "Caricamento" },
    { "Textures:", "Texturen:", "Textures :", "Texturas:", "Texture:" },
    { "Regular", "Normal", "Normales", "Normales", "Normali" },
    { "FPS Counter:", "Bilder-Anzeige:", "Compteur i/s :", "Contador FPS:", "Contatore FPS:" },
    { "Films", "Filme", "Films", "V\xc3\xad" "deos", "Filmati" },
    { "Trailer", "Trailer", "Bande-annonce", "Tr\xc3\xa1iler", "Trailer" },
    { "On", "An", "Oui", "S\xc3\xad", "S\xc3\xac" },
    { "Off", "Aus", "Non", "No", "No" },
    { "Restart from checkpoint", "Ab Kontrollpunkt neu starten", "Depuis le point de contr\xc3\xb4le", "Volver al punto de control",
      "Riparti dal checkpoint" },
    { "Done", "Erledigt", "Fait", "Hecho", "Fatto" },
    { "The others: pause a level first", "Die anderen: erst ein Level anhalten", "Les autres : mettez un niveau en pause", "Los dem\xc3\xa1s: pausa antes un nivel", "Gli altri: prima metti in pausa un livello" },
    { "Back", "Zur\xc3\xbc" "ck", "Retour", "Atr\xc3\xa1s", "Indietro" },
    { "Left / right: who", "Links / rechts: wer", "Gauche / droite : qui", "Izq. / der.: qui\xc3\xa9n", "Sin. / des.: chi" },
    { "Up / down: movement", "Hoch / runter: Bewegung", "Haut / bas : mouvement", "Arriba / abajo: movimiento", "Su / gi\xc3\xb9: movimento" },
    { "This one again", "Noch einmal", "Encore", "Otra vez", "Ancora" },
    { "All in a row", "Alle der Reihe nach", "Tous \xc3\xa0 la suite", "Todos seguidos", "Tutti di fila" },
    { "Play as this one, in Aragorn's place", "Mit dieser Figur statt Aragorn spielen", "Jouer avec lui \xc3\xa0 la place d'Aragorn", "Jugar con \xc3\xa9l en lugar de Aragorn", "Gioca con lui al posto di Aragorn" },
    { "In Aragorn's place now. Press again for Aragorn", "Jetzt statt Aragorn. Noch einmal f\xc3\xbcr Aragorn", "\xc3\x80 la place d'Aragorn. Encore pour Aragorn", "En lugar de Aragorn. Otra vez para Aragorn", "Al posto di Aragorn. Ancora per Aragorn" },
    { "Loading", "Wird geladen", "Chargement", "Cargando", "Caricamento" },
    { "Not on the disc", "Nicht auf der Disc", "Absent du disque", "No est\xc3\xa1 en el disco", "Non \xc3\xa8 sul disco" },
    { "Movement", "Bewegung", "Mouvement", "Movimiento", "Movimento" },
    { "(again and again)", "(immer wieder)", "(en boucle)", "(sin parar)", "(di continuo)" },
    { "of", "von", "sur", "de", "di" },
    { "Wave ", "Welle ", "Vague ", "Oleada ", "Ondata " },
    { "Wave %d", "Welle %d", "Vague %d", "Oleada %d", "Ondata %d" },
    { "Wave %d over. Health and arrows", "Welle %d geschafft. Gesundheit und Pfeile", "Vague %d termin\xc3\xa9" "e. Sant\xc3\xa9 et fl\xc3\xa8" "ches", "Oleada %d superada. Salud y flechas", "Ondata %d superata. Salute e frecce" },
    { "You came to wave %d and felled %d", "Bis Welle %d gekommen, %d besiegt", "Vague %d atteinte, %d ennemis vaincus", "Llegaste a la oleada %d, %d derrotados", "Arrivato all'ondata %d, %d sconfitti" },
    { "The best so far!", "Das Beste bisher!", "Le meilleur jusqu'ici !", "\xc2\xa1" "El mejor hasta ahora!", "Il migliore finora!" },
    { "The best: wave %d, %d felled", "Bestes: Welle %d, %d besiegt", "Record : vague %d, %d vaincus", "R\xc3\xa9" "cord: oleada %d, %d derrotados", "Record: ondata %d, %d sconfitti" },
    { "Invulnerable", "Unverwundbar", "Invuln\xc3\xa9rable", "Invulnerable", "Invulnerabile" },
    { "Unlimited arrows", "Unendlich Pfeile", "Fl\xc3\xa8" "ches illimit\xc3\xa9" "es", "Flechas ilimitadas", "Frecce illimitate" },
    { "Always devastating", "Immer vernichtend", "Toujours d\xc3\xa9vastateur", "Siempre devastador", "Sempre devastante" },
    { "Small enemies", "Kleine Gegner", "Petits ennemis", "Enemigos peque\xc3\xb1os", "Nemici piccoli" },
    { "Slow motion", "Zeitlupe", "Ralenti", "C\xc3\xa1mara lenta", "Rallentatore" },
    { "Replay finished levels", "Level wiederholen", "Rejouer les niveaux", "Repetir niveles", "Rigioca i livelli" },
    { "Full health", "Volle Gesundheit", "Sant\xc3\xa9 maximale", "Salud completa", "Salute piena" },
    { "Full arrows", "Alle Pfeile", "Toutes les fl\xc3\xa8" "ches", "Todas las flechas", "Tutte le frecce" },
    { "1000 experience points", "1000 Erfahrungspunkte", "1000 points d'exp\xc3\xa9rience", "1000 puntos de experiencia", "1000 punti esperienza" },
    { "Level 2 skills", "F\xc3\xa4higkeiten Stufe 2", "Comp\xc3\xa9tences niv. 2", "Habilidades nivel 2", "Abilit\xc3\xa0 livello 2" },
    { "Level 3 skills", "F\xc3\xa4higkeiten Stufe 3", "Comp\xc3\xa9tences niv. 3", "Habilidades nivel 3", "Abilit\xc3\xa0 livello 3" },
    { "Level 4 skills", "F\xc3\xa4higkeiten Stufe 4", "Comp\xc3\xa9tences niv. 4", "Habilidades nivel 4", "Abilit\xc3\xa0 livello 4" },
    { "Level 5 skills", "F\xc3\xa4higkeiten Stufe 5", "Comp\xc3\xa9tences niv. 5", "Habilidades nivel 5", "Abilit\xc3\xa0 livello 5" },
    { "All skills", "Alle F\xc3\xa4higkeiten", "Toutes les comp\xc3\xa9tences", "Todas las habilidades", "Tutte le abilit\xc3\xa0" },
};

const char *lang_word(const char *t)
{
    for (unsigned i = 0; now && i < sizeof words / sizeof *words; i++) if (!strcmp(words[i][0], t)) return words[i][now];
    return t;
}

int lang_find(void)
{
    nhave = 1;
    for (int i = 1; i < LANGS; i++) {
        char p[32];
        snprintf(p, sizeof p, "lang/%s.txt", L[i].code);
        PlatFile *f = plat_file_open(p);
        if (!f) continue;
        plat_file_close(f);
        have[nhave++] = i;
    }
    return nhave;
}
const char *lang_name(int i) { return i >= 0 && i < nhave ? L[have[i]].name : ""; }
const char *lang_code(int i) { return i >= 0 && i < nhave ? L[have[i]].code : ""; }
int lang_chosen(void) { for (int i = 0; i < nhave; i++) if (have[i] == now) return i; return 0; }

/* "<hash>\t<text>\n", in the hash's order; the texts as the game's 16-bit characters ("\n" a line break). Read once and kept: the menus
   hold on to the texts */
static void load(int k)
{
    char p[32];
    size_t n = 0;
    snprintf(p, sizeof p, "lang/%s.txt", L[k].code);
    char *d = (char *)plat_file_load(p, &n);
    uint16_t *t = d ? malloc((n + 1) * 2) : NULL;
    int lines = 0, bad = 0;
    for (size_t i = 0; d && i < n; i++) lines += d[i] == '\n';
    Entry *e = d ? calloc((size_t)lines + 1, sizeof *e) : NULL;
    const uint8_t *s = (const uint8_t *)d, *end = s + n;
    uint32_t last = 0;
    while (t && e && s + 9 < end) {
        char h[9];
        memcpy(h, s, 8);
        h[8] = 0;
        e[L[k].n].key = (uint32_t)strtoul(h, NULL, 16);
        e[L[k].n].text = t;
        bad |= s[8] != '\t' || e[L[k].n].key < last;
        last = e[L[k].n].key;
        for (s += 9; s < end && *s != '\n'; ) {
            uint32_t c = *s++;
            if (c == '\r') continue;
            if (c == '\\' && s < end && *s == 'n') { c = '\n'; s++; }
            else if (c >= 0xe0 && s + 1 < end) { c = (c & 15u) << 12 | (s[0] & 63u) << 6 | (s[1] & 63u); s += 2; }
            else if (c >= 0xc0 && s < end) c = (c & 31u) << 6 | (*s++ & 63u);
            *t++ = (uint16_t)c;
        }
        s++;
        *t++ = 0;
        if (++L[k].n >= lines) break;
    }
    plat_free(d);
    L[k].e = e;
    if (bad) L[k].n = 0;
    plat_log(bad || !L[k].n ? PLAT_LOG_WARN : PLAT_LOG_INFO, "language %s: %d texts", L[k].code, L[k].n);
}

void lang_choose(int i)
{
    now = i > 0 && i < nhave ? have[i] : 0;
    if (now && !L[now].e) load(now);
    plat_stream_language(L[now].voice);
}

const uint16_t *lang_text(const uint16_t *t)
{
    if (!now || !t || !*t) return t;
    uint32_t h = 0x811c9dc5u;                   /* FNV-1a over the UTF-16's bytes */
    for (const uint16_t *c = t; *c; c++) { h = (h ^ (*c & 255u)) * 0x01000193u; h = (h ^ (uint32_t)*c >> 8) * 0x01000193u; }
    int lo = 0, hi = L[now].n;
    while (lo < hi) { int m = (lo + hi) >> 1; if (L[now].e[m].key < h) lo = m + 1; else hi = m; }
    return lo < L[now].n && L[now].e[lo].key == h ? L[now].e[lo].text : t;
}
