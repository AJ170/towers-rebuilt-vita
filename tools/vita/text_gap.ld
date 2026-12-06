/* Added to the VitaSDK's own linker script (INSERT keeps it), for the Vita programs.
 *
 * The default script starts the data segment at the next 64 KB boundary after the code. When
 * the code happens to end just before a boundary (0xe8 bytes before it in one build of
 * lotr_game), vita-elf-create corrupts its own heap and stops (0xc0000374 or exit 127) while it
 * converts the program, although the program itself is fine. This pads the end of the code
 * segment by 8 KB only when less than 8 KB would be left before the boundary, so the data
 * segment then starts one boundary later and the gap is always at least 8 KB. */
SECTIONS
{
  /* READONLY and one real byte: the section stays part of the read-only code segment */
  .vita_text_gap (READONLY) :
  {
    BYTE(0)
    /* (ABSOLUTE: inside a section `.` counts from the section's start) */
    . = . + ((ALIGN(ABSOLUTE(.), 0x10000) - ABSOLUTE(.)) < 0x2000 ? 0x2000 : 0);
  }
}
INSERT AFTER .eh_frame;
