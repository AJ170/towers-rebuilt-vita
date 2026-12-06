/* The automatic play-through (tests/playthrough.c), also callable from the Vita test app
 * (tests/vita/vita_test.c, autotest.txt "play ..."): built there with PLAYTHROUGH_NO_MAIN.
 *
 *   playthrough_run(argc, argv): argv[1] the data root, argv[2] the save folder, then the
 *   options of playthrough.c. The script memory (vm_init) must be set up first. Returns the
 *   exit code (0 the last level is over, 3 hang, 4 crash, 5 stuck, 6 memory, 1 / 2 set-up).
 *   playthrough_out: NULL = whole lines to stdout, else each line (without its '\n') to it.
 */
#ifndef LOTR_PLAYTHROUGH_H
#define LOTR_PLAYTHROUGH_H

int playthrough_run(int argc, char **argv);
extern void (*playthrough_out)(const char *line);

#endif
