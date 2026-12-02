// The game over's thread, between its calls -- see port/game_over.h.

#include "port/game_over.h"

#include "port/clears.h"  // W_TOP_SCORES_SECOND
#include "port/coverage.h"
#include "port/cursor.h"  // W_CURSOR_ENTRY
#include "port/frontend.h"  // W_BG3_SCROLL_Y
#include "port/vblank.h"    // BRIGHTNESS_BLANKED

// A job asked for, `vbl_queue_a_add`: A the job, Y its bank, both read.
static void job_words(PortCpu* c, uint16_t job, uint32_t exit,
                      GameOverWork* k) {
  c->a = job;
  c->y = GAME_OVER_JOB_BANK;
  set_nz16(c, c->y);
  c->pc = exit;
  k->reads = GO_READS_A | GO_READS_Y;
}

// `$80:8A7D`: the shadow 32 lines up, and the text map's job.
void game_over_scroll_set(Wram* w, PortCpu* c, GameOverWork* k) {
  PORT_COVER(game_over_scroll_set);
  // `LDA #0 : SEC : SBC #$20`, which leaves C and V.
  set_c(c, true);
  wram_w16(w, W_BG3_SCROLL_Y, sbc16(c, 0, 0x0020));
  job_words(c, GAME_OVER_TEXT_MAP_JOB, GAME_OVER_SCROLL_SET_EXIT, k);
  k->blocks[GO_SCROLL_SET]++;
}

void game_over_ask(PortCpu* c, uint16_t job, uint32_t exit, GameOverWork* k) {
  PORT_COVER(game_over_ask);
  job_words(c, job, exit, k);
  k->blocks[GO_ASK]++;
}

// `$80:8AD3` reads only X, which of the four.
void game_over_sprite(Wram* w, PortCpu* c, uint16_t x, bool last,
                      GameOverWork* k) {
  c->x = x;
  set_nz16(c, x);
  if (last) {
    PORT_COVER(game_over_last_sprite);
    k->blocks[GO_LAST_SPRITE]++;
  } else {
    PORT_COVER(game_over_sprite);
    // The `JSR` is three bytes after the `LDX`.
    push16(w, c, (uint16_t)(c->pc + 5));
    k->blocks[GO_SPRITE]++;
  }
  c->pc = GAME_OVER_SPRITE_PC;
  k->reads = GO_READS_X;
}

void game_over_rest(PortCpu* c, uint16_t ticks, uint32_t exit,
                    GameOverWork* k) {
  PORT_COVER(game_over_rest);
  c->a = ticks;
  set_nz16(c, ticks);
  k->blocks[GO_REST]++;
  c->pc = exit;
  k->reads = GO_READS_A;
}

// `$80:8A45`: the screen a step darker and a `WAI`, which goes back round
// for the next; at black, blanked, and a `WAI` before the `RTL`, which keeps
// all three.
void game_over_wait(Wram* w, PortCpu* c, GameOverWork* k) {
  const uint16_t brightness = wram_r16(w, W_BRIGHTNESS_SHADOW);
  k->blocks[GO_FADE_TEST]++;
  if (brightness != 0) {
    PORT_COVER(game_over_fade);
    wram_w16(w, W_BRIGHTNESS_SHADOW, (uint16_t)(brightness - 1));
    set_nz16(c, (uint16_t)(brightness - 1));
    k->blocks[GO_FADE]++;
    c->pc = GAME_OVER_FADE_WAI_PC;
    k->reads = 0;
    return;
  }
  PORT_COVER(game_over_blank);
  k->blocks[GO_TAKEN]++;
  wram_w16(w, W_BRIGHTNESS_SHADOW, BRIGHTNESS_BLANKED);
  c->a = BRIGHTNESS_BLANKED;
  set_nz16(c, BRIGHTNESS_BLANKED);
  k->blocks[GO_BLANK]++;
  c->pc = GAME_OVER_BLANK_WAI_PC;
  k->reads = GO_READS_AXY;
}

// A job's `PLA : CLC`, to its `RTL` back to the queue that ran it.
void game_over_job_sent(Wram* w, PortCpu* c, GameOverWork* k) {
  PORT_COVER(game_over_job_sent);
  c->a = pull16(w, c);
  set_nz16(c, c->a);
  set_c(c, false);
  k->blocks[GO_JOB_SENT]++;
  c->pc += 2;
  k->reads = GO_READS_AXY;
}

bool top_scores_qualify(const Wram* w, int player) {
  const uint16_t at = (uint16_t)(W_PLAYER_SCORE + 4 * player);
  const uint32_t score = (uint32_t)wram_r16(w, at) |
                         (uint32_t)wram_r16(w, (uint16_t)(at + 2)) << 16;
  const uint16_t row = (uint16_t)(W_TOP_SCORES_SECOND + TOP_SCORES_LAST_ROW);
  const uint32_t tenth = (uint32_t)wram_r16(w, row) |
                         (uint32_t)wram_r16(w, (uint16_t)(row + 2)) << 16;
  return score >= tenth;
}

// --- The top scores ----------------------------------------------------------
//
// The check is called from one place, `$80:8508`, and what follows its `RTL`
// reads no register: the screen's `JSL` is the only stop that hands any on,
// A and Y. The registers below are the ROM's only where they reach it.

#define W_FILE_AT 0x1e96u    // a count, then the score's address, then a name's
#define W_FILE_ROW 0x1e9au   // a digit seen, then the row it goes in
#define W_FILE_NAME 0x1e9cu  // the name's address in bank `$7E`

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  TopScoresWork* k;
} TopScores;

static void ran(TopScores* t, int run) { t->k->runs[run]++; }

// A branch: counted if it is taken.
static bool took(TopScores* t, bool taken) {
  if (taken) t->k->runs[TOPS_TAKEN]++;
  return taken;
}

// `PLB`.
static void plb(TopScores* t) {
  t->c->db = pull8(t->w, t->c);
  set_nz8(t->c, t->c->db);
}

// `MVP` within bank `$7E`: `count` bytes, down from `from` and `to`, each
// one priced.
static void move_down(TopScores* t, uint16_t from, uint16_t to,
                      uint32_t count) {
  for (uint32_t i = 0; i < count; i++) {
    wram_w8(t->w, (uint16_t)(to - i), wram_r8(t->w, (uint16_t)(from - i)));
    ran(t, TOPS_MOVED);
  }
}

// `MVN` from low memory to bank `$7E`: `count` bytes, up.
static void move_up(TopScores* t, uint16_t from, uint16_t to, uint32_t count) {
  for (uint32_t i = 0; i < count; i++) {
    wram_w8(t->w, (uint16_t)(to + i), wram_r8(t->w, (uint16_t)(from + i)));
    ran(t, TOPS_MOVED);
  }
}

// A row of the table, four bytes of BCD.
static uint32_t score_at(const Wram* w, uint16_t at) {
  return (uint32_t)wram_r16(w, at) |
         (uint32_t)wram_r16(w, (uint16_t)(at + 2)) << 16;
}

static void asks(TopScores* t, int player, uint16_t row);

// `$82:BC37`: carry set if either went in, the two banks pulled, and the
// `RTL`.
static void ends(TopScores* t) {
  PortCpu* c = t->c;
  ran(t, TOPS_TAIL);
  const bool any = !took(t, wram_r16(t->w, TOP_SCORES_COUNT) == 0);
  if (any) ran(t, TOPS_SEC);
  set_c(c, any);
  plb(t);
  plb(t);
  ran(t, TOPS_END);
  c->pc = TOP_SCORES_RTL_PC;
  t->k->reads = 0;
}

// `$82:BBFC`, and `$82:BC19` for the second player: is this player's score
// at least the tenth's, the row at `row`? The high words are compared first,
// and only when they are equal the low.
static void asks(TopScores* t, int player, uint16_t row) {
  PortCpu* c = t->c;
  Wram* w = t->w;
  const uint16_t at = (uint16_t)(W_PLAYER_SCORE + 4 * player);
  const uint16_t high = wram_r16(w, (uint16_t)(at + 2));
  const uint16_t tenth_high =
      wram_r16(w, (uint16_t)(W_TOP_SCORES_SECOND + 2 + row));
  ran(t, player ? TOPS_SECOND : TOPS_FIRST);
  bool in = false;
  if (!took(t, high < tenth_high)) {
    ran(t, TOPS_EQUAL);
    if (took(t, high != tenth_high)) {
      in = true;
    } else {
      ran(t, TOPS_LOW);
      in = !took(t, wram_r16(w, at) <
                        wram_r16(w, (uint16_t)(W_TOP_SCORES_SECOND + row)));
    }
  }
  if (!in) {
    if (player == 0) {
      asks(t, 1, pull16(w, c));
    } else {
      PORT_COVER(top_scores_check);
      ends(t);
    }
    return;
  }
  // `JSR $BC41`, which calls the screen with the player's table, the
  // player's offset kept on the stack for the filing.
  PORT_COVER(top_scores_goes_in);
  wram_w16(w, TOP_SCORES_COUNT,
           (uint16_t)(wram_r16(w, TOP_SCORES_COUNT) + 1));
  const uint16_t offset = (uint16_t)(2 * player);
  push16(w, c, player ? TOP_SCORES_RET_SECOND : TOP_SCORES_RET_FIRST);
  ran(t, TOPS_QUALIFIES);
  push16(w, c, offset);
  ran(t, TOPS_SCREEN);
  c->a = 0x0082;
  c->x = offset;
  c->y = rom_word(t->rom, TOP_SCORES_SCREENS + offset);
  set_c(c, true);  // the score was at least the row's
  set_nz16(c, 0x0082);
  c->pc = TOP_SCORES_SCREEN_PC;
  t->k->reads = GO_READS_A | GO_READS_Y;
}

// `PHB : PEA $0082 : PLB`, the count cleared, and the tenth's row under the
// first player's question.
void top_scores_ask(Wram* w, const Rom* rom, PortCpu* c, TopScoresWork* k) {
  TopScores t = {w, rom, c, k};
  push8(w, c, c->db);
  push16(w, c, 0x0082);
  plb(&t);
  wram_w16(w, TOP_SCORES_COUNT, 0);
  push16(w, c, TOP_SCORES_LAST_ROW);
  ran(&t, TOPS_HEAD);
  asks(&t, 0, TOP_SCORES_LAST_ROW);
}

// The first player's has the tenth's row under it, which the check pulls
// before it asks about the second.
bool top_scores_file_known(const Wram* w, uint16_t s) {
  const uint16_t player = wram_r16(w, (uint16_t)(s + 1));
  const uint16_t ret = wram_r16(w, (uint16_t)(s + 3));
  if (player == 2) return ret == TOP_SCORES_RET_SECOND;
  return player == 0 && ret == TOP_SCORES_RET_FIRST &&
         wram_r16(w, (uint16_t)(s + 5)) == TOP_SCORES_LAST_ROW;
}

// `$82:BD35`: a digit of the score put in the entry at `at`. A nought before
// any other is a space; `$1E9A`'s top bit says one has been seen. Its `JSR`
// leaves its return on the stack below.
static void digit(TopScores* t, uint16_t value, uint16_t at, uint16_t ret) {
  Wram* w = t->w;
  push16(w, t->c, ret);
  pull16(w, t->c);
  const uint16_t seen = wram_r16(w, W_FILE_ROW);
  uint8_t shown;
  if (value == 0 && !(seen & 0x8000u)) {
    shown = TOP_SCORES_SPACE;
    ran(t, TOPS_DIGIT_SPACE);
  } else {
    shown = (uint8_t)(value + TOP_SCORES_NOUGHT);
    wram_w16(w, W_FILE_ROW, (uint16_t)(seen >> 1 | 0x8000u));  // `SEC : ROR`
    ran(t, value == 0 ? TOPS_DIGIT_NOUGHT : TOPS_DIGIT);
  }
  wram_w8(w, (uint16_t)(W_CURSOR_ENTRY + at), shown);
}

// The entry's blanks become spaces, and its places 6 to 13 the score. The
// player's offset, which the screen's caller pushed, says whose; the score's
// address comes back.
static uint16_t writes_score(TopScores* t) {
  Wram* w = t->w;
  ran(t, TOPS_FILE_HEAD);
  for (uint16_t at = 0;;) {
    ran(t, TOPS_BLANK_TEST);
    if (!took(t, wram_r8(w, (uint16_t)(W_CURSOR_ENTRY + at)) != 0)) {
      wram_w8(w, (uint16_t)(W_CURSOR_ENTRY + at), TOP_SCORES_SPACE);
      ran(t, TOPS_BLANK);
    }
    at++;
    ran(t, TOPS_BLANK_NEXT);
    if (!took(t, at != TOP_SCORES_BLANKS)) break;
  }

  // From the score's last byte, the highest, two digits a byte.
  const uint16_t score =
      (uint16_t)(W_PLAYER_SCORE + 2 * pull16(w, t->c));
  wram_w16(w, W_FILE_AT, 0x0003);
  wram_w16(w, W_FILE_ROW, 0);
  ran(t, TOPS_SCORE_AT);
  uint16_t to = TOP_SCORES_DIGITS_AT;
  for (uint16_t byte = (uint16_t)(score + 3);; byte--) {
    const uint16_t bcd = wram_r16(w, byte);
    ran(t, TOPS_HIGH);
    digit(t, (uint16_t)((bcd >> 4) & 0x000fu), to++, 0xbc80u);
    ran(t, TOPS_LOW_NIBBLE);
    digit(t, (uint16_t)(bcd & 0x000fu), to++, 0xbc89u);
    const uint16_t left = (uint16_t)(wram_r16(w, W_FILE_AT) - 1);
    wram_w16(w, W_FILE_AT, left);
    ran(t, TOPS_NEXT_BYTE);
    if (!took(t, (left & 0x8000u) == 0)) break;
  }
  return score;
}

// Its row: up from the tenth while the score is at least the one above.
// The rows from there down move down one, the scores and the names, and
// the score and the entry go in. The data bank is `$7E` throughout, and
// both are pulled at the end.
static void files_it(TopScores* t, uint16_t score) {
  PortCpu* c = t->c;
  Wram* w = t->w;
  push8(w, c, c->db);
  push16(w, c, 0x007e);
  plb(t);
  int16_t above = TOP_SCORES_LAST_ROW;
  ran(t, TOPS_ROW_HEAD);
  for (;;) {
    const uint32_t mine = score_at(w, score);
    const uint16_t row = (uint16_t)(W_TOP_SCORES_SECOND + above);
    ran(t, TOPS_ROW_HIGH);
    if (took(t, (mine >> 16) == wram_r16(w, (uint16_t)(row + 2))))
      ran(t, TOPS_ROW_LOW);
    else
      ran(t, TOPS_ROW_HIGHER);
    if (!took(t, mine >= score_at(w, row))) {
      ran(t, TOPS_ROW_BRA);
      took(t, true);
      break;
    }
    above -= 4;
    ran(t, TOPS_ROW_UP);
    if (!took(t, above >= 0)) break;
  }
  const uint16_t row = (uint16_t)(above + 4);
  wram_w16(w, W_FILE_AT, score);
  wram_w16(w, W_FILE_ROW, row);

  // The scores below it down one, from the ninth's last byte to the
  // tenth's, the tenth going.
  const uint16_t ninth_end = (uint16_t)(W_TOP_SCORES_SECOND + 8 * 4 + 3);
  ran(t, TOPS_ROWS);
  if (!took(t, row == TOP_SCORES_LAST_ROW)) {
    PORT_COVER(top_scores_rows_move);
    ran(t, TOPS_DEC);
    move_down(t, ninth_end, (uint16_t)(ninth_end + 4),
              (uint16_t)(TOP_SCORES_LAST_ROW - row));
  }
  // The score and its row are read back from where they were kept.
  const uint16_t from = wram_r16(w, W_FILE_AT);
  const uint16_t into = wram_r16(w, W_FILE_ROW);
  wram_w16(w, (uint16_t)(W_TOP_SCORES_SECOND + into), wram_r16(w, from));
  wram_w16(w, (uint16_t)(W_TOP_SCORES_SECOND + 2 + into),
           wram_r16(w, (uint16_t)(from + 2)));
  ran(t, TOPS_SCORE_IN);

  // The names the same, from the ninth's last byte, and the row's own. The
  // `SBC` that measures them leaves V.
  const uint16_t names_end =
      (uint16_t)(rom_word(t->rom, TOP_SCORES_NAME_ROWS + 9 * 2) - 1);
  wram_w16(w, W_FILE_AT, names_end);
  const uint16_t name = rom_word(t->rom, TOP_SCORES_NAME_ROWS + into / 2);
  wram_w16(w, W_FILE_NAME, name);
  set_c(c, true);
  const uint16_t span = sbc16(c, names_end, name);
  ran(t, TOPS_NAMES);
  if (!took(t, span == 0xffffu))
    move_down(t, names_end, (uint16_t)(names_end + TOP_SCORES_NAME_BYTES),
              (uint32_t)span + 1);

  ran(t, TOPS_NAME_IN);
  move_up(t, W_CURSOR_ENTRY, wram_r16(w, W_FILE_NAME), TOP_SCORES_NAME_BYTES);
  plb(t);
  plb(t);
  ran(t, TOPS_FILE_END);
}

void top_scores_file(Wram* w, const Rom* rom, PortCpu* c, TopScoresWork* k) {
  TopScores t = {w, rom, c, k};
  PORT_COVER(top_scores_filed);
  files_it(&t, writes_score(&t));
  if (pull16(w, c) == TOP_SCORES_RET_FIRST) {
    asks(&t, 1, pull16(w, c));
  } else {
    ends(&t);
  }
}
