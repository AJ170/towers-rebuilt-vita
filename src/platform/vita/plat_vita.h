/* PS Vita backend: extras beyond platform.h, used by the Vita apps (tests/vita/). */
#ifndef LOTR_PLAT_VITA_H
#define LOTR_PLAT_VITA_H

#define PLAT_VITA_DATA_ROOT "ux0:data/lotr"
/* save games: the app's own folder, named after its title id (plat_save_*) */
#define PLAT_VITA_SAVE_ROOT "ux0:data/LOTR00001"

/* Start / stop the log file <data root>/log.txt (the previous one is kept as
   log-previous.txt). Before plat_vita_log_open, lines only go to sceClibPrintf. */
int  plat_vita_log_open(void);
/* The same as <data root>/<name>.txt (<name>-previous.txt): the game program's own log. */
int  plat_vita_log_open_as(const char *name);
void plat_vita_log_close(void);

/* One line to the log file and sceClibPrintf, with a "[seconds]" prefix. */
void plat_vita_write_line(const char *text);

/* Also send every plat_log line to hook (e.g. the on-screen text). */
void plat_vita_set_log_hook(void (*hook)(const char *line));

#endif
