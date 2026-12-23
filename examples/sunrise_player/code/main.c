#define PLAYER_TITLE "AICAFLOW SUNRISE"
#define PLAYER_MODE_NAME "AICAflow Sunrise"
#define PLAYER_EXPECTED_SONGS 1
#define PLAYER_SELFTEST_CASES {0}
#define PLAYER_SELFTEST_EXIT_SONG 0
#define PLAYER_SONG_BANK_FILE(index) songs[(index)].bank
#define PLAYER_SONG_PROFILE(index) (songs[(index)].dsp ? songs[(index)].dsp : "dry")
#include <string.h>
#include "hall.h"
#define PLAYER_DSP_PROGRAM(name, program) \
    (!strcmp((name), "hall") ? sunrise_hall_program(program) : afx_dsp_program_preset((program), (name)))
#define PLAYER_DSP_RBL(name) (!strcmp((name), "hall") ? 2 : 3) /* 32K words: hall uses 23890 */
#define PLAYER_LIST_HEADING "AFB + AFX KiB"
#define PLAYER_FRAME_TEST
#define PLAYER_FRAME_TEST_HEADER "../sunrise_player/tests/autoplay.h"
/* sunrise.a.afb, sunrise.b.afb and sunrise.swp: bank A in slot 1 until the
   time in sunrise.swp, then bank B in slot 2 (see README.md). */
#define PLAYER_SWAP "sunrise"
#include "../../player_framework/music_player.c"
