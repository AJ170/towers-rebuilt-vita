"""Apply lotr-vita's local patches to a TooTawersRecomp checkout (idempotent).

    python -I tools/recomp_patches.py recomp

1. twotowers/src/twotowers_manual.c: the `extern void sub_X_gen(void);` lines upstream v2.0.3
   lacks for 5 wrapped functions (without them the generator drops the original bodies and
   the build fails). Run generate.py again after this.
2. twotowers/src/main.c: LOTR_ORACLE hook -> tests/oracle/oracle.c instead of the game.
3. twotowers/CMakeLists.txt: -DLOTR_ORACLE_DIR=<this repo> compiles the oracle in (an existing
   patch is left as it is: add newer source folders to its GLOB by hand).
"""
import os
import sys

MARK = "lotr-vita local patch"
GEN_EXTERNS = ["000E6B50", "000E6BD0", "000E6CE0", "000E6D30", "0011AF30"]
HOOK = ('    /* lotr-vita local patch: test oracle (tests/oracle/oracle.c) instead of the game */\n'
        '    if (getenv("LOTR_ORACLE")) { extern int lotr_oracle_main(void); return lotr_oracle_main(); }\n')
CMAKE = '''
# lotr-vita local patch: optional test oracle (LOTR_ORACLE=<test> in the environment)
set(LOTR_ORACLE_DIR "" CACHE PATH "lotr-vita repository (adds tests/oracle to this build)")
if(LOTR_ORACLE_DIR)
    file(GLOB LOTR_PORT_SRC ${LOTR_ORACLE_DIR}/src/game/script/*.c ${LOTR_ORACLE_DIR}/src/game/world/*.c ${LOTR_ORACLE_DIR}/src/game/anim/*.c
        ${LOTR_ORACLE_DIR}/src/game/fx/*.c ${LOTR_ORACLE_DIR}/src/game/camera/*.c ${LOTR_ORACLE_DIR}/src/game/player/*.c ${LOTR_ORACLE_DIR}/src/game/frontend/*.c
        ${LOTR_ORACLE_DIR}/src/game/bard/*.c ${LOTR_ORACLE_DIR}/src/game/hud/*.c ${LOTR_ORACLE_DIR}/src/platform/pc/movie_pc.c
        ${LOTR_ORACLE_DIR}/src/game/*.c)
    set(LOTR_ORACLE_SRC ${LOTR_ORACLE_DIR}/tests/oracle/oracle.c
        ${LOTR_ORACLE_DIR}/src/platform/pc/plat_pc.c ${LOTR_PORT_SRC})
    target_sources(twotowers_recomp PRIVATE ${LOTR_ORACLE_SRC})
    set_source_files_properties(${LOTR_ORACLE_SRC} PROPERTIES
        INCLUDE_DIRECTORIES "${LOTR_ORACLE_DIR}/src;${LOTR_ORACLE_DIR}/src/game;${LOTR_ORACLE_DIR}/src/platform;${CMAKE_CURRENT_SOURCE_DIR}/src")
endif()
# end lotr-vita local patch
'''


def edit(path, fn):
    t = open(path, encoding="utf-8", newline="").read()
    n = fn(t)
    if n != t:
        open(path, "w", encoding="utf-8", newline="").write(n)
        print("patched", path)
    else:
        print("ok     ", path)


def manual(t):
    nl = "\r\n" if "\r\n" in t else "\n"
    missing = [a for a in GEN_EXTERNS if "extern void sub_%s_gen(void);" % a not in t]
    if not missing:
        return t
    anchor = t.index("extern void sub_")  # first extern _gen line
    add = "".join("extern void sub_%s_gen(void);  /* %s: declaration missing upstream */%s"
                  % (a, MARK, nl) for a in missing)
    return t[:anchor] + add + t[anchor:]


def main_c(t):
    if "LOTR_ORACLE" in t:
        return t
    key = "    g_esp = XBOX_STACK_TOP;"
    i = t.index(key)
    j = t.index("\n", i) + 1
    nl = "\r\n" if t[j - 2:j] == "\r\n" else "\n"
    return t[:j] + HOOK.replace("\n", nl) + t[j:]


def cmake(t):
    """(Re)write the block: everything from its first line to the end marker or file end."""
    head = "\n# lotr-vita local patch: optional test oracle"
    i = t.find(head)
    if i >= 0:
        j = t.find("# end lotr-vita local patch", i)
        j = len(t) if j < 0 else t.index("\n", j) + 1
        t = t[:i] + t[j:]
    return t + CMAKE


def main():
    root = sys.argv[1]
    edit(os.path.join(root, "twotowers", "src", "twotowers_manual.c"), manual)
    edit(os.path.join(root, "twotowers", "src", "main.c"), main_c)
    edit(os.path.join(root, "twotowers", "CMakeLists.txt"), cmake)


if __name__ == "__main__":
    main()
