// Which of the port's branches has any input actually taken?
//
// `zamn_cosim verify` answers one question very well: does the port compute
// what the ROM computes, on the calls this movie made. It cannot answer the
// question underneath it — *did this movie ever make a call that reaches this
// line*. A branch no input takes is transcribed from the listing and nothing
// more, and the diff will agree with the ROM about it forever, because neither
// one runs it.
//
// `docs/cosim.md` records four such branches. Every one of them was found by
// hand: change the port on purpose, run `verify`, and notice that it still
// passes. That method works and it found real gaps, but it is manual, it is
// destructive, and nobody is going to remember to redo all of it each time a
// movie is added — which is exactly when the answer changes.
//
// So the port marks its decision points and the harness counts them. The rule
// is the one the shims' flag masks already follow, one step further out: an
// unclaimed output is an unchecked output, and **an untaken branch is an
// unverified branch**. Both should be visible rather than assumed.
//
// A mark is not an assertion and never changes what the port computes. It says
// "reaching here is a distinct thing the game can do, and if no input ever does
// it, the code below is unproven". Sites are deliberately sparse: one per
// decision the *diff* would have to run to check, not one per `if`.
//
// This is an instrument, not game logic. With `PORT_COVERAGE` undefined every
// mark compiles to nothing at all — no counters, no storage, no code — which is
// how the finished game builds. The harness's CMake target defines it.
//
// Port code: libc only. This header does not even need that.

#ifndef PORT_COVERAGE_H
#define PORT_COVERAGE_H

// The site table. Each row is: identifier, the routine it lives in, and what
// it means for an input to have taken it — phrased so that the report reads as
// a list of things the game can do, because that is what a missing one is.
//
// Keeping them in one table rather than registering them at their use sites is
// what makes a *never-taken* site reportable at all: a site that registers
// itself when first hit is invisible precisely when it matters.
#define PORT_COVER_SITES(X)                                                    \
  /* $80:BA51 and its three flipped twins — the OAM composition. */            \
  X(emit_flip_x,      "sprite_emit",        "a piece mirrored horizontally")    \
  X(emit_flip_y,      "sprite_emit",        "a piece mirrored vertically")      \
  X(emit_drop_y,      "sprite_emit",        "a piece dropped off the top or bottom") \
  X(emit_drop_x,      "sprite_emit",        "a piece dropped off the right")    \
  X(emit_wrap_x,      "sprite_emit",        "a piece hanging off the left edge") \
  X(emit_oam_full,    "sprite_emit",        "OAM filled up mid-metasprite")     \
                                                                                \
  /* $80:B9D6 sprite_frame_tile — the 128-slot VRAM frame cache. */            \
  X(cache_hit,        "sprite_frame_tile",  "a frame already resident in VRAM") \
  X(cache_miss,       "sprite_frame_tile",  "a frame uploaded into a slot")     \
  X(cache_scan,       "sprite_frame_tile",  "the eviction scan skipped a slot drawn this frame") \
  X(cache_evict,      "sprite_frame_tile",  "an eviction threw out a frame that was resident") \
                                                                                \
  /* $80:8398 thread_tick_waits, and the two vblank-queue adders. */           \
  X(wait_tick,        "thread_tick_waits",  "a sleeping thread's counter stepped down") \
  X(wait_expired,     "thread_tick_waits",  "a thread already at its wake tick")\
  X(wait_empty,       "thread_tick_waits",  "an unused scheduler slot")         \
  X(queue_full,       "vbl_queue_add",      "a vblank queue rejected a job (carry set)")   X(spawn_took,       "thread_spawn",       "a free scheduler slot turned into a running thread")   X(spawn_full,       "thread_spawn",       "all 24 slots live, so the spawn failed") \
                                                                                \
  /* $80:8353 the scheduler, and the two vblank dispatchers. */                 \
  X(sched_switch,     "thread_yield",      "a ready thread found, and its stack switched to") \
  X(sched_idle,       "thread_yield",      "no thread ready: the scan ran off the end to the WAI") \
  X(sched_thread_ended, "thread_exit",       "a thread body's RTL freed its slot") \
  X(sched_tick_carry, "sched_wake",        "the tick at $20 wrapped into $22")  \
  X(vbl_run_idle,     "vbl_queue_run",     "a queue with nothing in it")        \
  X(vbl_run_job,      "vbl_queue_run",     "a job reached by RTL")              \
  X(vbl_run_kept,     "vbl_queue_run",     "a job came back with carry set and stays") \
  X(vbl_run_dropped,  "vbl_queue_run",     "a one-shot came back and its slot was freed") \
  X(nmi_reentered,    "nmi_enter",         "an NMI while one was already running: straight back out") \
  X(nmi_rng_tick,     "nmi_leave",         "$1EB4 clear, so the random number state stepped") \
  X(nmi_rng_held,     "nmi_leave",         "...or set, and it did not")         \
  X(nmi_returned,     "nmi_leave",         "out by the RTL and the trampoline's PLB, to the RTI") \
  X(nmi_vectored,     "nmi_vector",        "the trampoline at the vector, through to the handler") \
  X(nmi_unblanked,    "nmi_unblank",       "the brightness put back and the joypads waited for") \
  X(vbl_run_last_dropped, "vbl_queue_run",     "...and it was the last one, so the walk stopped") \
  X(text_map_cleared, "text_map_clear",    "the text layer's map blanked") \
  X(span_cleared,     "game_clear",        "a stretch of WRAM cleared") \
  X(threads_cleared,  "threads_clear",     "the threads' pages and stacks cleared") \
  X(reset_entered,    "reset_entry",       "native mode, the stack and every register the game sets cleared") \
  X(reset_cold,       "reset_clear",       "no top-scores table in WRAM: every byte cleared") \
  X(reset_warm,       "reset_clear",       "the four magic words found, so $7E:2000-$2127 survive") \
  X(nmi_on,           "nmi_on",            "the interrupt and the pads' read on, at reset") \
  /* Thread bodies, between one yield and the next. */                        \
  X(victims_retired,   "victims_resume",     "a victim retired for good, stepped over") \
  X(victims_list_end,  "victims_resume",     "the victim list ran out: next frame starts at the top") \
  X(victims_start_one, "victims_resume",     "a victim came into range and its thread is started") \
  X(victims_stop_one,  "victims_resume",     "a live victim went out of range and its thread is stopped") \
  X(pictures_shown,   "pictures_play",      "a picture put in the sprite's record, and its ticks slept") \
  X(pictures_ended,   "pictures_play",      "the zero that ends a list of pictures") \
  X(squirt_unfired,   "squirt_launch",      "fired from a tile that stops water: no shot") \
  X(squirt_launched,  "squirt_launch",      "one more shot in the air, and its sound") \
  X(squirt_dressed,   "squirt_dress",       "a record taken and given its picture, id, step and muzzle") \
  X(squirt_first_flew, "squirt_first_frame", "the first frame's step, and on") \
  X(squirt_first_stopped, "squirt_first_frame", "...into a tile that stops it") \
  X(squirt_second_flew, "squirt_second_frame", "the second frame's step, and the picture of flight") \
  X(squirt_second_stopped, "squirt_second_frame", "...into a tile that stops it") \
  X(squirt_splashed,  "squirt_splash",      "the handler taken away and the first splash shown") \
  X(squirt_splashed_2, "squirt_splash_2",   "the second splash shown") \
  X(squirt_gone,      "squirt_gone",        "one shot fewer, and its record freed") \
  /* $80:9515 the wobble's thread, after each build -- see port/trig.h. */      \
  X(wave_thread_start, "wave_thread_tests", "Start alone on a pad: the wobble ends") \
  X(wave_thread_over, "wave_thread_tests",  "the table's length gone negative: it ends") \
  X(wave_thread_again, "wave_thread_tests", "neither, and a frame's sleep") \
  X(wave_thread_called, "wave_thread_call", "the call of the build") \
  /* The game over's thread and two screens' starts -- see port/frontend.h. */ \
  X(game_over_frame,  "game_over_frame",    "a frame of the first loop: the layer up, the sprites down") \
  X(game_over_frame_2, "game_over_frame_2", "a frame of the second: the sprites, then the layer") \
  X(game_over_frame_last, "game_over_frame", "the layer as far up as a loop takes it") \
  X(portrait_copy,    "portrait_copy",      "a portrait's 208 tiles copied into the text map") \
  X(intro_fill,       "intro_fill",         "the logo screens' tilemap made in the scratch buffer") \
  X(intro_colours_copy, "intro_colours_copy", "colours for them copied from the cartridge") \
  /* $82:AD5A the big letters -- see port/text.h. */                            \
  X(text_big_begin,   "text_big_begin",     "the first place of a string of big letters") \
  X(text_big_glyph,   "text_big_glyph",     "a big letter's six rows of tiles written") \
  X(text_big_multiply, "text_big_multiply", "a big letter's number and its set's width, to the multiplier") \
  X(text_big_found,   "text_big_begin",     "a character that draws: its set's place and width, and off to multiply") \
  X(text_big_skipped, "text_big_begin",     "a character the table draws nothing for") \
  X(text_big_new_place, "text_big_begin",   "a byte of $FF: a new place") \
  X(text_big_ended,   "text_big_begin",     "the string's zero, and on to send the map") \
  /* $82:D8FD the radar's thread -- see port/radar_thread.h. */                 \
  X(radar_went_down,  "radar_frame",        "the player's radar is no longer up: the ROM's") \
  X(radar_recount,    "radar_frame",        "a neighbour fewer than the panel shows: the ROM's") \
  X(radar_none_near,  "radar_frame",        "round the whole list and none near: the square off the screen") \
  X(radar_wrapped,    "radar_frame",        "past the last neighbour, and back to the first") \
  X(radar_skipped_gone, "radar_frame",      "a neighbour saved or gone, passed over") \
  X(radar_skipped_far_x, "radar_frame",     "...or too far across") \
  X(radar_skipped_far_y, "radar_frame",     "...or too far up or down") \
  X(radar_shown,      "radar_frame",        "the square put where the next near neighbour is") \
  /* The neighbours' threads -- see port/neighbour_thread.h. */ \
  X(neighbour_started_patient, "neighbour_started", "one told 3 twenty-five times first") \
  X(neighbour_told_back, "neighbour_told", "back from the turn or the sign") \
  X(neighbour_told_nothing_more, "neighbour_told", "...and told nothing since: its loop again") \
  X(neighbour_told_end, "neighbour_told", "told to end") \
  X(neighbour_told_turn, "neighbour_told", "told 2") \
  X(neighbour_told_lost, "neighbour_told", "told 3: lost") \
  X(neighbour_told_sign, "neighbour_told", "told 4: the sign") \
  X(neighbour_told_saved, "neighbour_told", "told anything else: saved") \
  X(watcher_told_back, "watcher_told", "back from the turn or the sign, and not lost since") \
  X(watcher_told_lost_since, "watcher_told", "...or lost since") \
  X(watcher_told_end, "watcher_told", "told to end") \
  X(watcher_told_turn, "watcher_told", "told 2") \
  X(watcher_told_sign, "watcher_told", "told 4: the sign") \
  X(watcher_told_bore_it, "watcher_told", "told 3 with patience left") \
  X(watcher_told_lost, "watcher_told", "...and with none: lost") \
  X(watcher_told_not_listed, "watcher_told", "its entry in the list is zero, so it only ends") \
  X(watcher_told_saved, "watcher_told", "told anything else: saved") \
  X(patient_told_back, "patient_told", "back from the turn or the sign, and not lost since") \
  X(patient_told_lost_since, "patient_told", "...or lost since") \
  X(patient_told_end, "patient_told", "told to end") \
  X(patient_told_turn, "patient_told", "told 2") \
  X(patient_told_sign, "patient_told", "told 4: the sign") \
  X(patient_told_bore_it, "patient_told", "told 3 with patience left") \
  X(patient_told_lost, "patient_told", "...and with none: lost") \
  X(patient_told_saved, "patient_told", "told anything else: saved") \
  X(neighbour_lost_quiet, "neighbour_lost_counted", "the stepper, which has cried out already") \
  X(neighbour_lost_cry, "neighbour_lost_counted", "any other: the sound") \
  X(neighbour_turn_told, "neighbour_turn_shown", "told something while the first pictures played") \
  X(neighbour_turn_waits, "neighbour_turn_shown", "...or nothing: three hundred frames to be") \
  X(neighbour_sign_ended, "neighbour_sign_end", "told to end beside its sign: lost") \
  X(neighbour_sign_came_down, "neighbour_sign_end", "told something else beside its sign") \
  X(victim_mark_gone_none, "victim_mark_gone", "no entry in the list") \
  X(victim_mark_gone_marked, "victim_mark_gone", "its entry marked") \
  X(saved_kind_second_side, "saved_kind_add", "the second player's side") \
  X(saved_kind_second_slot, "saved_kind_add", "...which the second slot has") \
  X(saved_kind_full, "saved_kind_add", "ten saved already: not listed") \
  X(stepper_told_end, "stepper_told", "told to end") \
  X(stepper_told_lost, "stepper_told", "told 3: lost") \
  X(stepper_told_sign, "stepper_told", "told 4: the sign") \
  X(stepper_told_saved, "stepper_told", "told anything else: saved") \
  X(stepper_signed_lost, "stepper_signed", "lost beside its sign") \
  X(stepper_signed_goes_on, "stepper_signed", "told nothing since: its loop again") \
  X(jumper_told_end, "jumper_told", "told to end") \
  X(jumper_told_turn, "jumper_told", "told 2") \
  X(jumper_told_lost, "jumper_told", "told 3: lost") \
  X(jumper_told_sign, "jumper_told", "told 4: the sign") \
  X(jumper_told_saved, "jumper_told", "told anything else: saved") \
  X(jumper_turned_told, "jumper_turned", "told something as the turn ended") \
  X(jumper_turned_stands, "jumper_turned", "...or nothing: it stands again") \
  X(bouncer_enter_first, "bouncer_enter", "no other in the level: it begins") \
  X(bouncer_enter_waits, "bouncer_enter", "...or one, and it waits") \
  X(bouncer_waited_gone, "bouncer_waited", "gone from the list while it waited") \
  X(bouncer_waited_again, "bouncer_waited", "the other is still there") \
  X(bouncer_waited_free, "bouncer_waited", "the other has left: it begins") \
  X(bouncer_frame_leaves, "bouncer_frame", "told to end with one of the two words set") \
  X(bouncer_frame_stays, "bouncer_frame", "...and with neither") \
  X(bouncer_frame_lands, "bouncer_frame", "on the ground again") \
  X(bouncer_frame_slows, "bouncer_frame", "the eighth frame: slower, and the next picture") \
  X(bouncer_landed_untold, "bouncer_landed", "told nothing: up again") \
  X(bouncer_landed_ends, "bouncer_landed", "told to end") \
  X(bouncer_landed_saved, "bouncer_landed", "told 1: saved") \
  X(bouncer_landed_forgets, "bouncer_landed", "told anything else, which it forgets") \
  X(weed_snapped, "weed_frame", "on its guard, and the draw said snap: it leaves at the draw") \
  X(weed_throw_first, "weed_throw", "the first seed, with the picture it has") \
  X(weed_throw_shows, "weed_throw", "...and the second and third, with a picture each") \
  X(weed_pass_sleeps, "weed_pass_end", "its fate is nothing: two ticks") \
  X(weed_pass_fated, "weed_pass_end", "...or something, and it is looked at") \
  X(weed_fate_ends, "weed_fate", "positive: it only ends") \
  X(weed_fate_killed, "weed_fate", "negative: who killed it is paid") \
  X(follower_look_off_level, "follower_on_level", "the place is off the level") \
  X(follower_look_on_level, "follower_on_level", "...or on it, and the tile is asked for") \
  X(follower_tile_plain, "follower_tile", "not ground a weed can take") \
  X(follower_tile_ground, "follower_tile", "...or it is: a tick, and a tile put there") \
  X(follower_no_room, "follower_room", "the level has no room for it") \
  X(follower_has_room, "follower_room", "...or has, and it weighs ten") \
  X(follower_made_left, "follower_made", "put to the left of what it follows") \
  X(follower_made_right, "follower_made", "...or to the right, and drawn the other way") \
  X(main_scores_unset, "main_reset", "the top scores are not set yet") \
  X(main_scores_were_set, "main_reset", "...or are") \
  X(main_sound_unset, "main_reset", "the sound's bank is not sent yet") \
  X(main_sound_was_set, "main_reset", "...or is") \
  X(spawner_tick_even, "spawner_tick", "an even frame: one more slept first") \
  X(spawner_tick_odd, "spawner_tick", "...or an odd one") \
  X(radar_begin_in_step, "radar_begin",     "the tick is the player's own, and the panel goes up now") \
  X(radar_begin_waited, "radar_begin",      "...or the other's, and a tick is waited") \
  X(radar_count_first, "radar_count_ask",   "the first player's count asked for") \
  X(radar_count_second, "radar_count_ask",  "...or the second's") \
  X(radar_count_most, "radar_count_job",    "more than sixteen left, shown as sixteen") \
  X(radar_count_sixteen, "radar_count_job", "sixteen: a 1 and a 0") \
  X(radar_count_one_digit, "radar_count_job", "fewer: a blank and a digit") \
  X(tile_rect_next_row, "tile_rect_job",    "a row sent and another to go") \
  /* $83:9F11, $83:9F2E the neighbour who jumps -- see port/jumper.h. */        \
  X(jumper_rose,      "jumper_up",          "a pixel up") \
  X(jumper_turned,    "jumper_up",          "the top of the jump, and the first pixel down") \
  X(jumper_fell,      "jumper_down",        "a pixel down") \
  X(jumper_landed,    "jumper_down",        "on the ground, and its collision id back") \
  X(jumper_ended,     "jumper_up",          "its event gone negative: the ROM's") \
  X(jumper_stood,     "jumper_stand",       "on the ground: sixty frames asked for") \
  X(jumper_jumped,    "jumper_rested",      "the sixty over: off the ground, a pixel up") \
  X(jumper_disturbed, "jumper_rested",      "...or an event in them: the ROM's") \
  /* The logo screens, between their waits -- see port/logo.h. */               \
  X(logo_tile_stepped, "logo_slide",        "an other frame: the tile two on") \
  X(logo_tile_wrapped, "logo_slide",        "...and past twelve, back to six") \
  X(logo_slid,        "logo_slide",         "the first layer all the way across") \
  X(logo_cycled,      "logo_cycle",         "a fourth frame: sixteen colours down a place") \
  X(logo_risen,       "logo_rise",          "the first layer as far up as it goes") \
  X(logo_swept,       "logo_sweep",         "the two rows' tenth move") \
  X(logo_swept_2,     "logo_sweep_2",       "the third row's tenth move") \
  X(logo_flashed,     "logo_flash",         "the first colour white") \
  X(logo_held,        "logo_hold",          "the 255th frame") \
  X(logo_faded,       "logo_fade",          "the brightness at zero") \
  /* $80:AB8F a block put into the map -- see port/tile_rows.h. */              \
  X(tile_block_begun, "tile_block_begin",   "a block's tiles found, and where its first row goes") \
  X(tile_block_swap_asked, "tile_block_swap_ask", "the block at a place read, for its pair") \
  X(tile_rows_off_screen, "tile_block_rows", "a row the camera does not show") \
  X(tile_rows_whole,  "tile_block_rows",    "a row it shows all of") \
  X(tile_rows_left_end, "tile_block_rows",  "a row cut by the right of the screen") \
  X(tile_rows_right_end, "tile_block_rows", "...or by the left") \
  X(tile_rows_one_run, "tile_block_rows",   "a row queued as one transfer") \
  X(tile_rows_two_runs, "tile_block_rows",  "a row across the seam: two") \
  X(tile_rows_two_runs_kept, "tile_block_rows", "...with an earlier row's longer first run") \
  /* $82:AE76, $82:AEA2, $82:BA26 a level's name -- see port/card.h. */         \
  X(card_queue_full,  "card_drop",          "the queue full: a frame waited") \
  X(card_dropped,     "card_drop",          "sixteen lines down") \
  X(card_down,        "card_drop",          "the sixteenth frame") \
  X(card_bounced,     "card_bounce",        "a step of the bounce") \
  X(card_still,       "card_bounce",        "the table's zero") \
  X(card_wait_waited, "card_wait",          "no button, and frames left") \
  X(card_wait_pressed, "card_wait",         "a button") \
  X(card_wait_over,   "card_wait",          "six seconds and none") \
  /* $81:8294 the figure that rises -- see port/riser.h. */                     \
  X(riser_began,      "riser_begin",        "in front of every layer, and the first of five pictures") \
  X(riser_showed,     "riser_shown",        "the next of the five") \
  X(riser_lifted,     "riser_shown",        "...or after the fifth, the first pixel up") \
  X(riser_rose,       "riser_frame",        "a pixel up") \
  X(riser_next_picture, "riser_frame",      "a fourth step: the next picture") \
  X(riser_went_round, "riser_frame",        "past the fifth picture, and the first again") \
  X(riser_gone,       "riser_frame",        "the sixtieth step") \
  /* $82:E7C7, $82:E807 the thing that comes at a player -- see port/vampire.h. */\
  X(vampire_stepped,   "vampire_step",        "a pixel the way it was told") \
  X(vampire_flap_waited, "vampire_flap",      "the same picture") \
  X(vampire_flapped,   "vampire_flap",        "a fifth call: the other one") \
  /* $82:B267 a cursor a pad moves about a screen -- see port/cursor.h. */      \
  X(cursor_same,      "cursor_frame",       "the direction it was last turn") \
  X(cursor_moved,     "cursor_frame",       "a direction newly held: a step that way") \
  X(cursor_let_go,    "cursor_frame",       "...or newly let go") \
  X(cursor_past_left, "cursor_frame",       "past the left edge, so in at the right") \
  X(cursor_past_right,"cursor_frame",       "...or the right, so in at the left") \
  X(cursor_past_top,  "cursor_frame",       "past the top, so in at the bottom") \
  X(cursor_past_bottom,"cursor_frame",      "...or the bottom, so in at the top") \
  X(cursor_button,    "cursor_frame",       "a button newly down: the ROM's") \
  X(cursor_button_held,"cursor_frame",      "...or still down from before") \
  X(cursor_start,     "cursor_frame",       "Start") \
  X(cursor_time_up,   "cursor_frame",       "three hundred turns with nothing pressed") \
  X(cursor_pick_letter,"cursor_pick",       "a character entered, and the place moved on") \
  X(cursor_pick_last, "cursor_pick",        "...or entered at the last place, which stays") \
  X(cursor_pick_space,"cursor_pick",        "the grid's `$3C`, entered as `$2F`") \
  X(cursor_pick_end,  "cursor_pick",        "the grid's `$3B`: the entry is over") \
  X(cursor_pick_back, "cursor_pick",        "the grid's `$3A`: one taken back") \
  X(cursor_pick_back_last,"cursor_pick",    "...the last place's own, which was filled") \
  X(cursor_pick_back_none,"cursor_pick",    "...or nothing entered, so nothing to take") \
  X(cursor_after_pick,"cursor_after",       "the clock set again after a pick") \
  X(cursor_after_move,"cursor_after",       "...or after a move's sound") \
  X(password_screen_ask, "cursor_password_screen_ask", "the table for a pad, for the password's screen") \
  X(cursor_screen_begin, "cursor_screen_begin", "the data bank kept and the table made a far pointer") \
  X(cursor_screen_dim, "cursor_screen_dim", "the picture to be blanked") \
  X(cursor_screen_backdrop_ask, "cursor_screen_backdrop_ask", "which of the backdrop's colours") \
  X(backdrop_colours_ask, "cursor_backdrop_colours_ask", "the backdrop's colours, to be sent") \
  X(backdrop_slide_ask, "cursor_backdrop_slide_ask", "the job that slides it, to be queued") \
  X(backdrop_slide_kept, "cursor_backdrop_slide_kept", "...and where the queue put it") \
  X(backdrop_slide_job_ask, "cursor_backdrop_slide_job_ask", "...to be taken out") \
  X(cursor_screen_words_ask, "cursor_screen_words_ask", "the screen's words, to be printed") \
  X(cursor_screen_one_line, "cursor_screen_one_line", "not the screen with a second line, so shown") \
  X(cursor_screen_shown, "cursor_screen_shown", "black, but no longer blank") \
  X(cursor_screen_undim, "cursor_screen_undim", "the blanking bit off") \
  X(cursor_sprites_ask, "cursor_sprites_ask", "the sprites' job, to be queued") \
  X(cursor_sprites_job_kept, "cursor_sprites_job_kept", "...and where the queue put it") \
  X(cursor_record_begin, "cursor_record_begin", "the cursor's display record set up") \
  X(cursor_pads_forget, "cursor_pads_forget", "what the pads held forgotten") \
  X(cursor_entry_clear, "cursor_entry_clear", "nothing entered, and the clock set") \
  X(cursor_check_call, "cursor_check_call", "the screen's own routine jumped to") \
  X(cursor_check_none, "cursor_check_call", "...or it has none: carry clear") \
  X(cursor_screen_two_lines, "cursor_screen_one_line", "the screen with a second line of words") \
  X(cursor_checked_right, "cursor_checked", "carry clear: the sound of a good entry") \
  X(cursor_checked_wrong, "cursor_checked", "...or set: the sound of a bad one") \
  X(cursor_flash_begin, "cursor_flash_begin", "the entry to flash twice") \
  X(cursor_flash_lit, "cursor_flash_lit", "the entry printed lit") \
  X(cursor_flash_lit_sleep, "cursor_flash_lit_sleep", "four ticks lit") \
  X(cursor_flash_plain, "cursor_flash_plain", "...and printed plain") \
  X(cursor_flash_plain_sleep, "cursor_flash_plain_sleep", "four ticks plain") \
  X(cursor_flash_again, "cursor_flash_next", "another flash") \
  X(cursor_flash_done, "cursor_flash_next", "...or none") \
  X(cursor_record_free_ask, "cursor_record_free_ask", "the cursor's record, to be freed") \
  X(cursor_screen_dark, "cursor_screen_dark", "faded down, and blanked") \
  X(cursor_sprites_job_ask, "cursor_sprites_job_ask", "the sprites' job, to be taken out") \
  X(cursor_screen_end, "cursor_screen_end", "the entry's address, and the caller's data bank") \
  X(cursor_wrong_sleep, "cursor_wrong_sleep", "ten ticks after the sound of a bad entry") \
  X(cursor_wrong_again, "cursor_wrong_again", "...the sound again") \
  X(cursor_wrong_again_sleep, "cursor_wrong_again_sleep", "...and ten more") \
  X(cursor_entry_print_ask, "cursor_entry_print_ask", "the entry printed after a pick's sound") \
  X(cursor_pick_wide, "cursor_pick_end", "a pick's `REP`") \
  X(cursor_back_clear, "cursor_back_clear", "the place taken back cleared, and its sound") \
  X(cursor_back_done, "cursor_back_done", "...and back from that sound") \
  X(password_cheat,   "password_check",     "the one password tested by its letters") \
  X(password_good,    "password_check",     "a level, and one to nine neighbours") \
  X(password_ten,     "password_check",     "...or all ten") \
  X(password_no_level,"password_check",     "the middle two letters are no level's") \
  X(password_no_count,"password_check",     "the outer two are no count's on that level") \
  X(password_written, "password_write",     "a level's password spelled, after the level") \
  X(dim_darker,       "dim_frame",          "a screen a step darker") \
  X(dim_dark,         "dim_frame",          "...and dark") \
  X(dim_lighter,      "dim_frame",          "a screen a step lighter") \
  X(dim_light,        "dim_frame",          "...and as light as it goes") \
  /* $81:807E something started from a list -- see port/spawner.h. */           \
  X(spawn_at_place,   "spawn_entry",        "started at its place") \
  X(spawn_scattered,  "spawn_entry",        "...or near it, on clear ground") \
  X(spawn_ground_in_the_way,"spawn_entry",  "not started: something solid there") \
  X(spawn_off_the_level,"spawn_entry",      "...or the place is off the level") \
  /* The slime's attack between its sleeps, and four small things -- see     \
     port/slime.h, stepper.h, bolt.h, wander.h, vblank.h, dma.h. */          \
  X(slime_frame_ended_for_the_rom,"slime_frame_end", "the picture and the touch, after a state that was the ROM's") \
  X(slime_threw,      "slime_attack_throw", "the glob's thread started") \
  X(slime_rose,       "slime_attack_rise",  "its handler put back, and off a random way") \
  X(slime_glob_dressed,"slime_glob_dress",  "a record for the glob, where the slime is") \
  X(slime_glob_aimed, "slime_glob_aim",     "where it comes down, near whom the slime found") \
  X(slime_glob_splashed,"slime_glob_splash","the box it tells of when it lands") \
  X(slime_glob_began, "slime_glob_begin",   "the glob's thread begun: its weight, to its sound") \
  X(slime_glob_heard_landing, "slime_glob_landed", "down: to its second sound") \
  X(slime_glob_told,  "slime_glob_told",    "its last pictures' list") \
  X(slime_glob_done,  "slime_glob_done",    "back from the landing, and its end") \
  X(stepper_stepped,  "stepper_frame",      "a twentieth frame: on to the next place") \
  X(stepper_went_round,"stepper_frame",     "...which was the first again") \
  X(stepper_turned_picture,"stepper_frame", "the other picture, and its frames") \
  X(stepper_told,     "stepper_frame",      "something has set its word: the ROM's") \
  X(bolt_flew,        "bolt_frame",         "a step the way it goes") \
  X(bolt_turned_picture,"bolt_frame",       "...and a ninth frame: the other picture") \
  X(bolt_met_ground,  "bolt_frame",         "the ground is in the way, and it ends") \
  X(bolt_past_the_leash,"bolt_frame",       "too far from a player, and it ends") \
  X(bolt_ran_out,     "bolt_frame",         "sixty frames, and it ends") \
  X(bolt_told,        "bolt_frame",         "something has set its word, and it ends") \
  X(wander_content,   "wander_pick",        "the two words are the same: nothing to look for") \
  X(wander_found,     "wander_pick",        "a spot that will do") \
  X(wander_off_the_level,"wander_pick",     "a spot off the level") \
  X(wander_tile_wrong,"wander_pick",        "...or on a tile without the bit") \
  X(wander_tile_below_wrong,"wander_pick",  "...or above one") \
  X(wander_gave_up,   "wander_pick",        "three spots, and none would do") \
  /* Four threads' frames, a step and a clear -- see port/tracker.h, follower.h, */ \
  /* walker.h, carried.h, pursuer.h and clears.h. */                            \
  X(tracker_flapped,  "tracker_frame",      "a third frame: the other picture") \
  X(tracker_steered,  "tracker_frame",      "a speed takes one more towards them") \
  X(tracker_fast_enough,"tracker_frame",    "...or would be six, and stays") \
  X(tracker_flew,     "tracker_frame",      "it goes where its speeds take it") \
  X(tracker_met_ground,"tracker_frame",     "the ground is in the way, and it ends") \
  X(tracker_ran_out,  "tracker_frame",      "its frames are up, and it ends") \
  X(tracker_ended,    "tracker_frame",      "the loop is over") \
  X(tracker_began,    "tracker_begin",      "a record, a place and a speed the way it was sent") \
  X(slime_began,      "slime_begin",        "a record where it was started, facing down") \
  X(game_over_sprite_begun,"game_over_sprite_begin", "one of the game over's four sprites, above the screen") \
  X(portrait_sprites_begun,"portrait_sprites_begin", "the two sprites of the portraits' screen") \
  X(title_sprites_begun, "title_sprites_begin", "the two sprites of the title") \
  X(frontend_reset,     "frontend_reset",     "what every pass of the front end zeroes") \
  X(opening_job_over,   "opening_job",        "the screen before the title is over: the job ends") \
  X(opening_job_waited, "opening_job",        "not a fourth frame") \
  X(opening_job_moved,  "opening_job",        "its third layer a pixel down and across") \
  X(opening_wait_on,    "opening_wait",       "Start alone on neither pad") \
  X(opening_wait_ended, "opening_wait",       "...on one: the screen is over") \
  X(opening_counted,    "opening_count",      "a frame counted, and another to come") \
  X(opening_count_done, "opening_count",      "fifteen counted") \
  X(tile_job_busy,    "tile_put_job",       "the list is being added to: left queued") \
  X(tile_job_empty,   "tile_put_job",       "...or has nothing on it") \
  X(tile_job_sent,    "tile_put_job",       "...or each word sent to its place in VRAM") \
  X(layers_set_up,    "layers_setup",       "the mode, and where three layers' maps and tiles are") \
  X(layers_reset,     "layers_reset",       "...and every layer at its corner first") \
  X(hud_side_1_blanked,"hud_side_1_blank",  "the first player's side of the HUD's shadow blanked") \
  X(hud_side_2_blanked,"hud_side_2_blank",  "the second player's") \
  X(mainloop_leaving_on,"mainloop_leaving_frame", "not everyone playing has left yet") \
  X(mainloop_all_out, "mainloop_leaving_frame", "...or they have: the level is done") \
  X(mainloop_none_rescued,"mainloop_leaving_frame", "...or neither has a neighbour: the game is over") \
  X(mainloop_leaving_nobody,"mainloop_leaving_frame", "...or nobody is playing") \
  X(follower_frame_ended,"follower_frame",  "the word says it is over") \
  X(follower_moved_on,"follower_frame",     "a seventh frame: the next place") \
  X(follower_frame_looks,"follower_frame",  "a sixteenth frame: out by the sleep, a return on the stack") \
  X(follower_next_picture,"follower_frame", "a seventh frame: the next of four pictures") \
  X(follower_shown,   "follower_frame",     "an odd count: drawn again") \
  X(follower_hidden,  "follower_frame",     "...or not drawn") \
  X(follower_frame_hit,"follower_frame",    "its handler has said something touched it") \
  X(walker_saw_someone,"walker_frame",      "someone is near: at them from the next frame") \
  X(walker_alone_but_watched,"walker_frame","nobody near, but a player is") \
  X(walker_left_alone,"walker_frame",       "...and no player either: it ends") \
  X(walker_stepped,   "walker_frame",       "a pixel the way it faces") \
  X(walker_turned,    "walker_frame",       "something in the way: a quarter turn") \
  X(walker_took_the_side,"walker_frame",    "the quarter turn back is clear, and it faces it") \
  X(walker_lost_them, "walker_frame",       "going at someone who is far now: it walks again") \
  X(walker_one_step,  "walker_frame",       "at them, one step") \
  X(walker_two_steps, "walker_frame",       "...or two") \
  X(walker_went_across,"walker_frame",      "the step across was clear") \
  X(walker_went_down, "walker_frame",       "the step down was clear") \
  X(walker_faces_right,"walker_frame",      "a fifth frame: a picture as drawn") \
  X(walker_faces_left,"walker_frame",       "...or turned over") \
  X(walker_ended,     "walker_frame",       "the loop is over") \
  X(carried_on,       "carried_frame",      "carried a step further") \
  X(carried_met_ground,"carried_frame",     "the ground stops them") \
  X(carried_met_a_thing,"carried_frame",    "a thing stops them") \
  X(carried_past_the_leash,"carried_frame", "the other player is too far") \
  X(carried_off_the_level,"carried_frame",  "the level's edge stops them") \
  X(carried_ran_out,  "carried_frame",      "the count is up") \
  X(carried_begin_way_clear,"carried_begin", "a way clear five steps out") \
  X(carried_begin_turned,"carried_begin",   "...or not, and the next is tried") \
  X(carried_begin_boxed_in,"carried_begin", "...all eight were blocked, and the last is taken") \
  X(carried_begin_shown,"carried_begin",    "the way's mask is ORed into the record's flags") \
  X(carried_begin_masked,"carried_begin",   "...or ANDed, and may hide it") \
  X(pursuer_done,     "pursuer_step",       "the count is at its end: no step") \
  X(pursuer_on_top_of_them,"pursuer_step",  "it faces nowhere: no step") \
  X(pursuer_went_across,"pursuer_step",     "the step across was clear") \
  X(pursuer_went_down,"pursuer_step",       "the step down was clear") \
  X(pursuer_ground_in_the_way,"pursuer_step","ground stops half a step") \
  X(pursuer_thing_in_the_way,"pursuer_step","a thing stops half a step") \
  X(actor_slots_cleared,"actor_slots_clear","every display record freed") \
  /* A tile changed in the map, and the swipe that changes them -- see */      \
  /* port/tile_put.h and port/swipe.h. */                                       \
  X(tile_put_over_sprites,"map_tile_put",   "a tile numbered low: drawn over the sprites") \
  X(tile_put_on_screen,"map_tile_put",      "in the camera's window: on the list for VRAM") \
  X(tile_put_off_screen,"map_tile_put",     "...or out of it: the map only") \
  X(tile_put_asked,   "map_tile_put",       "the list's first: the job is queued") \
  X(swipe_began,      "swipe_begin",        "a record in front of its owner") \
  X(swipe_as_drawn,   "swipe_begin",        "a way whose picture is as drawn") \
  X(swipe_turned_over,"swipe_begin",        "...or turned over") \
  X(swipe_tile_left,  "swipe_cut",          "a tile with neither bit: left") \
  X(swipe_cut_first,  "swipe_cut",          "a tile with bit 14: cut to $0097") \
  X(swipe_cut_second, "swipe_cut",          "...or with bit 15: cut to $01DB") \
  X(swipe_cut_nothing,"swipe_cut",          "nothing there to cut") \
  X(swipe_cut_counted,"swipe_cut",          "the cuts counted for the player, and heard") \
  X(swipe_thread_began,"swipe_thread_begin", "the thread's start: both calls, and off to be heard") \
  X(swipe_thread_waited,"swipe_thread_wait", "its owner where they were: one more tick") \
  X(swipe_thread_owner_moved,"swipe_thread_wait", "...or moved, and it ends a tick early") \
  X(vram_send_more,   "vram_send_job",      "a kilobyte sent, and more to send") \
  X(vram_send_last,   "vram_send_job",      "the last of it sent") \
  X(bg1_vscroll_job,  "bg1_vscroll_job",    "BG1's scroll down, from its shadow") \
  X(mosaic_job,       "mosaic_job",         "the saucer's mosaic, by its hurt") \
  X(mosaic_off_job,   "mosaic_off_job",     "the mosaic off")   X(boss_shake_job,   "boss_shake_job",     "the ground under the big figure, a few lines down") \
  X(snakeoid_shake_job, "snakeoid_shake_job", "the ground and the Snakeoid's layer, a few lines down") \
  X(boss_bg_clearing, "boss_bg_clear_job",  "a kilobyte of the big figures' layer blanked, more to do") \
  X(boss_bg_cleared,  "boss_bg_clear_job",  "...and the last of it") \
  X(boss_bg_tiles_sending, "boss_bg_tiles_job", "a kilobyte of a big figure's tiles sent, more to do") \
  X(boss_bg_tiles_sent, "boss_bg_tiles_job", "...and the last of them") \
  X(brightness_up,    "brightness_up_job",  "a step brighter, and more to go") \
  X(brightness_full,  "brightness_up_job",  "...and the fifteenth") \
  X(brightness_down,  "brightness_down_job","a step darker") \
  X(brightness_blanked,"brightness_down_job","...and past nothing: the screen blanked") \
  /* What a level leaves on the ground -- see port/objects.h. */                \
  X(object_parsed,    "object_list_parse",  "an entry of the level's list kept") \
  X(object_list_ended,"object_list_parse",  "the list's end, and the handler named") \
  X(object_spawned,   "object_spawn",       "an entry given a record") \
  X(object_freed,     "object_free",        "an entry's record taken away") \
  X(object_collected, "object_collect",     "the picked up retired, to the last") \
  X(object_collect_another,"object_collect","...and another after it") \
  X(victim_parsed,    "victim_list_parse",  "a neighbour's place kept") \
  X(victim_list_ended,"victim_list_parse",  "the list ended at its end") \
  X(victim_list_gated,"victim_list_parse",  "...or at a neighbour the level has not") \
  X(victim_tables_cleared,"victim_tables_clear","nobody started") \
  X(victim_ungated,   "victim_start",       "an entry with no gate") \
  X(victim_at_the_gate,"victim_start",      "...or the last the level has") \
  X(victim_within_the_gate,"victim_start",  "...or one before the last") \
  X(victim_start_full,"victim_start",       "no thread free: marked started on slot 0, and never begun") \
  X(victim_retired,   "victim_start",       "...or one past the level's, marked gone") \
  /* The loops the game waits in -- see port/hold.h. */                         \
  X(hold_over,        "hold_turn",          "what a loop waited for has happened") \
  X(hold_goes_on,     "hold_turn",          "...or not yet, and it goes round") \
  /* The giant ant's thread -- see port/ant_thread.h. */                        \
  X(ant_marks,        "ant_loaded",         "the copy that marks its entry in the level's list") \
  X(ant_goes_on,      "ant_turned",         "nothing in `$2A`: another frame") \
  X(ant_leaves,       "ant_turned",         "`$2A` positive: nobody near, and it goes quietly") \
  X(ant_killed,       "ant_turned",         "a fatal thing held, or `$2A` negative") \
  X(ant_frees_held, "ant_freed",            "it ends holding a record, which is freed too") \
  /* The clone that only hunts -- see port/clone.h. */                          \
  X(clone_hunted, "clone_hunter_frame", "both steps towards a player") \
  X(clone_hunter_left, "clone_hunter_frame", "a step found no player within `$F0`: it leaves") \
  X(clone_hunter_killed, "clone_hunter_frame", "its health below nothing") \
  /* The purple tentacle's thread -- see port/tentacle.h. */                     \
  X(tentacle_no_room, "tentacle_comes_in", "the level carries enough already") \
  X(tentacle_no_ground, "tentacle_comes_in", "solid ground where it would come in") \
  X(tentacle_past_edge, "tentacle_comes_in", "...or that is past the level's edge") \
  X(tentacle_comes_in, "tentacle_comes_in", "room, and a record is asked for") \
  X(tentacle_sees_someone, "tentacle_wakes", "somebody within `$60`: it will chase") \
  X(tentacle_nobody_about, "tentacle_wakes", "nobody for a long way and no player in reach: it leaves") \
  X(tentacle_walks, "tentacle_wakes", "walking: a step the way it faces") \
  X(tentacle_walk_refused, "tentacle_wakes", "...refused, so it follows") \
  X(tentacle_turns_left, "tentacle_wakes", "following: its left is clear, and it turns that way") \
  X(tentacle_follows, "tentacle_wakes", "following: a step along what stopped it") \
  X(tentacle_turns_right, "tentacle_wakes", "a step refused: a quarter turn to its right") \
  X(tentacle_loses_them, "tentacle_wakes", "chasing: nobody within `$70`, and it walks") \
  X(tentacle_chases, "tentacle_wakes", "chasing: a step towards them") \
  X(tentacle_chases_twice, "tentacle_wakes", "...and a second, by a draw") \
  X(tentacle_rests, "tentacle_wakes", "its fourth picture shown: twelve ticks' rest") \
  X(tentacle_ends, "tentacle_wakes", "`$0A` set: killed, or nobody about") \
  X(tentacle_looks_round, "tentacle_rested", "a rest's draw under 10: it looks round") \
  /* The Snakeoid's thread -- see port/snakeoid.h. */                            \
  X(snakeoid_wakes, "snakeoid_waited", "a player within `$DC`: its wait is over") \
  X(snakeoid_dies, "snakeoid_wakes", "`$46` set: it is dying") \
  X(snakeoid_entered, "snakeoid_enters", "a Snakeoid begun: its weight, and the ground it churns") \
  X(snakeoid_coloured, "snakeoid_enters", "...the first of the level: the figure's colours") \
  X(snakeoid_queue_waited, "snakeoid_queue_waits", "...and a tick more, for the queue's jobs") \
  X(snakeoid_placed, "snakeoid_queue_waits", "...or none to wait for: its place and first values") \
  X(snakeoid_made, "snakeoid_made", "its record, its track cleared, and its handler") \
  X(snakeoid_piece_flattens, "snakeoid_wakes", "a piece of track eight frames older: shown flatter") \
  X(snakeoid_piece_goes, "snakeoid_wakes", "...and 32 frames old: it is to be freed") \
  X(snakeoid_finds_prey, "snakeoid_wakes", "neither word set: the nearest record is a kind it eats") \
  X(snakeoid_not_prey, "snakeoid_wakes", "...or is not") \
  X(snakeoid_finds_one_player, "snakeoid_wakes", "one word set: that player is within the range") \
  X(snakeoid_finds_nearer_player, "snakeoid_wakes", "both set: the nearer player is") \
  X(snakeoid_sees_someone, "snakeoid_wakes", "wandering: somebody within `$B4`, and it will chase") \
  X(snakeoid_leaps, "snakeoid_wakes", "a step's draw under 15: it comes up beside a player") \
  X(snakeoid_track_full, "snakeoid_wakes", "a piece of track due, and all four in use") \
  X(snakeoid_drops_track, "snakeoid_dropped", "a record for a piece of track: it is laid") \
  X(snakeoid_list_full, "snakeoid_dropped", "the list of tile changes is long: nothing is churned") \
  X(snakeoid_churns, "snakeoid_dropped", "a tile about it that can be churned is") \
  X(snakeoid_wanders, "snakeoid_dropped", "wandering: a step its way") \
  X(snakeoid_wander_stopped, "snakeoid_dropped", "...stopped on an axis: a hop or a new way, by a draw") \
  X(snakeoid_hops, "snakeoid_dropped", "a place along its way it can be: it comes up there") \
  X(snakeoid_nowhere_to_hop, "snakeoid_dropped", "...and none in 26 tries") \
  X(snakeoid_is_up, "snakeoid_rose", "its fourth picture shown: it has come up") \
  X(snakeoid_loses_them, "snakeoid_wakes", "chasing: nobody within `$DC`, and it wanders") \
  X(snakeoid_bites, "snakeoid_wakes", "chasing: within 12 of them, and it comes up under them") \
  X(snakeoid_bites_beside, "snakeoid_wakes", "chasing: somebody beside a place it bites from") \
  X(snakeoid_hurries, "snakeoid_wakes", "chasing: nearer than `$A0`, a frame off its wait") \
  X(snakeoid_chases, "snakeoid_dropped", "chasing: a step towards them") \
  X(snakeoid_chase_stopped, "snakeoid_dropped", "...stopped on an axis: it hops") \
  X(snakeoid_cannot_bite, "snakeoid_wakes", "a bite, and it may not come up there or another is up: a draw") \
  X(snakeoid_comes_up, "snakeoid_wakes", "...or it comes up: its place kept, and no other may") \
  X(snakeoid_rises_dying, "snakeoid_wakes", "...dying: no records that hurt") \
  X(snakeoid_clears_piece, "snakeoid_hurt_made", "a piece of its track freed as it comes up or goes under") \
  X(snakeoid_queue_full, "snakeoid_hurt_made", "five jobs queued: a tick before its shake") \
  X(snakeoid_uploads_busy, "snakeoid_played", "the picture it wants waits for the uploads") \
  X(snakeoid_picture_up, "snakeoid_played", "a picture of it put up") \
  X(snakeoid_picture_mirrored, "snakeoid_played", "...mirrored, facing who it bites on its right") \
  X(snakeoid_blanks, "snakeoid_played", "picture nought: the layer blanked") \
  X(snakeoid_flashes, "snakeoid_played", "hit since its last flash: it flashes") \
  X(snakeoid_unflashes, "snakeoid_played", "...and two frames on, its colours back") \
  X(snakeoid_body_made, "snakeoid_body_made", "beside them: its body of four records") \
  X(snakeoid_strikes_low, "snakeoid_body_made", "...its mouth working, from a side below") \
  X(snakeoid_strikes_high, "snakeoid_body_made", "...from a side above") \
  X(snakeoid_strike_ends, "snakeoid_struck_low", "a draw under 15 on the right picture: its mouth stops early") \
  X(snakeoid_lunge_tells, "snakeoid_lunged", "a frame of its lunge with no bit of `$2F`: the box at its mouth told") \
  X(snakeoid_lunge_ends, "snakeoid_lunged", "its lunge's last picture over") \
  X(snakeoid_goes_under, "snakeoid_bitten", "room in the queue: it goes under") \
  X(snakeoid_sunk, "snakeoid_sunk", "under, back where it came up") \
  X(snakeoid_dies_waits, "snakeoid_dies_waited", "dying, and another is up: a frame's sleep") \
  X(snakeoid_dies_up, "snakeoid_dies_up", "dying, and up: twenty ticks to go") \
  X(snakeoid_dies_mosaic, "snakeoid_dies_ticked", "a tick from the fifth on: the mosaic grows first") \
  X(snakeoid_dies_queue_full, "snakeoid_dies_ticked", "...and five jobs are queued: a frame's sleep") \
  X(snakeoid_dies_bursts, "snakeoid_dies_ticked", "an even tick: a piece bursts off it") \
  X(snakeoid_dies_unflashes, "snakeoid_dies_ticked", "an odd tick: its own colours again") \
  X(snakeoid_died, "snakeoid_dies_left", "its load off and its thread ended") \
  /* The spray of the extinguisher and the flamethrower -- see port/spray.h. */ \
  X(spray_of_flame, "spray_starts", "its owner holds the flamethrower: flame") \
  X(spray_of_foam, "spray_starts", "...or anything else: the extinguisher's foam") \
  X(spray_grew, "spray_wakes", "a picture's frames are up: the next, for a frame longer") \
  X(spray_spent, "spray_wakes", "...and it was the last: it ends") \
  X(spray_met_ground, "spray_wakes", "ground where it would be shown: it ends") \
  X(spray_went_on, "spray_wakes", "a step further out from its owner, and shown there") \
  /* What weapons 7 to 11 send out -- see port/thrown.h. */                      \
  X(thrown_weapon_changed, "thrown_starts", "its owner holds a weapon before 7: the thread ends") \
  X(thrown_hit, "thrown_wakes", "its handler left something at `$3E`: it bursts") \
  X(thrown_ran_out, "thrown_wakes", "its sixty frames are up: it ends") \
  X(thrown_past_the_leash, "thrown_wakes", "further from a player than a thing may go: it ends") \
  X(thrown_landed, "thrown_wakes", "its height below nothing: it bursts") \
  X(thrown_over_the_ground, "thrown_wakes", "31 high or more: the ground is not asked about") \
  X(thrown_met_ground, "thrown_wakes", "...lower, and on ground that stops a shot: it bursts") \
  X(thrown_ground_clear, "thrown_wakes", "...or on ground that does not") \
  X(thrown_slows, "thrown_wakes", "its age has none of its row's bits: its rise is one less") \
  X(thrown_picture_stays, "thrown_wakes", "its picture has frames left") \
  X(thrown_next_picture, "thrown_wakes", "...or has none: the next") \
  X(thrown_first_picture_again, "thrown_wakes", "...or the first, after the last") \
  X(thrown_flags_set, "thrown_wakes", "a picture that sets bits of its record's flags") \
  X(thrown_flags_kept, "thrown_wakes", "...or keeps only some") \
  /* The giant ant's states -- see port/ant_states.h. */                        \
  X(ant_no_room_ground, "ant_asks_for_room", "solid ground at the top of the screen")         \
  X(ant_no_room_edge, "ant_asks_for_room", "...or that is past the level's edge")         \
  X(ant_picks_up, "ant_picks_up",           "somebody caught: a record for them, by their kind") \
  X(ant_puts_down, "ant_puts_down", "a killed one puts down who it holds")         \
  X(ant_walks,        "ant_walking",        "a step the way it faces") \
  X(ant_walk_refused, "ant_walking", "...refused, so it goes round")         \
  X(ant_goes_round, "ant_going_round", "a step along what stopped it")         \
  X(ant_turns_left, "ant_going_round", "nothing on its left any more: it turns that way")         \
  X(ant_turns_right, "ant_going_round", "the step refused: a quarter turn to its right")         \
  X(ant_circling, "ant_going_round", "five left turns running")         \
  X(ant_wanders_off, "ant_wanders_off", "one of the four straight ways, by a draw")         \
  X(ant_marches,      "ant_marching",       "a step the way it was sent") \
  X(ant_march_met_edge, "ant_marching", "...refused by the level's edge")         \
  X(ant_march_waits, "ant_marching", "...or by ground with nothing to leap")         \
  X(ant_nothing_leapable, "ant_marching", "no tile to leap, one ahead or two")         \
  X(ant_no_landing, "ant_marching", "a tile to leap, and solid ground past it")         \
  X(ant_leaps,        "ant_leaps",          "a leap begins") \
  X(ant_leaps_plain, "ant_leaps",           "...with no pictures of its own") \
  X(ant_lands_further, "ant_lands", "solid where it would land: 8 pixels on")         \
  /* The big figure's thread on level 25 -- see port/boss_thread.h. */          \
  X(boss_strides,     "boss_turn",          "its stride's next picture, every ninth frame") \
  X(boss_stride_waits, "boss_turn",         "...due, but the last picture has not gone up") \
  X(boss_picture_mirrored, "boss_turn",     "a picture drawn facing the other way") \
  X(boss_flashes,     "boss_turn_ends",     "hit since the last flash: three frames of other colours") \
  X(boss_flash_over,  "boss_turn_ends",     "...and its own colours back") \
  X(boss_paces,       "boss_choose",        "nothing in mind: east or west for up to 63 frames") \
  X(boss_rampages,    "boss_choose",        "a rampage begun, from whichever state") \
  X(boss_lines_up,    "boss_choose",        "it turns to a player, to go and spit at them") \
  X(boss_goes_to_point, "boss_going",       "a point to go to, put on its own grid") \
  X(boss_stamps,      "boss_stamping",      "36 frames of stamping begun") \
  X(boss_goes_home,   "boss_home",          "north or south to the row it started on") \
  X(boss_saw_no_player, "boss_pacing",      "what answered within reach was no player") \
  X(boss_turns_away,  "boss_rampaging",     "stuck on a step, so another way by a draw") \
  X(boss_stung_rampaging, "boss_rampaging", "hit while it rampaged: it goes for the nearer player") \
  X(boss_stuck_going, "boss_going",         "stuck on the way to its point") \
  X(boss_hops,        "boss_stamping",      "somebody right under it: a point a hop away") \
  X(boss_closes_in,   "boss_stamping",      "a player 104 to 119 away: it goes to them") \
  X(boss_stung_stamping, "boss_stamping",   "hit while it stamped: a rampage") \
  X(boss_stung_going_home, "boss_home",     "hit on the way home: a rampage") \
  X(boss_got_home,    "boss_home",          "on its row, and it chooses again") \
  X(boss_home_gives_up, "boss_home",        "too long getting home with a player within 120") \
  X(boss_goes_to_player, "boss_lining_up",  "stung, or the player is too close beside it to spit at") \
  X(boss_in_place,    "boss_lining_up",     "on the spot beside the player: the spit begins") \
  X(boss_lost_player, "boss_lining_up",     "no player in sight any more: a rampage") \
  X(boss_stuck_lining_up, "boss_lining_up", "no way to the spot: a rampage") \
  X(boss_heard,       "boss_spit_begins",   "its cry, on a level that has the sound") \
  X(boss_spits_one,   "boss_spitting",      "a spit aimed, and a record asked for") \
  X(boss_spit_no_slot, "boss_spitting",     "...but all four are out") \
  X(boss_spit_out_of_reach, "boss_spitting", "no player within 128 of its mouth") \
  X(boss_spits_all_out, "boss_spitting",    "four out already, counted before it looks for one") \
  X(boss_spits_again, "boss_spit_shows",    "the bottle's pictures done, and another to come") \
  X(boss_stops_spitting, "boss_stop_spitting", "the bottle put away and its first picture back") \
  X(boss_spit_bursts, "boss_spit_moves",    "a spit's flight ends and it bursts") \
  X(boss_spit_gone,   "boss_spit_moves",    "the burst's last picture shown: its record is freed") \
  X(boss_dies_spits_out, "boss_wakes",      "dead, with a spit still out: it goes on moving them") \
  X(boss_dies_paid,   "boss_wakes",         "dead, and whoever landed the last blow is paid") \
  X(boss_dies_unpaid, "boss_wakes",         "...or nobody is") \
  X(boss_death_waits, "boss_death_woke",    "its parts freed: on to a tick that is a multiple of 32") \
  X(boss_death_flashes, "boss_death_woke",  "...and there: fifteen flashes of the mosaic") \
  X(boss_flashes_over, "boss_flash_slept",  "the last flash: its plane cleared") \
  X(boss_dead,        "boss_mosaic_off_queued", "its load given back, and the thread's end") \
  X(boss_mosaic_job,  "boss_mosaic_job",    "the mosaic by the tick, as the big figure dies") \
  /* A record begun, and the neighbours -- see port/begin.h, neighbours.h. */   \
  X(record_begun,     "record_begin",       "a record at the page's place") \
  X(zombie_begun,     "zombie_begin",       "...and a zombie's made of it") \
  X(tough_zombie_begun, "zombie_tough_spawn", "...or the zombie with four hits' record") \
  X(neighbour_begun,  "neighbour_begin",    "a neighbour's record, and their handler") \
  X(record_ended,     "record_end",         "a thread's end: its weight given back and its record freed") \
  X(kill_scored,      "kill_scored",        "a thing a player killed: what it was worth, for them") \
  X(kill_by_nobody,   "kill_scored",        "...or nobody did, and it goes on to its end") \
  X(kill_counted,     "kill_counted",       "one more of its kind killed, and its last pictures") \
  X(death_pictures_begun,"death_pictures",  "a killed thing, off to be heard") \
  X(death_pictures_heard,"death_pictures_heard", "...and no longer touchable") \
  X(zombie_leave_unkilled,"zombie_leave",   "a zombie leaving that nobody killed") \
  X(zombie_leave_killed,"zombie_leave",     "...or one a player killed, and counted") \
  X(neighbour_cycle_shown, "neighbour_cycle", "the next of its pictures") \
  X(neighbour_cycle_went_round, "neighbour_cycle", "...which was the first again") \
  X(neighbour_cycle_told, "neighbour_cycle", "something has set its word: the ROM's") \
  X(tourists_stayed, "tourists_frame", "no room, or the word not set: they stay") \
  X(tourists_turned, "tourists_frame", "room in the level, and the word set: the ROM's") \
  X(neighbour_watch_at_ease, "neighbour_watch", "nothing near: the next picture") \
  X(neighbour_watch_cried, "neighbour_watch", "one of them within a hundred: the cry") \
  X(neighbour_watch_alarmed, "neighbour_watch", "...or alarm with no cry") \
  X(neighbour_watch_told, "neighbour_watch", "something has set its word: the ROM's") \
  X(neighbour_patient_shown, "neighbour_patient", "the next of its two pictures") \
  X(neighbour_patient_told, "neighbour_patient", "something has set its word: the ROM's") \
  X(neighbour_alarm_shown, "neighbour_alarm", "the next picture of the alarm") \
  X(neighbour_alarm_over, "neighbour_alarm", "all shown: back to looking") \
  X(neighbour_alarm_told, "neighbour_alarm", "something has set its word: the ROM's") \
  X(neighbour_sign_shown,"neighbour_sign_frame","the sign's other picture") \
  X(neighbour_sign_over,"neighbour_sign_frame","...and its turns are up") \
  X(neighbour_sign_told,"neighbour_sign_frame","something has set the word: the ROM's") \
  X(neighbour_rising, "neighbour_rise_frame","up a pixel, and more to go") \
  X(neighbour_risen,  "neighbour_rise_frame","...and the twentieth") \
  /* The weeds -- see port/weeds.h. */                                          \
  X(weed_grew,        "weed_frame",         "nobody near: an arm's turn") \
  X(weed_on_guard,    "weed_frame",         "a player near the root: on its guard") \
  X(weed_stood_down,  "weed_frame",         "on its guard, and the draw said grow again") \
  X(weed_resting,     "weed_frame",         "a pass of its rest") \
  X(weed_rested,      "weed_frame",         "...and the last") \
  X(weed_step_refused,"weed_frame",         "a step a player is near, or off the level") \
  X(weed_tip_moved,   "weed_frame",         "a step onto ground it cannot take: the tip moves") \
  X(weed_planted,     "weed_frame",         "a good step, and a tile planted") \
  X(weed_marked,      "weed_frame",         "the spot marked") \
  X(weed_clump,       "weed_frame",         "room for a clump") \
  X(weed_clump_tile,  "weed_frame",         "...and a tile of it planted") \
  X(weed_seed_flew,   "weed_seed_frame",    "a pass of its arc") \
  X(weed_seed_landed, "weed_seed_frame",    "...and below the ground: landed") \
  X(weed_seed_began,  "weed_seed_begin",    "its record, and where it is to come down") \
  X(weed_seed_came_down, "weed_seed_landed", "on the ground, and the box round it made") \
  X(weed_seed_told,   "weed_seed_told",     "its last pictures' list") \
  X(weed_seed_ended,  "weed_seed_end",      "its record freed, and the thread's end") \
  /* A player knocked back, and the decoy -- see port/lunge.h, decoy.h. */      \
  X(lunge_on,         "lunge_frame",        "a step back, against the way they face") \
  X(lunge_ran_out,    "lunge_frame",        "the fifteenth frame") \
  X(lunge_into_water, "lunge_frame", "water, and more of it further on: a leap into it") \
  X(lunge_water_shallow, "lunge_frame", "...or not, and the kick is over") \
  X(lunge_met_ground, "lunge_frame",        "ground in the way") \
  X(lunge_past_the_leash,"lunge_frame",     "the other player too far behind") \
  X(lunge_off_the_level,"lunge_frame",      "the level's edge") \
  X(lunge_met_a_thing,"lunge_frame",        "a thing in the way") \
  X(decoy_stood,      "decoy_frame",        "another ten frames of it") \
  X(monster_wall_again,"player_wall_woken", "back from a wall across, another wall going up or down") \
  X(decoy_moved,      "decoy_frame",        "a tile with bit 3, which moves it") \
  X(decoy_sounded,    "decoy_frame",        "its four pictures came round: the sound") \
  X(decoy_hit,        "decoy_frame",        "its word has gone negative: the ROM ends it") \
  X(decoy_ran_out,    "decoy_frame",        "its hundredth turn") \
  X(decoy_on_an_ending_tile,"decoy_frame",  "a tile that ends it") \
  X(colours_112_asked,"colours_112_ask",    "the sixteen colours' job queued") \
  /* Five small things -- see port/line.h, flinch.h, blinker.h, follower.h. */  \
  X(line_moved,       "line_step",          "a frame along a line") \
  X(line_stepped,     "line_step",          "...and a whole in a sum: a step that way") \
  X(flinch_next,      "flinch_frame",       "the next picture of the list, and its frames") \
  X(flinch_done,      "flinch_frame",       "...which was the last") \
  X(flinch_other_state,"flinch_frame",      "state $0C, whose pictures are further on") \
  X(flinch_begun,     "flinch_begin",       "the list for the way they face, and its first picture") \
  X(flinch_lone,      "flinch_begin",       "the pictures at $FD72: one of them, twelve frames") \
  X(hit_shrugged,     "player_hit",         "pictures in which nothing is taken") \
  X(hit_no_health,    "player_hit",         "no health to take") \
  X(hit_flinched,     "player_hit",         "one from their health, and on to the pictures") \
  X(hit_shown_the_other_way,"player_hit",   "...with the next bit set: the ROM's") \
  X(player_page_begun,"player_page_begin",  "a player's page cleared, and whose it is") \
  X(player_page_records, "player_page_records", "a player's two records set up") \
  X(player_page_records_armed, "player_page_records", "with a weapon chosen, and its pictures") \
  X(player_page_records_unarmed, "player_page_records", "...or none") \
  X(knock_busy,       "knock_look",         "a tile is being knocked down already") \
  X(knock_nothing,    "knock_look",         "the tile the fist is at is not one to knock down") \
  X(knock_begun,      "knock_look",         "...or is, and the thread that does it is asked for") \
  X(knock_thread_began, "knock_thread_begin", "a record under the place, and its sound") \
  X(knock_thread_swapping, "knock_thread_swap", "the block there, and its pair asked for") \
  X(knock_thread_swapped, "knock_thread_swapped", "the swap counted, and another may begin") \
  X(knock_thread_ended, "knock_thread_end",   "its load given back and its record freed") \
  /* $80:F366-$80:F451 small things a player's states do -- see port/player_small.h. */ \
  X(player_untouchable, "player_untouchable", "the record's collide id cleared") \
  X(player_touchable, "player_touchable",   "...and put back") \
  X(player_unhandled, "player_unhandled",   "the thread's handler taken away") \
  X(player_handled,   "player_handled",     "...and put back") \
  X(player_hands_swapped, "player_hands_swap", "what is in hand kept, and something else there") \
  X(player_hands_back, "player_hands_back", "...and what was kept in hand again") \
  X(player_spanned,   "player_span",        "how far a point is from the player, and which way") \
  X(weapon_away_kept, "weapon_away",        "state $0C: the weapon in hand stays drawn") \
  X(weapon_away_hidden, "weapon_away",      "...any other: not drawn") \
  X(fired_wait_moved, "fired_wait",         "the pad is held another way, and the wait is over") \
  X(fired_wait_done,  "fired_wait",         "...or the eighth tick is") \
  X(fired_wait_on,    "fired_wait",         "...or neither: another tick") \
  X(tile_search_resting, "tile_search",     "a player in state $06: not looked for") \
  X(tile_search_none, "tile_search",        "no tile in the list has the bit") \
  X(tile_search_found, "tile_search",       "one has, and its middle is the point") \
  X(blinker_turned,   "blinker_frame",      "the other picture, and its frames") \
  X(blinker_told,     "blinker_frame",      "...and something has set its word: the ROM's") \
  X(follower_this_side,"follower_place",    "put beside the point") \
  X(follower_other_side,"follower_place",   "...the other side of it") \
  X(follower_looks,   "follower_place",     "a sixteenth frame: the tile is looked at next") \
  X(follower_ended,   "follower_place",     "past the last place") \
  /* $82:EF4F a frame of level 37's thing -- see port/vampire.h. */              \
  X(vampire_came_on,   "vampire_frame",       "a pixel toward whoever is nearest") \
  X(vampire_backed_off,"vampire_frame",       "...or away, from too near") \
  X(vampire_circle_began,"vampire_frame",     "...or in between, and it starts to circle") \
  X(vampire_circled,   "vampire_frame",       "a place round the circle") \
  X(vampire_lapped,    "vampire_frame",       "...past the last, and round again") \
  X(vampire_lapped_back,"vampire_frame",      "...or past the first, going the other way") \
  X(vampire_circle_asks,"vampire_frame",      "a fourth frame: next it asks who is nearest") \
  X(vampire_circle_stayed,"vampire_frame",    "a lap done, and the draw says go on") \
  X(vampire_circle_off_level,"vampire_frame", "...or says stop, from a place off the level") \
  X(vampire_circle_bad_ground,"vampire_frame","...or over ground that will not do") \
  X(vampire_circle_left,"vampire_frame",      "...or from a place that will: it stops circling") \
  X(vampire_ask_same,  "vampire_frame",       "still nearest to the one it circles") \
  X(vampire_ask_other_far,"vampire_frame",    "...or someone else is, not near enough to matter") \
  X(vampire_ask_gone,     "vampire_frame",    "whoever it circled is gone: it comes at whoever is nearest") \
  X(vampire_ask_other_near,"vampire_frame",   "someone else has come near: it comes at whoever is nearest") \
  X(vampire_watched,   "vampire_frame",       "still, facing whoever is nearest") \
  X(vampire_watched_b, "vampire_frame",       "...and the same from the other state") \
  X(vampire_faced_left,"vampire_frame",       "...to the left of it, so drawn as it is") \
  X(vampire_faced_right,"vampire_frame",      "...to the right, so flipped") \
  X(vampire_struck_hit, "vampire_frame",     "hit while it faces whoever is nearest: it loses nine and is struck") \
  X(vampire_struck_alone, "vampire_frame",   "...or nobody is near enough, and it is struck all the same") \
  X(vampire_dart_lost, "vampire_frame",       "darting, nobody in reach: drawn, and struck") \
  X(vampire_dart_blocked, "vampire_frame",    "...or solid ground where the hop lands") \
  X(vampire_struck_shown, "vampire_struck_shown", "its pictures played, it comes at them again and its state goes on") \
  X(vampire_frame_ended,"vampire_frame",      "the loop's end") \
  X(vampire_held,      "vampire_frame",       "facing them from a third state, and set to be drawn") \
  X(vampire_blinked_on,"vampire_frame",       "at one of two places, drawn: an even frame") \
  X(vampire_blinked_off,"vampire_frame",      "...and not drawn: an odd one") \
  X(vampire_went_on,   "vampire_frame",       "watching: the draw says fire") \
  X(vampire_hid,       "vampire_frame",       "...or from the other state, says hide") \
  X(vampire_fired,     "vampire_frame",       "firing: the pictures the way it faces") \
  X(vampire_landing,   "vampire_frame",       "landed from the swoop: on to the state's first instruction") \
  X(vampire_dart_began,"vampire_frame",       "held: the draw says dart, and for how many hops") \
  X(vampire_dart_arrived,"vampire_frame",     "darting: near enough, so it watches again") \
  X(vampire_dart_spent,"vampire_frame",       "...or out of hops: the same") \
  X(vampire_hop_across,"vampire_frame",       "a hop across: they are further off that way") \
  X(vampire_hop_down,  "vampire_frame",       "...or up or down") \
  X(vampire_hop_began, "vampire_frame",       "clear ground where the hop lands") \
  X(vampire_hopped,    "vampire_frame",       "the third frame of a hop over: its place moved") \
  X(vampire_place_bad_ground,"vampire_frame", "hidden: the ground at the place drawn will not do") \
  X(vampire_place_off_level,"vampire_frame",  "...or the place is off the level") \
  X(vampire_came_back, "vampire_frame",       "...or it will do, and it comes back there") \
  X(vampire_place_nobody,"vampire_frame",     "...or nobody is in reach, and it comes back where it is") \
  /* $81:F98A the thing thrown in an arc -- see port/lob.h. */                  \
  X(lob_flew,         "lob_frame",          "a frame in the air") \
  X(lob_slowed,       "lob_frame",          "a fourth frame: the rise one less") \
  X(lob_picture_low,  "lob_frame",          "a ninth frame: the next picture") \
  X(lob_picture_high, "lob_frame",          "...of the four for high up") \
  X(lob_landed,       "lob_frame",          "below the ground: the ROM's") \
  X(lob_began,        "lob_begin",          "its record, thirty pixels up") \
  X(lob_came_down,    "lob_landed",         "on the ground, and off to be heard") \
  X(lob_burst,        "lob_burst",          "everything within forty pixels told") \
  X(lob_burst_again,  "lob_burst",          "...and told again a tick later") \
  X(lob_ended,        "lob_end",            "its weight given back") \
  /* $81:EBE2 -- weapon 5's shot, the bazooka's. */                              \
  X(shot5_entered,    "shot5_enter",        "its weight in the level's load, and its sound") \
  X(shot5_began,      "shot5_begin",        "its record, in front of whoever fired it") \
  X(shot5_first_slot, "shot5_begin",        "...counted against the first score slot") \
  X(shot5_second_slot, "shot5_begin",       "...or the second: two players") \
  X(shot5_aimed,      "shot5_aim",          "...at the weapon's mouth, with the picture for its way") \
  X(shot5_fired_clear, "shot5_aim",         "the ground where it was fired from clear: it sleeps") \
  X(shot5_fired_blocked, "shot5_aim",       "...or blocked, and it bursts before it flies") \
  X(shot5_flew,       "shot5_frame",        "a frame over a tile without bit 1") \
  X(shot5_flew_over,  "shot5_frame",        "...or over one with it and none of the three: one of sixty") \
  X(shot5_spent,      "shot5_frame",        "...the sixtieth, and it is gone") \
  X(shot5_struck,     "shot5_frame",        "a tile with bit 1 and one of the three: it stops") \
  X(shot5_blocked,    "shot5_frame",        "carry from the test: it stops, the tile left alone") \
  X(shot5_burst,      "shot5_burst",        "its record where it bursts") \
  X(shot5_broke,      "shot5_break",        "the block it struck, and its pair asked for") \
  X(shot5_broken_plain, "shot5_broken",     "the block counted, and fifty points") \
  X(shot5_broken_way, "shot5_broken",       "...a tile with bit 5, fired another way than two") \
  X(shot5_broken_hole, "shot5_broken",      "...or fired the way numbered two: `$82:DC57`") \
  X(shot5_done,       "shot5_done",         "no handler, and on to its end") \
  /* $80:F300 a pose's picture, called on its own -- see port/pose.h. */        \
  X(pose_show_set,    "pose_show",          "the entry's word set in the record's flags") \
  X(pose_show_masked, "pose_show",          "...or a mask, and its bits cleared") \
  /* $80:A4D9 a whole screen of tiles -- see port/screen_tiles.h. */            \
  X(screen_tiles_fill, "screen_tiles_fill", "31 rows of 32 tiles and a column of 32 copied to a buffer") \
  /* $82:B84A, $82:B8FB the text printer -- see port/text.h. */                 \
  X(text_print,       "text_print",         "a string at one place") \
  X(text_print_lines, "text_print_lines",   "strings each with its own place") \
  X(text_new_place,   "text_print_lines",   "a byte of $FF: a new place, and the string goes on") \
  X(text_char_drawn,  "text_print",         "a character's four tiles written") \
  X(text_char_skipped, "text_print",        "a byte under $2F, which draws nothing") \
  X(text_panel,       "text_panel",         "words over the status panel") \
  X(text_panel_new_place, "text_panel",     "...a byte of $FF: a new place") \
  X(text_panel_space, "text_panel",         "...a space, tile 0") \
  X(text_panel_low,   "text_panel",         "...a byte under $3A, its tile less $29") \
  X(text_panel_high,  "text_panel",         "...any other, its tile plus $4F") \
  X(text_panel_queued, "text_panel",        "...and the panel's upload queued") \
  X(text_panel_queue_full, "text_panel",    "...or the queue full") \
  /* A level's loads -- see port/loads.h. */                                    \
  X(tile_attrs_load,  "tile_attrs_load",    "a kilobyte of tile attributes copied") \
  X(palette_load,     "palette_load",       "the background's colours copied, twice") \
  X(palette_sprites_load, "palette_sprites_load", "the sprites' colours copied") \
  X(hud_reset,        "hud_reset",          "the HUD's shadow emptied") \
  /* $80:C34A, $82:8308, $80:9F62 three more jobs -- see port/dma.h. */        \
  X(colours_240_job, "colours_240_job", "the sprites' last sixteen colours sent") \
  X(hud_upload_job,   "hud_upload_job",     "the HUD's shadow sent to VRAM") \
  X(text_map_job,     "text_map_job",       "a screen's printed words sent to VRAM") \
  X(colours_112_job,  "colours_112_job",    "colours 112 to 127 sent") \
  X(vram_clear_more,  "vram_clear_job",     "a kilobyte zeroed, and more to do") \
  X(vram_clear_done,  "vram_clear_job",     "...or the last, at the top of VRAM") \
  X(vram_wiped,       "vram_wipe",          "three quarters of VRAM zeroed at once") \
  X(colours_job,      "colours_job",        "the level's colours sent, in two transfers") \
  /* $81:F380 the bubble gun's bubble -- see port/bubble.h. */                  \
  X(bubble_unfired,   "bubble_launch",      "fired from a tile that stops it: no bubble") \
  X(bubble_launched,  "bubble_launch",      "two of the budget, and on to ask for a record") \
  X(bubble_of_player, "bubble_dress",       "a player's: that side's muzzles and id") \
  X(bubble_of_other,  "bubble_dress",       "anyone else's: the first player's muzzles, and id $0B") \
  X(bubble_first_rose, "bubble_first",      "four frames as water to come") \
  X(bubble_first_stopped, "bubble_first",   "...or the muzzle is in a tile that stops it") \
  X(bubble_rose,      "bubble_rising",      "a step as water") \
  X(bubble_rising_stopped, "bubble_rising", "...into a tile that stops it") \
  X(bubble_formed,    "bubble_rising",      "the fourth step: a bubble, with a handler") \
  X(bubble_flew,      "bubble_flying",      "a step as a bubble") \
  X(bubble_stopped,   "bubble_flying",      "...into a tile that stops it") \
  X(bubble_spent,     "bubble_flying",      "...or its thirtieth") \
  X(bubble_hit,       "bubble_flying",      "it hit something: gone with no burst") \
  X(bubble_gone,      "bubble_gone",        "the burst shown: the budget back, and its record") \
  /* $81:B4EA the axe a doll throws -- see port/axe.h. */                       \
  X(axe_launched,     "axe_launch",         "two more of the budget, and on to ask for a record") \
  X(axe_dressed,      "axe_dress",          "the record given its place, picture, step and handler") \
  X(axe_goes_across,  "axe_dress",          "it has a step across, which adds to the set of pictures") \
  X(axe_goes_down,    "axe_dress",          "...and one down") \
  X(axe_turned,       "axe_frame",          "the turn's wait ran out: the next of four pictures") \
  X(axe_turned_round, "axe_frame",          "...and after the fourth, the first") \
  X(axe_flew,         "axe_frame",          "a step, with no tile in the way and inside the leash") \
  X(axe_stopped_ground, "axe_frame",        "a tile with bit 2, or the edge of the level") \
  X(axe_stopped_leash, "axe_frame",         "too far from the first player") \
  X(axe_shown_masked, "axe_frame",          "a frame whose mask is ANDed into the record's flags") \
  X(axe_shown_ored,   "axe_frame",          "...or ORed in") \
  X(axe_ended_stopped, "axe_frame",         "leaving because it was stopped") \
  X(axe_ended_hit,    "axe_frame",          "...or because it hit a second thing") \
  /* $81:B2B0 the doll's thread round its loop -- see port/doll.h. */          \
  X(doll_launched,    "doll_launch",        "24 of the budget, and on to ask for a record") \
  X(doll_dressed,     "doll_dress",         "both records and the page set up") \
  X(doll_arrived_unseen, "doll_dress",      "off the screen: no sound") \
  X(doll_arrived_unheard, "doll_dress",     "on it, but $1F52 is not 3: no sound") \
  X(doll_arrived_heard, "doll_dress",       "on it, and heard") \
  X(doll_opening,     "doll_frame",         "a frame in the opening state: on to play its pictures") \
  X(doll_opened,      "doll_opened",        "the pictures played: the leap out set up") \
  X(doll_destroyed,   "doll_end",           "leaving because it was hit: on to the score") \
  X(doll_left_quietly, "doll_end",          "...or because nobody was in reach") \
  X(doll_burst_plain, "doll_burst",         "176 times in 256 it leaves nothing") \
  X(doll_burst_flame, "doll_burst",         "...and 80 times the thread at $81:B664") \
  X(doll_gone,        "doll_gone",          "the budget back, and on to free the axe's record") \
  /* $81:B664 what a destroyed doll can leave -- see port/flame.h. */           \
  X(flame_launched,   "flame_launch",       "24 of the budget, and on to ask for a record") \
  X(flame_dressed,    "flame_dress",        "the record, the page and the handler") \
  X(flame_began,      "flame_begin",        "its first point to wander to") \
  X(flame_wandered_off, "flame_frame",      "a new point picked, 8 to 24 pixels off on each axis") \
  X(flame_goes_across, "flame_frame",       "the leg across is the longer, or as long: it is kept") \
  X(flame_goes_down,  "flame_frame",        "...or the leg down is") \
  X(flame_goes_nowhere, "flame_frame",      "both legs nothing, which only a chase's can be") \
  X(flame_wander_rested, "flame_frame",     "an even frame of the game: a wander does nothing") \
  X(flame_wander_stepped, "flame_frame",    "a pixel along the leg") \
  X(flame_wander_blocked, "flame_frame",    "...or solid ground there, and none") \
  X(flame_gave_up,    "flame_frame",        "no player within $D0: it ends") \
  X(flame_chase_began, "flame_frame",       "something within $30: after it") \
  X(flame_chase_stepped, "flame_frame",     "a pixel towards the target") \
  X(flame_chase_blocked, "flame_frame",     "...or solid ground there") \
  X(flame_chase_held_off, "flame_frame",    "...or the step would end within 9 pixels of it") \
  X(flame_turned,     "flame_frame",        "the picture's wait ran out: the next of four") \
  X(flame_shown_masked, "flame_frame",      "a frame whose mask is ANDed into the record's flags") \
  X(flame_shown_ored, "flame_frame",        "...or ORed in") \
  X(flame_trailed,    "flame_frame",        "a picture left behind it, in a free place") \
  X(flame_trail_full, "flame_frame",        "...or both places in use, and none") \
  X(flame_trail_changed, "flame_frame",     "a trail's picture changed, on its fourth frame") \
  X(flame_trail_gone, "flame_frame",        "a trail's 24 frames out, and its record given back") \
  X(flame_burned_out, "flame_frame",        "its 800 frames out: it ends") \
  X(flame_stayed,     "flame_frame",        "on to the next frame") \
  X(flame_trail_run_out, "flame_frame",     "leaving with a trail still showing: another frame off it at once") \
  X(flame_destroyed,  "flame_frame",        "leaving because it was hit: on to the score") \
  X(flame_left,       "flame_frame",        "...or for any other reason: the budget back, and its record") \
  X(flame_scored,     "flame_scored",       "one more destroyed, the budget back, and its record") \
  X(object_requests,  "object_resume",     "the object thread's handler left requests to serve") \
  X(object_list_end,  "object_polled",     "the object list ran out: next walk starts at the top") \
  X(object_give,      "object_polled",     "an object came into range and is given an actor") \
  X(object_free,      "object_polled",     "an object went out of range and its actor is freed") \
  X(actors_held,      "actors_checked",    "$80:9D5B said wait, so no entry this frame") \
  X(actors_nearer,    "actors_measured",   "an entry nearer than any this pass") \
  X(actors_none_near, "actors_checked",    "a pass ended with nobody within $100") \
  X(actors_pick,      "actors_checked",    "a pass ended and the nearest entry is started") \
  X(tile_anim_listed, "tile_anim_begin",   "a tile on the level's list is given a slot") \
  X(tile_anim_stepped, "tile_anim_resume", "a slot's count ran out and its next frame was read") \
  X(tile_anim_looped, "tile_anim_resume",  "a sequence ran out with $FFFF and started over") \
  X(tile_anim_stopped, "tile_anim_resume", "a sequence ran out with $FFFE and its slot stopped") \
  X(tile_anim_upload, "tile_anim_resume",  "a frame changed, so the upload job is queued") \
  X(tile_anim_ended,  "tile_anim_resume",  "every slot stopped, and the thread ends by RTL") \
  X(player_still,     "player_move",       "no movement handler at $2A this frame") \
  X(player_event,     "player_hurt",       "an event request in $50, handed to the ROM") \
  X(player_no_recovery, "player_hurt",     "$6A set, so the hit recovery count held") \
  X(player_recovered, "player_hurt",       "the hit recovery count ran out and was held at $FFFF") \
  X(player_level_won, "player_won",        "no neighbours left: on to ts_lost_check") \
  X(player_died,      "player_dead",       "no health left, and the ROM has the player die") \
  X(player_out_show,  "player_out_show",   "a player with none left: the list of pictures, once more") \
  X(walk_twice_stopped, "player_walk", "...and a door stopped the first walk") \
  X(walk_twice_resumed, "walk_door_woken", "back from a door that stopped the first of two walks: the second") \
  X(walk_twice,       "player_walk",       "$54 bit 15: the ROM walks twice") \
  X(walk_solid,       "player_walk",       "solid ground where the step lands") \
  X(walk_reaction,    "player_walk",       "...with a reaction of its own, so the ROM walks") \
  X(walk_edge_no_health, "player_walk",    "the water's edge, and a player with no health stays out") \
  X(walk_edge_busy,   "player_walk",       "...or one not in the ordinary state") \
  X(walk_edge_no_way, "player_walk",       "...or one facing nowhere") \
  X(walk_edge_dry,    "player_walk",       "...or one looking at no water") \
  X(walk_edge_tethered, "player_walk",     "...or at water too far from the other player") \
  X(walk_edge_jumped, "player_walk",       "...or the player jumps in, so the ROM walks") \
  X(walk_trampoline_busy, "player_walk",   "a trampoline's tile, and a player not in the ordinary state") \
  X(walk_trampoline_none, "player_walk",   "...or one in it, and no tile with bit 3 round them") \
  X(walk_trampoline_bounced, "player_walk", "...or one, and the player is on it") \
  X(walk_trampoline_bounced_again, "player_walk", "...and again on the other axis, the same frame") \
  X(walk_door_no_reach, "player_walk",     "a door's tile, and no tile to look at the way the player faces") \
  X(walk_door_not_there, "player_walk",    "...or one to look at, which is not a door") \
  X(walk_door_locked, "player_walk",       "...or a door, and nothing to open it: a thread begun") \
  X(walk_door_opened, "player_walk",       "...or a door and a key: it opens, and the walk stops at its block") \
  X(walk_door_b_no_reach, "player_walk",   "the skeleton key's door, and no tile to look at the way the player faces") \
  X(walk_door_b_not_there, "player_walk",  "...or one to look at, which is not that door") \
  X(walk_door_b_locked, "player_walk",     "...or that door, and no skeleton key: a thread begun") \
  X(walk_door_b_opened, "player_walk",     "...or a skeleton key: it opens, and the walk stops at its block") \
  X(walk_fourth_no_reach, "player_walk",   "the fourth reaction, and no tile to look at the way the player faces") \
  X(walk_fourth_not_there, "player_walk",  "...or one to look at, which is not its tile") \
  X(walk_fourth_broken, "player_walk",     "...or its tile: it breaks open, and the walk stops at its block") \
  X(fourth_prize_none, "ts_fourth_prize",  "the fourth's tile broken, and the draw leaves nothing") \
  X(fourth_prize_item, "ts_fourth_prize",  "...or a thing, put back in the level's list") \
  X(fourth_prize_beside, "ts_fourth_prize", "...or a thread beside the player, who faces the right way for it") \
  X(fourth_prize_away, "ts_fourth_prize",  "...or would, but the player faces the wrong way") \
  X(walk_resumed_across, "player_walk",    "a walk back from a door's block, which stopped it across") \
  X(walk_resumed_up_down, "player_walk",   "...or up or down") \
  X(walk_square_known, "player_walk",      "the fifth reaction: a square it has already") \
  X(walk_square_begun, "player_walk",      "...or a new one, and a thread begun for it") \
  X(walk_square_full, "player_walk",       "...or a new one, and five others in the way") \
  X(walk_tethered,    "player_walk",       "too far from the other player to step there") \
  X(walk_obstructed,  "player_walk",       "someone standing where the step lands") \
  X(walk_overlapping, "player_walk",       "...and where the player stands too, so the step goes ahead") \
  X(walk_off_map,     "player_walk",       "a step off the map") \
  X(monster_walked,   "monster_walk",      "the potion's monster walked") \
  X(monster_walk_obstructed, "monster_walk", "someone standing where its step lands") \
  X(monster_walk_wall_still, "monster_walk", "a wall it pushes against, with no direction held: only solid") \
  X(monster_wall_resumed_across, "player_wall_woken", "back from a wall's pictures across: the other axis") \
  X(monster_wall_resumed_up_down, "player_wall_woken", "...or up or down: the walk is over") \
  X(monster_walk_broke_wall, "monster_walk", "...or with one: its sound and pictures, and the walk stops at them") \
  X(stuck_walked,     "stuck_walk",        "a player stuck in slime walked") \
  X(stuck_walk_solid, "stuck_walk",        "solid ground it cannot cross") \
  X(stuck_walk_crossed, "stuck_walk",      "solid ground it can") \
  X(stuck_walk_obstructed, "stuck_walk",   "someone standing where its step lands") \
  X(swim_walked,      "swim_walk",         "a player in water swam") \
  X(swim_not_water,   "swim_walk",         "no water where the step lands") \
  X(swim_bank_solid,  "swim_walk",         "...and the bank the way they face is solid") \
  X(swim_reached_bank, "swim_walk",        "...or clear, and the player climbs out") \
  X(swim_tethered,    "swim_walk",         "too far from the other player to swim there") \
  X(swim_off_map,     "swim_walk",         "a stroke off the map") \
  /* Vblank jobs, which write the PPU. */                                      \
  X(vram_flush_held,  "vram_queue_flush",  "$26 bit 14 set: the queue held back a frame") \
  X(vram_flush_empty, "vram_queue_flush",  "nothing queued")                   \
  X(vram_flush_sent,  "vram_queue_flush",  "the queue sent and emptied")       \
  X(upload_frames,    "sprite_upload_flush", "sprite frames sent ahead of OAM") \
  X(upload_oam_only,  "sprite_upload_flush", "no frames queued: OAM alone")    \
  X(boss_plane_shown, "camera_scroll_job", "the big figure's plane in reach: both scrolls written") \
  X(boss_plane_x_out, "camera_scroll_job", "x out of reach: both scrolls parked") \
  X(boss_plane_y_out, "camera_scroll_job", "y out of reach: x written, then both parked") \
  X(boss_bg_dma_empty, "boss_bg_dma",      "queued with no rows left to send") \
  X(boss_bg_dma_sent, "boss_bg_dma",       "the big figure's rows sent and the queue emptied") \
                                                                                \
  /* $80:BC7F actor_depth_sort. */                                             \
  X(sort_key_first,   "actor_depth_sort",   "ACTOR_SORT_FIRST decided the order") \
  X(sort_key_y,       "actor_depth_sort",   "the Y key decided the order")      \
  X(sort_swap_head,   "actor_depth_sort",   "the list head itself moved")       \
  X(sort_swap_mid,    "actor_depth_sort",   "two records swapped mid-list")     \
                                                                                \
  /* $80:BCE2 actor_cull. */                                                   \
  X(cull_undrawn,     "actor_cull",         "a record with ACTOR_DRAW clear")   \
  X(cull_screen,      "actor_cull",         "a screen-space record, exempt from the camera window") \
  X(cull_offscreen,   "actor_cull",         "a record culled by the camera window") \
                                                                                \
  /* $80:BEC9 actor_overlap_pass. */                                           \
  X(overlap_no_id,    "actor_overlap_pass", "a visible record with no collision id") \
  X(overlap_same_id,  "actor_overlap_pass", "a pair sharing a collision id, skipped") \
  X(overlap_near_x,   "actor_overlap_pass", "a pair within 8 px on X")          \
  X(overlap_hit,      "actor_overlap_pass", "a pair inside the box on both axes — a real collision") \
                                                                                \
  /* $80:BE8F actor_collide_notify — the dispatch a hit ends with. */           \
  X(collide_none,     "actor_collide_notify", "a collision neither actor had registered a handler for") \
  X(collide_handler,  "actor_collide_notify", "a collision that entered at least one actor's handler") \
  X(collide_unported, "actor_collide_notify", "a collision whose handler the port does not have — declined") \
                                                                                \
  /* $80:8480 thread_call_handler — the door into actor behaviour. */          \
  X(handler_none,     "thread_call_handler", "a dispatch to a slot with no handler registered") \
  X(handler_ported,   "thread_call_handler", "a dispatch the port entered itself") \
  X(handler_unported, "thread_call_handler", "a dispatch to a handler address the port does not have") \
  X(handler_park,     "thread_call_handler", "a handler returned carry set and its thread was parked") \
                                                                                \
  /* $80:F7F7 player_collide, and the hit path at $80:F950. */                  \
  X(player_ignore,    "player_collide",      "the player told about an id of its own side, which it ignores") \
  X(player_no_effect, "player_collide",      "an id whose jump-table entry is a bare RTS") \
  X(player_hurt_entry,"player_collide",      "an id that dispatched to $80:F950, the hit path") \
  X(player_unported,  "player_collide",      "an id whose jump-table entry is not ported — declined") \
  X(hurt_state_immune,"player_collide",      "the player's state already ignores collisions") \
  X(hurt_weapon_immune,"player_collide",     "the one weapon that turns a hit aside, with $1E set") \
  X(hurt_iframes,     "player_collide",      "a hit inside the recovery window, ignored") \
  X(hurt_taken,       "player_collide",      "a hit the player actually took")   \
  X(player_sfx_only,  "player_collide",      "an id whose entire reaction is a sound effect") \
  X(player_pickup_entry,"player_collide",    "an id that dispatched to $80:F87B, a pickup") \
  X(player_item_entry,"player_collide",      "an id that dispatched to $80:F8D6, the other pickup") \
  X(player_spawn_0,   "player_collide",      "id $2D: spawn $82:E0B4 kind 0, and bump a counter") \
  X(player_spawn_1,   "player_collide",      "id $2E: kind 1, and a counter that stops at five") \
  X(spawn_count_capped,"player_collide",     "...that counter already at five, so nothing stored") \
  X(player_spawn_2,   "player_collide",      "id $2F: kind 2, and $0500 of score") \
  X(player_spawn_3,   "player_collide",      "id $30: kind 3, and $1000 of score") \
  X(player_heal_entry,"player_collide",      "id $27: three health back") \
  X(player_state_gate,"player_collide",      "$80:F9AE: the entry that gates on the player's state") \
  X(player_state_ignored,"player_collide",   "...state 2 or 4, which ignore collisions outright") \
  X(state_tail_recovering,"player_state_tail","$80:DC09 declined: still inside the hurt window") \
  X(state_tail_busy,  "player_state_tail",   "...declined: the player is in a state other than 0") \
  X(state_tail_sentinel,"player_state_tail", "...declined: $10 held the $FD72 sentinel") \
  X(state_tail_queued,"player_state_tail",   "...and the one path that writes: $80:DC1E queued") \
  X(heal_at_full,     "player_collide",      "...refused, because health was already ten") \
  X(heal_capped,      "player_collide",      "...ceilinged, because three would have overshot") \
                                                                                \
  /* $80:F87B player_pickup — the player's side of taking an item. */            \
  X(pickup_taken,     "player_pickup",       "an item added to a player's inventory") \
  X(pickup_capped,    "player_pickup",       "a counter that hit the $0999 ceiling") \
  X(pickup_digit_carry,"player_pickup",      "a pickup whose BCD addition needed a decimal adjust") \
  X(pickup_autoselect,"player_pickup",       "a pickup by a player holding no weapon, which selects one") \
                                                                                \
  /* $80:F8D6 player_item_pickup — the same four decisions over the items. */    \
  X(item_taken,       "player_item_pickup",  "an item added to a player's item array") \
  X(item_pickup_capped,"player_item_pickup", "a counter that hit the $0099 ceiling") \
  X(item_digit_carry, "player_item_pickup",  "an item whose BCD addition needed a decimal adjust") \
  X(item_autoselect,  "player_item_pickup",  "a pickup by a player holding no item, which selects one") \
                                                                                \
  /* $80:EA63 weapon_select_next, and $80:EA4B under it. */                      \
  X(weapon_none_held, "weapon_select_next",  "a search that began with nothing selected, so from slot 0") \
  X(weapon_scan_empty,"weapon_select_next",  "an inventory slot the search found empty") \
  X(weapon_scan_wrap, "weapon_select_next",  "a search that ran off the end of the inventory and wrapped") \
  X(weapon_none_found,"weapon_select_next",  "fifteen tries and every slot empty") \
  X(weapon_unchanged, "weapon_select_next",  "the search settled on the weapon already held — B with one weapon") \
  X(weapon_changed,   "weapon_select_next",  "a different weapon selected")      \
  X(weapon_no_data,   "weapon_select_next",  "...to nothing at all, so $80:EA4B returned at once") \
                                                                                \
  /* $80:EAA8 item_select_next — the same search over the shorter array. */      \
  X(item_none_held,   "item_select_next",    "a search that began with nothing selected, so from slot 0") \
  X(item_scan_empty,  "item_select_next",    "an item slot the search found empty") \
  X(item_scan_wrap,   "item_select_next",    "a search that ran off the end of the items and wrapped") \
  X(item_none_found,  "item_select_next",    "thirteen tries and every slot empty") \
  X(item_unchanged,   "item_select_next",    "the search settled on the item already held — A with one item") \
  X(item_changed,     "item_select_next",    "a different item selected")        \
                                                                                \
  /* $81:8888 enemy_collide, and the death at $81:8727. */                      \
  X(enemy_ignore,     "enemy_collide",       "an enemy told about an id of the other side, which it ignores") \
  X(enemy_act,        "enemy_collide",       "an enemy told about a hit of its own side") \
  X(enemy_hit_special,"enemy_collide",       "one of the two ids with a routine of its own — declined") \
  X(enemy_died,       "enemy_collide",       "a hit that took an enemy's last health") \
  X(enemy_no_damage,  "enemy_collide",       "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(enemy_survived,   "enemy_collide",       "an enemy that lived through a hit")                                                                                   /* $81:8506 enemy_survived_react — the splice into a parked stack. */           X(react_already,    "enemy_survived_react","a second hit while the flash from the first is still on")   X(react_splice,     "enemy_survived_react","a JSL frame written into a suspended thread's stack") \
                                                                               \
  X(shot_expire,      "shot_collide",        "a shot that hit something and is ending") \
  X(shot_expire_zero, "shot_collide",        "...on id 0, the one path that runs no CMP at all") \
  X(shot_pass,        "shot_collide",        "an id a shot flies straight through") \
                                                                                \
  /* $83:A364 victim_collide — eight ids, eight endings. */                      \
  X(victim_latched,   "victim_collide",      "a victim whose fate was already settled, so this is ignored") \
  X(victim_claim_a,   "victim_collide",      "one side claimed a victim — $18 latched with bit 15 clear") \
  X(victim_claim_b,   "victim_collide",      "the other side claimed one — $18 latched $8000") \
  X(victim_event_2,   "victim_collide",      "id $0B, which has an ending to itself") \
  X(victim_event_3,   "victim_collide",      "one of the three ids that share the give-up code") \
  X(victim_keep_id,   "victim_collide",      "...with $26 set, the one path that leaves the collision id alone") \
  X(victim_event_4,   "victim_collide",      "id $34, which has an ending to itself") \
  X(victim_event_ff,  "victim_collide",      "id $FF, the only ending that is not a small integer") \
  X(victim_ignore,    "victim_collide",      "an id a victim has no reaction to at all") \
                                                                                \
  /* $80:CAEE object_collide — the object manager's side of a pickup. */         \
  X(object_spent,     "object_collide",      "an object already taken this frame, so its id is gone") \
  X(object_taken,     "object_collide",      "one of the three ids that pick an object up") \
  X(object_ignore,    "object_collide",      "an id that touches an object without taking it") \
                                                                                \
  /* $81:C4A6 ant_collide — the second enemy subsystem. */                      \
  X(ant_ignore_low,      "ant_collide",      "an id below the object range, which it ignores") \
  X(ant_ignore_high, "ant_collide",          "an id above the object range and below a shot's") \
  X(ant_take,         "ant_collide",         "an object taken out from under whoever else wanted it") \
  X(ant_latched,      "ant_collide",         "...refused, because something already happened to this one") \
  X(ant_latch_alt,"ant_collide",             "...latching $46 rather than $42, on the one value that redirects") \
  X(ant_hit,          "ant_collide",         "a weapon shot, which is the only id it takes damage from") \
  X(ant_special,      "ant_collide",         "id $5D, which goes to $81:BB05, the ant's own freeze") \
  X(hover_hit_ignore, "hover_collide",       "an id below $5C, ignored") \
  X(hover_hit_freeze, "hover_collide",       "id $5D, to enemy_freeze") \
  X(hover_hit_died,   "hover_collide",       "a hit that killed it") \
  X(hover_hit_no_damage,"hover_collide",     "a hit that took nothing") \
  X(hover_hit_survived,"hover_collide",      "a hit it survived, through $81:8506") \
  X(ant_freeze_counting,"ant_collide",       "...a hit short of the fifth, which only bumps the counter") \
  X(ant_freeze_already,"ant_collide",        "...the fifth or later, refused because its record's attribute word is set") \
  X(ant_freeze_took,  "ant_collide",         "...a hit that froze the ant") \
  X(ant_died,         "ant_collide",         "a hit that took its last health") \
  X(ant_fatal_id, "ant_collide",             "...id $5E, which skips the subtraction and dies outright") \
  X(ant_no_damage,"ant_collide",             "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(ant_survived, "ant_collide",             "one that lived through a hit")   X(ant_react_already,"ant_survived_react","a second hit while ACTOR_ATTR still holds the first")           X(ant_react_splice,"ant_survived_react","a JSL frame written into a suspended thread's stack")         \
  X(ant_kill_award,"ant_collide",            "$81:BBEB paid out; its guard is the parked id being zero") \
  X(ant_kill_free,"ant_collide",             "...and that guard refusing — killed by something with no id, so worth nothing") \
                                                                                \
  /* $81:B41C enemy_b41c_collide — the third copy of the same subsystem. */      \
  X(b41c_ignore,      "enemy_b41c_collide",  "an id below a weapon shot's, which it ignores") \
  X(b41c_act,         "enemy_b41c_collide",  "a weapon shot, the only id it reacts to") \
  X(b41c_hit_special, "enemy_b41c_collide",  "id $5E or $5D, each with a routine of its own — declined") \
  X(b41c_special_grounded,"enemy_b41c_collide","id $61 while on the ground, which queues $81:B16E instead of damage") \
  X(b41c_special_airborne,"enemy_b41c_collide","...id $61 in the air, which falls through and takes the damage") \
  X(b41c_hit,         "enemy_b41c_collide",  "the damage path, which raises the hit flag its body reads") \
  X(b41c_died,        "enemy_b41c_collide",  "a hit that took its last health — and awards nothing") \
  X(b41c_no_damage,   "enemy_b41c_collide",  "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(b41c_survived,    "enemy_b41c_collide",  "one that lived through a hit")    \
                                                                                \
  /* $81:CDDE enemy_cdde_collide — a fourth handler, and a different shape. */   \
  X(cdde_ignore,      "enemy_cdde_collide",  "an id below a weapon shot's — which still clears the parked id") \
  X(cdde_unmatched,   "enemy_cdde_collide",  "a shot it does not recognise, off the end of the three comparisons") \
  X(cdde_counted,     "enemy_cdde_collide",  "id $64 or $6F, which it only tallies") \
  X(cdde_survived,    "enemy_cdde_collide",  "a damaging hit its countdown absorbed") \
  X(cdde_killed_reacting,"enemy_cdde_collide","...the last one, but it was already reacting, so it is only tallied") \
  X(cdde_react_begin, "enemy_cdde_react",    "the flash: its next-routine pointer swapped for $81:CC2F") \
                                                                                \
  /* $81:B592 enemy_b592_collide — twenty-four bytes, and no weapon in sight. */ \
  X(b592_ignore,      "enemy_b592_collide",  "an id that is neither $07 nor $08") \
  X(b592_survived,    "enemy_b592_collide",  "a touch its countdown absorbed")   \
  X(b592_exhausted,   "enemy_b592_collide",  "the touch that took the last of it") \
                                                                                \
  /* $81:C440 — the same routine one stage earlier. Only the two branches that \
     differ from $81:C4A6's are marked; everything else is one shared body. */   \
  X(c440_special,     "ant_c440_collide","id $5D, which goes to $81:847E rather than $81:BB05 — declined")     \
  X(c440_survived,    "ant_c440_collide","a survivor, which flashes through $81:8506 rather than $81:BAB3")     \
                                                                                \
  /* $80:F9BE and $80:F979 — two more of the player table's state-gate group. */ \
  X(player_queue_entry,"player_collide",     "id $0A: $80:F9BE, the state gate with its store inlined") \
  X(player_queue_ignored,"player_collide",   "...state 2 or 4, so nothing is queued") \
  X(player_queue_next,"player_collide",      "...and the store: $80:F9D0 queued, which costs a point of health") \
  X(player_hurt_alt,  "player_collide",      "id $0B: $80:F979, the second kind of hit") \
  X(player_hurt_alt_recovering,"player_collide","...inside the invulnerability window, so it does not land") \
  X(player_hurt_alt_ignored,"player_collide","...state 2, 4 or $0E, the only entry with a third") \
  X(player_hurt_alt_taken,"player_collide",  "...and the hit itself: ACTOR_DP_EVENT $C000, timer back to $30") \
                                                                                \
  /* $81:D7F6 enemy_d7f6_collide — level 17's, and the fifth copy of $81:8888. */ \
  X(d7f6_ignore,      "enemy_d7f6_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(d7f6_hit,         "enemy_d7f6_collide",  "a weapon shot, and the id parked for the body's award to read") \
  X(d7f6_fatal_id,    "enemy_d7f6_collide",  "id $5E, which reaches the death tail without subtracting") \
  X(d7f6_special,     "enemy_d7f6_collide",  "id $5D, which JMLs to $81:847E — declined") \
  X(d7f6_died,        "enemy_d7f6_collide",  "a hit that took its last health, which is usually the first") \
  X(d7f6_no_damage,   "enemy_d7f6_collide",  "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(d7f6_survived,    "enemy_d7f6_collide",  "one that lived through a hit — on one health, so it took no damage") \
  /* $81:E6E4 enemy_e6e4_collide — the tenth copy, shared by two behaviours. */ \
  X(e6e4_airborne,    "enemy_e6e4_collide",  "ACTOR_Z non-zero: off the ground, so every collision is refused") \
  X(e6e4_ignore,      "enemy_e6e4_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(e6e4_hit,         "enemy_e6e4_collide",  "a weapon shot, and the id parked at $22 for the body's award") \
  X(e6e4_bubble,      "enemy_e6e4_collide",  "id $5E, which JMLs to $81:83C6 — the bubble tail") \
  X(e6e4_freeze,      "enemy_e6e4_collide",  "id $5D, which JMLs to $81:847E") \
  X(e6e4_died,        "enemy_e6e4_collide",  "a hit that took its last health, of the three it starts with") \
  X(e6e4_no_damage,   "enemy_e6e4_collide",  "a hit whose damage-table entry is zero") \
  X(e6e4_survived,    "enemy_e6e4_collide",  "one it lived through, and the only path that stores health") \
                                                                                \
  /* $81:990B enemy_990b_collide — the eleventh copy, and the two-pool one. */   \
  X(d990b_ignore,     "enemy_990b_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(d990b_hit,        "enemy_990b_collide",  "a weapon shot, with the id parked at $2E") \
  X(d990b_bubble,     "enemy_990b_collide",  "id $5E, which JMLs to $81:83C6 with nothing in front of it") \
  X(d990b_freeze_peer,"enemy_990b_collide",  "id $5D with a companion record at $40, whose collision id is cleared") \
  X(d990b_freeze_alone,"enemy_990b_collide", "...or $40 is $FFFF, and the freeze touches only this page") \
  X(d990b_died,       "enemy_990b_collide",  "a hit that took its last health — the one death in the family that decrements nothing") \
  X(d990b_no_damage,  "enemy_990b_collide",  "a hit whose damage-table entry is zero, so neither pool moves") \
  X(d990b_staggered,  "enemy_990b_collide",  "it lived, and the same damage emptied the second pool at $4A") \
  X(d990b_survived,   "enemy_990b_collide",  "...or it did not, and the ordinary survivor's splice runs") \
  X(d990b_stagger_already, "enemy_990b_stagger", "already flashing, so the emptied pool posts nothing at all") \
  X(d990b_stagger_posted,  "enemy_990b_stagger", "...or it is not, and $81:9643 is parked in $12 for the body to find") \
  X(d990b_spin_ignore,"enemy_990b_spin_collide", "the same id test again, from the handler that answers during the spin") \
  X(d990b_spin_hit,   "enemy_990b_spin_collide", "...or a weapon shot, which flashes it and takes nothing off either pool") \
                                                                                \
  /* $81:9B6B enemy_9b6b_collide — level 21's, and the sixth copy of $81:8888. */ \
  X(d9b6b_ignore,     "enemy_9b6b_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(d9b6b_hit,        "enemy_9b6b_collide",  "a weapon shot, with the id parked at $30") \
  X(d9b6b_fatal_id,   "enemy_9b6b_collide",  "id $5E, the bubble gun, counted at $7E:1FDC before the splice") \
  X(d9b6b_bubble_slot_0, "enemy_9b6b_bubble", "...credited to the first player's MARTIAN BUBBLED tally") \
  X(d9b6b_bubble_slot_1, "enemy_9b6b_bubble", "...or to the second's")            \
  X(d9b6b_special,    "enemy_9b6b_collide",  "id $5D, which JMLs to $81:847E — declined") \
  X(d9b6b_died,       "enemy_9b6b_collide",  "a hit that took its last health, which awards nothing") \
  X(d9b6b_no_damage,  "enemy_9b6b_collide",  "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(d9b6b_survived,   "enemy_9b6b_collide",  "one that lived through a hit") \
                                                                                \
  /* $81:F534 actor_f534_collide — five ids, one store, and a guard on two. */    \
  X(f534_latch,       "actor_f534_collide",  "id $01, $03 or $04, latched unconditionally") \
  X(f534_latch_guarded,"actor_f534_collide", "id $05 or $06 with the guard word at four, so also latched") \
  X(f534_guard_refused,"actor_f534_collide", "...and the guard refusing, which is the store being skipped") \
  X(f534_ignore,      "actor_f534_collide",  "an id it has no reaction to at all") \
                                                                                \
  /* $83:A264 victim_a264_collide — victim_collide's sibling one page over. */    \
  X(a264_give_up,     "victim_a264_collide", "id $FF, $03 or $04: the ending that is not a rescue") \
  X(a264_claim_a,     "victim_a264_collide", "id $05 — one side claimed it, $18 latched with bit 15 clear") \
  X(a264_claim_b,     "victim_a264_collide", "id $06 — the other side, $18 latched $8000") \
  X(a264_ignore_named,"victim_a264_collide", "id $02 or $5E, ignored by name rather than by falling through") \
  X(a264_ignore_low,  "victim_a264_collide", "anything else below a weapon shot") \
  X(a264_shot_clears, "victim_a264_collide", "a weapon shot, which *clears* the event word instead of setting one") \
  X(a264_flag_set,    "victim_a264_collide", "$81:8191 setting its byte in the array at $7E:605A") \
  X(a264_flag_none,   "victim_a264_collide", "...refused, because the index word held $FFFF") \
                                                                                \
  /* $81:9063 enemy_9063_collide — level 5's, the seventh copy of $81:8888. */    \
  X(d9063_ignore,     "enemy_9063_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(d9063_hit,        "enemy_9063_collide",  "a weapon shot, with the id parked at $30") \
  X(d9063_fatal_id,   "enemy_9063_collide",  "id $5E, a bare JML to $81:83C6 — declined") \
  X(d9063_special,    "enemy_9063_collide",  "id $5D, which JMLs to $81:847E — declined") \
  X(d9063_died,       "enemy_9063_collide",  "a hit that took its last health, which awards nothing") \
  X(d9063_no_damage,  "enemy_9063_collide",  "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(d9063_survived,   "enemy_9063_collide",  "one that lived through a hit") \
                                                                                \
  /* $81:AC92 enemy_ac92_collide — level 49's, the ninth copy of $81:8888. */     \
  X(dac92_ignore,     "enemy_ac92_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(dac92_hit,        "enemy_ac92_collide",  "a weapon shot, with the id parked at $3E") \
  X(dac92_special,    "enemy_ac92_collide",  "id $5E, a bare JML to $81:83C6 — declined") \
  X(dac92_freeze,     "enemy_ac92_collide",  "id $5D, which leaves through enemy_freeze") \
  X(dac92_fatal_id,   "enemy_ac92_collide",  "id $67, which dies outright with no subtraction") \
  X(dac92_died,       "enemy_ac92_collide",  "a hit that took its last health, which awards nothing") \
  X(dac92_no_damage,  "enemy_ac92_collide",  "a hit whose damage-table entry is zero — no shot can carry one here") \
  X(dac92_survived,   "enemy_ac92_collide",  "one that lived through a hit") \
                                                                                \
  /* $81:845E actor_845e_collide — thirty-two bytes and no stores at all. */      \
  X(d845e_park_named, "actor_845e_collide",  "id $03, $05 or $06, matched unmasked — the thread parks") \
  X(d845e_ignore,     "actor_845e_collide",  "an id below a weapon shot's, which leaves it running") \
  X(d845e_pass,       "actor_845e_collide",  "id $5E, the one weapon it does not stop for") \
  X(d845e_park,       "actor_845e_collide",  "any other weapon, which parks the thread") \
                                                                                \
  /* $81:F6A3 shot_f6a3_collide — the shot handler four weapons share. */        \
  X(f6a3_record,      "shot_f6a3_collide",   "id $01, $03 or $04, the three the shot's body is told about") \
  X(f6a3_ignore,      "shot_f6a3_collide",   "any other id, which the shot flies straight through") \
  X(f4ef_player,      "actor_f4ef_collide",  "id $05 or $06 — one of the two players, and nothing else counts") \
  X(f4ef_ignore,      "actor_f4ef_collide",  "any other id, which this actor does not notice at all") \
  X(player_gate_e331, "player_collide",      "id $35: $80:F999, the state gate before $80:E331") \
  X(player_gate_e331_ignored, "player_collide", "...in state 2, 4 or $0C, where it does nothing") \
  X(player_gate_e331_taken, "player_collide", "...in any other: the pose at $80:E33E, and no more hits") \
  X(player_exit_queued, "player_collide",    "id $37, the exit door: the pose that leaves by it is queued") \
  X(exit_door_ignore, "exit_door_collide",   "not a player: the door takes no notice") \
  X(exit_door_same_player, "exit_door_collide", "the player who touched a door last, again") \
  X(exit_door_new_player, "exit_door_collide", "another player: counted, and the door's thread woken") \
  X(f25d_outright,    "actor_f25d_collide",  "id $61, which counts its state down whatever hits are left") \
  X(f25d_ignore,      "actor_f25d_collide",  "an id below $5C that is not 3 or 4") \
  X(f25d_hit,         "actor_f25d_collide",  "a hit, and one fewer it can take") \
  X(f25d_last_hit,    "actor_f25d_collide",  "...the one that took the count below zero") \
  X(f8fc_touched,     "actor_f8fc_collide",  "id 1, 3, 4 or $35, remembered at $1C") \
  X(f8fc_ignore,      "actor_f8fc_collide",  "any other id") \
                                                                                \
  /* $82:DEEB and $82:F1C2 — seven bytes and thirty-six. */                      \
  X(deeb_stop,        "actor_deeb_collide",  "id $FF, which latches itself and parks the thread") \
  X(deeb_ignore,      "actor_deeb_collide",  "any other id, which it does nothing about") \
  X(f1c2_act_id,      "actor_f1c2_collide",  "id $01, $05 or $06 — one of the three it answers by name") \
  X(f1c2_act_shot,    "actor_f1c2_collide",  "...or anything at or above a weapon shot, once masked") \
  X(f1c2_ignore,      "actor_f1c2_collide",  "an id below a shot's — the one exit of the four that clears carry") \
                                                                                \
  /* $82:9660 boss_9660_collide — level 25's, and the first in bank $82. */      \
  X(boss_invulnerable,"boss_9660_collide",   "its own record wearing id $09, which refuses every hit") \
  X(boss_flashing,    "boss_9660_collide",   "...or the flash from the last hit still running") \
  X(boss_ignore,      "boss_9660_collide",   "an id below a weapon shot's, which it ignores") \
  X(boss_alt_cheap,   "boss_9660_collide",   "id $62 or $70 answered as $5C — the scheduler clock's coin toss") \
  X(boss_alt_dear,    "boss_9660_collide",   "...and the same two ids answered as $5D") \
  X(boss_remap_61,    "boss_9660_collide",   "id $61, which is always answered as $60") \
  X(boss_remap_6f,    "boss_9660_collide",   "id $6F, which is always answered as $63") \
  X(boss_hit,         "boss_9660_collide",   "a hit that reached the damage path, whatever it then did") \
  X(boss_died,        "boss_9660_collide",   "the hit that took its last health, which ends its thread's loop") \
  X(boss_no_damage,   "boss_9660_collide",   "a hit whose damage-table entry is zero") \
  X(boss_survived,    "boss_9660_collide",   "one it lived through, and the only path that stores health") \
  /* $82:AA2E boss_aa2e_collide — records 20, 40 and 47. */                      \
  X(aa2e_invulnerable,"boss_aa2e_collide",   "its own record wearing id $00 or $09, which refuses every hit") \
  X(aa2e_flashing,    "boss_aa2e_collide",   "...or $4C still running from the last hit") \
  X(aa2e_ignore,      "boss_aa2e_collide",   "an id below a weapon shot's, which it ignores") \
  X(aa2e_immune,      "boss_aa2e_collide",   "id $60, parked and then refused") \
  X(aa2e_toss_cheap,  "boss_aa2e_collide",   "id $70 or $5F on a tick with the low two bits clear, answered as $5C") \
  X(aa2e_toss_dear,   "boss_aa2e_collide",   "...and on any other tick, answered as $5D") \
  X(aa2e_as_5c,       "boss_aa2e_collide",   "id $6F or $62, always answered as $5C") \
  X(aa2e_remap_61,    "boss_aa2e_collide",   "id $61, always answered as $66") \
  X(aa2e_hit,         "boss_aa2e_collide",   "a hit that reached the damage path, whatever it then did") \
  X(aa2e_died,        "boss_aa2e_collide",   "the hit that took its last health: DEC $46, health not stored") \
  X(aa2e_no_damage,   "boss_aa2e_collide",   "a hit whose damage-table entry is zero") \
  X(aa2e_survived,    "boss_aa2e_collide",   "one it lived through, and the only path that stores health") \
  /* The last six handlers the dispatcher declined on. */                         \
  X(f330_counted,     "actor_f330_collide",  "id $5D, $62, $5C or $65, which DECs $10 and sets carry") \
  X(f330_park,        "actor_f330_collide",  "id $FF, which sets carry and nothing else") \
  X(f330_ignore,      "actor_f330_collide",  "anything else") \
  X(a638_park,        "actor_a638_collide",  "id $FF, which DECs $2A and sets carry") \
  X(a638_ignore,      "actor_a638_collide",  "anything else") \
  X(frankenstein_hit_self, "frankenstein_collide",     "the record touched wears id 9: one of its things") \
  X(frankenstein_hit_ignore, "frankenstein_collide",   "an id below a weapon shot's") \
  X(frankenstein_hit_bubble, "frankenstein_collide",   "id $5E, into $81:83C6") \
  X(frankenstein_hit_freeze, "frankenstein_collide",   "id $5D, into $81:847E") \
  X(frankenstein_hit_6f,   "frankenstein_collide",     "id $6F, answered as itself by a branch of its own") \
  X(frankenstein_hit_61,   "frankenstein_collide",     "id $61, answered as $70") \
  X(frankenstein_hit_70,   "frankenstein_collide",     "id $70, answered as $63") \
  X(frankenstein_hit_died, "frankenstein_collide",     "health under nought: DEC $2A") \
  X(frankenstein_hit_no_damage, "frankenstein_collide", "a hit that cost nothing") \
  X(frankenstein_hit_survived, "frankenstein_collide", "a hit, and into $81:8506") \
  X(a84ac_ignore,     "actor_84ac_collide",  "an id below a weapon shot's") \
  X(a84ac_other,      "actor_84ac_collide",  "a shot other than $62, whose parked id is cleared again") \
  X(a84ac_running,    "actor_84ac_collide",  "id $62 while $32 is not negative") \
  X(a84ac_took,       "actor_84ac_collide",  "id $62 with $32 negative: $32 = 4, DEC $30, carry set") \
  X(b95f_ignore,      "enemy_b95f_collide",  "an id below a weapon shot's") \
  X(b95f_fatal_id,    "enemy_b95f_collide",  "id $5D, which reaches the death tail without subtracting") \
  X(b95f_died,        "enemy_b95f_collide",  "a hit that took its last health") \
  X(b95f_no_damage,   "enemy_b95f_collide",  "a hit whose damage-table entry is zero") \
  X(b95f_survived,    "enemy_b95f_collide",  "one it lived through, into $81:8506") \
  X(eff0_ignore,      "enemy_eff0_collide",  "an id below a weapon shot's") \
  X(eff0_bubble,      "enemy_eff0_collide",  "id $5E, into $81:83C6") \
  X(eff0_freeze,      "enemy_eff0_collide",  "id $5D, into $81:847E") \
  X(eff0_toss_5c,     "enemy_eff0_collide",  "id $70 on an odd tick, answered as $5C") \
  X(eff0_toss_5d,     "enemy_eff0_collide",  "...and on an even one, answered as $5D") \
  X(eff0_hit,         "enemy_eff0_collide",  "a hit, stored however low it goes, into $81:8506") \
  X(c8c3_player,      "actor_c8c3_collide",  "raw id $05 or $06, a player, into $81:C6EC") \
  X(c8c3_bubble,      "actor_c8c3_collide",  "id $5E, into $81:83C6") \
  X(c8c3_freeze,      "actor_c8c3_collide",  "id $5D, into $81:847E") \
  X(c8c3_61,          "actor_c8c3_collide",  "id $61, which DECs $22") \
  X(c8c3_68,          "actor_c8c3_collide",  "id $68, which counts at $1FC4 and turns to face the shot") \
  X(c8c3_face_left,   "actor_c8c3_collide",  "...with the other record left of $0C, so the mirror bit is set") \
  X(c8c3_face_right,  "actor_c8c3_collide",  "...or not, so it is cleared") \
  X(c8c3_ignore,      "actor_c8c3_collide",  "a masked id below a weapon shot's") \
  X(c8c3_shot,        "actor_c8c3_collide",  "any other shot, into $81:C6EC") \
                                                                                \
  /* $81:847E enemy_freeze — where every copy of $81:8888 sends id $5D. */       \
  X(enemy_hit_freeze, "enemy_collide",       "id $5D, the ice weapon — served by enemy_freeze") \
  X(b41c_hit_freeze,  "enemy_b41c_collide",  "...the same id, one page over")    \
  X(freeze_counting,  "enemy_freeze",        "a hit short of the fifth, which only bumps the counter") \
  X(freeze_already,   "enemy_freeze",        "the fifth or later, refused because it is still flashing") \
  X(freeze_took,      "enemy_freeze",        "a hit that actually froze something") \
  X(freeze_slot_0,    "enemy_freeze",        "...credited to the first player's MONSTER FROZEN tally") \
  X(freeze_slot_1,    "enemy_freeze",        "...or to the second's")            \
                                                                                \
  /* $81:83C6 enemy_bubble_react — where the same copies send id $5E. */          \
  X(bubble_already,   "enemy_bubble_react",  "a second hit while the flash from the first is still on") \
  X(bubble_splice,    "enemy_bubble_react",  "a JSL frame written into a suspended thread's stack") \
                                                                                \
  /* $81:D301 enemy_d301_collide — level 9's, the eighth copy of $81:8888. */    \
  X(d301_stop,        "enemy_d301_collide",  "id $FF, the positive verdict — the only branch any input takes") \
  X(d301_ignore,      "enemy_d301_collide",  "an id below a weapon shot's, which it ignores outright") \
  X(d301_shot_immune, "enemy_d301_collide",  "the ordinary shot $5C, parked at $36 and then thrown away") \
  X(d301_special,     "enemy_d301_collide",  "id $5D, which leaves through enemy_freeze") \
  X(d301_died,        "enemy_d301_collide",  "a hit that took its last health, leaving the negative verdict") \
  X(d301_no_damage,   "enemy_d301_collide",  "a hit whose damage-table entry is zero") \
  X(d301_survived,    "enemy_d301_collide",  "one it lived through, which returns from the reaction rather than tail-calling it") \
  X(d301_reseed,      "enemy_d301_collide",  "the 25-in-256 draw that rewrites its trail and its next routine") \
  X(d301_no_reseed,   "enemy_d301_collide",  "...and the 231 that do not") \
                                                                                \
  /* $80:9D39 rng_next — the generator's one branch. */                         \
  X(rng_counter_twice,"rng_next",            "an addition that overflowed as signed, so the counter advanced twice") \
  X(rng_counter_once, "rng_next",            "...and one that did not")          \
                                                                                \
  /* $80:C7D9 score_add. */                                                     \
  X(score_slot_0,     "score_add",           "points credited to the first score slot") \
  X(score_slot_1,     "score_add",           "points credited to the second — two players") \
  X(score_discard,    "score_add",           "points earned by a side no score slot owns") \
  X(score_carry,      "score_add",           "a score that carried past four BCD digits") \
  X(score_digit_carry,"score_add",           "an award whose BCD addition needed a decimal adjust") \
                                                                                \
  /* $80:BD1F sprite_build_oam. */                                             \
  X(draw_priority_top,"sprite_build_oam",   "ACTOR_PRIORITY_TOP raised a record's priority") \
  X(draw_attr_set,    "sprite_build_oam",   "ACTOR_ATTR_SET overrode a record's palette") \
  X(draw_screen,      "sprite_build_oam",   "a screen-space record drawn without the camera") \
  X(draw_no_meta,     "sprite_build_oam",   "a drawable record whose metasprite pointer is not in ROM") \
  X(draw_bad_bank,    "sprite_build_oam",   "a drawable record whose metasprite bank is not $8F/$90") \
  X(draw_empty_meta,  "sprite_build_oam",   "a metasprite with no pieces")      \
  X(draw_oam_full,    "sprite_build_oam",   "the pass stopped without writing the OAM terminator") \
                                                                                \
  /* $80:891A fade_in. */                                                      \
  X(fade_in_step,     "fade_in",            "a brightness step short of full")  \
  X(fade_in_done,     "fade_in",            "the ramp reached full brightness and returned") \
                                                                                \
  /* $80:B123 actor_nearest — the four ways a slot is dismissed, and the two \
     that keep it. */                                                          \
  X(nearest_undrawn,  "actor_nearest",      "a slot with ACTOR_DRAW clear, which is most of them") \
  X(nearest_inactive, "actor_nearest",      "...drawn, but without flag bit 0") \
  X(nearest_wrong_id, "actor_nearest",      "a live record wearing none of the four ids it looks for") \
  X(nearest_candidate,"actor_nearest",      "one it measured the distance to")  \
  X(nearest_closer,   "actor_nearest",      "...and one that beat the best so far, so the search moved") \
                                                                                \
  /* $80:B379 actor_aligned — the same three dismissals as its sibling above, \
     then the four directions it can answer with and the two ways to find \
     nothing. */                                                                \
  X(aligned_undrawn,  "actor_aligned",      "a slot with ACTOR_DRAW clear, which is most of them") \
  X(aligned_inactive, "actor_aligned",      "...drawn, but without flag bit 0 — untaken for actor_nearest too") \
  X(aligned_wrong_id, "actor_aligned",      "a live record wearing none of the three ids it looks for") \
  X(aligned_up,       "actor_aligned",      "within a tile on X, and above the point") \
  X(aligned_down,     "actor_aligned",      "...or below it") \
  X(aligned_left,     "actor_aligned",      "not on X but within a tile on Y, and left of the point") \
  X(aligned_right,    "actor_aligned",      "...or right of it") \
  X(aligned_off,      "actor_aligned",      "a candidate lined up on neither axis, so the walk carried on") \
  X(aligned_none,     "actor_aligned",      "all 32 slots looked at and nothing lined up — the zero exit") \
                                                                                \
  /* $80:B093 actor_gap — no record, or which axis was the wider one. */        \
  X(gap_empty,        "actor_gap",          "asked about record zero, which is what $D4 reads in one-player mode") \
  X(gap_y_wider,      "actor_gap",          "the Y gap was at least the X gap, so it is the answer") \
  X(gap_x_wider,      "actor_gap",          "...or was smaller, so the X gap is")  \
                                                                                \
  /* $80:B18F actor_nearest_id3 — actor_nearest's five sites, over one id. */   \
  X(nearest3_undrawn, "actor_nearest_id3",  "a slot with ACTOR_DRAW clear, which is most of them") \
  X(nearest3_inactive,"actor_nearest_id3",  "...drawn, but without flag bit 0") \
  X(nearest3_wrong_id,"actor_nearest_id3",  "a live record not wearing collision id $03") \
  X(nearest3_candidate,"actor_nearest_id3", "one it measured the distance to")  \
  X(nearest3_closer,  "actor_nearest_id3",  "...and one that beat the best so far") \
                                                                                \
  /* $80:B1EC, $80:B22A actor_bearing_point, actor_bearing — the two halves of \
     the table index, and whether the dropped half of $80:B1EC's was ever \
     anything but zero, which is what makes its bug a bug and not a shape. */   \
  X(bearing_level,    "bearing_lookup",     "the record shares the point's Y")  \
  X(bearing_above,    "bearing_lookup",     "...or sits above it")              \
  X(bearing_below,    "bearing_lookup",     "...or below it")                   \
  X(bearing_column,   "bearing_lookup",     "the record shares the point's X")  \
  X(bearing_left,     "bearing_lookup",     "...or sits left of it")            \
  X(bearing_right,    "bearing_lookup",     "...or right of it")                \
  X(bearing_v_dropped,"actor_bearing_point","a call whose vertical answer $80:B208 discarded — the ROM bug, reached") \
  X(bearing_v_zero,   "actor_bearing_point","...or one already level, where the bug changes nothing") \
                                                                                \
  /* $80:B26B, $80:B2A5 player_in_range, player_bearing — the four exits of \
     the selection they share, and the direction table's first entry. */        \
  X(pick_b_nearer,    "player_pick",        "player B in range and strictly nearer than A") \
  X(pick_a_nearer,    "player_pick",        "...or in range and no nearer, so A wins without being re-checked") \
  X(pick_a_only,      "player_pick",        "player B out of range and A inside it") \
  X(pick_neither,     "player_pick",        "neither player close enough — the zero exit") \
  X(player_bearing_same,"player_bearing",   "the player is on exactly the same pixel, which answers UP rather than zero") \
  X(player_bearing_off,"player_bearing",    "...or is somewhere, which is every other call") \
                                                                                \
  /* $80:BF1B actor_notify_box — four bounds, two refusals, and the five ways      a visible record is dismissed before its handler is entered. */             X(notify_bound_clamped,"actor_notify_box",  "a rectangle bound was negative, so it was zeroed")   X(notify_bound_kept,  "actor_notify_box",  "...or was not, and stood")   X(notify_no_actors,   "actor_notify_box",  "an empty visible list — the LDY $9C exit")   X(notify_one_actor,   "actor_notify_box",  "exactly one visible record, which the DEY DEY refuses to test")   X(notify_no_id,       "actor_notify_box",  "a visible record with no collision id")   X(notify_self_id,     "actor_notify_box",  "...or wearing the caller's own, so nothing blasts itself")   X(notify_left_of,     "actor_notify_box",  "left of the box")   X(notify_right_of,    "actor_notify_box",  "...or right of it")   X(notify_above,       "actor_notify_box",  "inside on X but above the box")   X(notify_below,       "actor_notify_box",  "...or below it")   X(notify_hit,         "actor_notify_box",  "inside the box, so its handler was entered")                                                                                   /* $80:B3F1 actor_snap_to — two independent axes, each snapped or left. */    \
  X(snap_x_took,      "actor_snap_to",      "within a pixel on X, so X was snapped exactly onto the target") \
  X(snap_x_left,      "actor_snap_to",      "...or two or more away, so it was left where it was") \
  X(snap_y_took,      "actor_snap_to",      "the same on Y, which is the axis whose flags the caller gets") \
  X(snap_y_left,      "actor_snap_to",      "...and the same again") \
                                                                                \
  /* $80:BF67 actor_at_point — six ways to dismiss an entry and two endings. */  \
  X(at_point_empty,   "actor_at_point",     "nothing visible at all, so it never entered the walk") \
  X(at_point_self,    "actor_at_point",     "the record the caller asked to be ignored") \
  X(at_point_inactive,"actor_at_point",     "a visible record without flag bit 0") \
  X(at_point_no_id,   "actor_at_point",     "a record with no collision id")     \
  X(at_point_id_band, "actor_at_point",     "an id in the $0C..$33 band, which it steps over wholesale") \
  X(at_point_id_named,"actor_at_point",     "id $07 or $08, the two named exceptions below that band") \
  X(at_point_far_x,   "actor_at_point",     "close enough to look at, but more than six pixels away on X") \
  X(at_point_far_y,   "actor_at_point",     "...or on Y")                        \
  X(at_point_hit,     "actor_at_point",     "something inside the window, so it returns carry set") \
  X(at_point_none,    "actor_at_point",     "the walk ran out, which is the empty answer") \
  X(obstacle_empty,   "actor_obstacle_at_point", "nothing visible at all, so it never entered the walk") \
  X(obstacle_player_a,"actor_obstacle_at_point", "player A's record, which a walker is allowed through") \
  X(obstacle_player_b,"actor_obstacle_at_point", "...and player B's, so this one needs two players on the board") \
  X(obstacle_inactive,"actor_obstacle_at_point", "a visible record without flag bit 0") \
  X(obstacle_no_id,   "actor_obstacle_at_point", "a record with no collision id")     \
  X(obstacle_id_below_band, "actor_obstacle_at_point", "an id under $0C, which skips the range tests entirely") \
  X(obstacle_id_band, "actor_obstacle_at_point", "an id in the $0C..$33 band, stepped over wholesale") \
  X(obstacle_id_high, "actor_obstacle_at_point", "an id of $5C or above, over the ceiling the band test ends at") \
  X(obstacle_id_above_band, "actor_obstacle_at_point", "$34..$5B: past the band, under the ceiling, and still made to face the named chain") \
  X(obstacle_id_named,"actor_obstacle_at_point", "one of the seven singletons, six of them below the band and $37 above it") \
  X(obstacle_far_x,   "actor_obstacle_at_point", "close enough to look at, but more than six pixels away on X") \
  X(obstacle_far_y,   "actor_obstacle_at_point", "...or on Y")                        \
  X(obstacle_hit,     "actor_obstacle_at_point", "something in the way, so the step the caller proposed is refused") \
  X(obstacle_none,    "actor_obstacle_at_point", "the walk ran out, so the step is allowed") \
  X(terrain_attrs_bank_7e, "terrain_blocked*",   "the attribute table in WRAM bank $7E, which is everywhere it has been looked at") \
  X(terrain_attrs_bank_7f, "terrain_blocked*",   "...and in bank $7F, which nothing has yet been seen to do") \
  X(terrain_hit_upper,"terrain_blocked*",        "one of the three tiles across the top of the footprint blocks") \
  X(terrain_hit_lower,"terrain_blocked*",        "the row below does, which needs the whole top row clear first") \
  X(terrain_hit_last, "terrain_blocked*",        "the sixth and last tile does — the probe the ROM leaves without a branch") \
  X(terrain_clear,    "terrain_blocked*",        "all six tiles are clear, which is falling out of the loop") \
  X(psn_weapon_none,  "player_state_normal",     "the held weapon index is negative, so the ammunition check is skipped whole") \
  X(psn_not_firing,   "player_state_normal",     "...or it is a real weapon and the fire button is not down") \
  X(psn_weapon_empty, "player_state_normal",     "the held weapon has run out, and the routine writes bit 15 back over the pad word") \
  X(psn_weapon_ready, "player_state_normal",     "...or it has not, which clears that bit again") \
  X(psn_fire_low,     "player_state_normal",     "weapon index below 6: the fire flag files in $1E") \
  X(psn_fire_band,    "player_state_normal",     "6 through 12: it files in $20 instead") \
  X(psn_fire_high,    "player_state_normal",     "13 or above: back to $1E, which is the same exit by a different branch") \
  X(psn_dir_moving,   "player_state_normal",     "a direction this frame, latched into $26 as well as $24") \
  X(psn_dir_still,    "player_state_normal",     "...or none, and $26 keeps the last one") \
  X(psn_press_weapon, "player_state_normal",     "B on the edge: cycle to the next non-empty weapon") \
  X(psn_press_item,   "player_state_normal",     "A on the edge: cycle to the next item") \
  X(psn_press_use,    "player_state_normal",     "X on the edge: use the item held") \
  X(item_use_not_now, "item_use",                "the player's pictures are not their own") \
  X(item_use_waiting, "item_use",                "the last use's wait at $4E, or $70, is still running") \
  X(item_use_none_held, "item_use",              "no item held") \
  X(item_use_none_left, "item_use",              "the item's count is negative") \
  X(item_use_nothing, "item_use",                "an item whose routine is a bare RTS") \
  X(item_use_speed,   "item_use",                "the speed shoes: $54 and $56") \
  X(item_use_health_full, "item_use",            "the first aid kit at full health, which does nothing") \
  X(item_use_healed,  "item_use",                "...or below it: back to ten, and a sound") \
  X(item_use_decoys_out, "item_use",             "a decoy with three out already") \
  X(item_use_decoy_blocked, "item_use",          "a decoy whose ground ahead is not clear") \
  X(item_use_decoy,   "item_use",                "...or is, and the decoy's thread begins") \
  X(item_use_ran_out, "item_use",                "the last of an item used, and the next selected") \
  X(item_use_monster_blocked, "item_use",        "the monster potion, where the ground would not hold an enemy") \
  X(item_use_monster, "item_use",                "...or would: one used, and the player becomes the monster") \
  X(psn_used_rest,    "player_state_normal_used", "the ordinary frame back from its third button: the four countdowns") \
  X(monster_begun,    "ts_monster_begun",        "the monster's pictures over: its words, and the hands swapped") \
  X(psn_spawn_swallowed, "player_state_normal",  "L or R with the flag already set: the press is eaten and the flag cleared") \
  X(psn_spawn,        "player_state_normal",     "...or the flag was clear, so a thread starts at $82:D8DB and a sound plays") \
  X(psn_press_none,   "player_state_normal",     "no button edge this frame, which is nearly all of them") \
  X(psn_t3_expired,   "player_state_normal",     "the fourth countdown reached zero, which clears $54 as well") \
  X(floor_plain,      "floor_effect",            "an ordinary floor: no bit 3, none of the three special words, and the routine returns") \
  X(floor_clear_2a,   "floor_effect",            "the $8000 tile, whose whole effect is `STZ $2A`") \
  X(floor_harm_plain, "floor_effect",            "the $0400 floor, which harms whoever stands on it unconditionally") \
  X(floor_gate_other_weapon, "floor_effect",     "the $4000 floor with any weapon but 3, which harms the same way") \
  X(floor_gate_open,  "floor_effect",            "...weapon 3, but the guard word is clear, so it harms after all") \
  X(floor_gate_shut,  "floor_effect",            "...weapon 3 with the guard set: the one floor a player can be immune to") \
  X(floor_mode_off,   "floor_effect",            "$70 is one of the two values that suppress the harm entirely") \
  X(floor_harm_cooling, "floor_effect",          "the cooldown has not expired, so the last one is still running") \
  X(floor_harm_start, "floor_effect",            "...it has, so $50 starts the effect and $52 begins counting again") \
  X(floor_belt,       "floor_effect",            "attribute bit 3: a conveyor, and the four directions follow") \
  X(floor_belt_up,    "floor_effect",            "$0108 — one pixel up, with no terrain test at all") \
  X(floor_belt_down,  "floor_effect",            "$0408 — one pixel down, likewise") \
  X(floor_belt_left,  "floor_effect",            "$0208 — one pixel left, likewise") \
  X(floor_belt_right, "floor_effect",            "$0028 — one pixel right, and the way is clear") \
  X(floor_belt_right_blocked, "floor_effect",    "...or it is not, which is the only direction that can be refused") \
  X(floor_belt_none,  "floor_effect",            "none of the four matched — every return from the harm path lands here") \
  X(bounds_x_negative,"terrain_out_of_bounds",   "a negative X, rejected before any arithmetic") \
  X(bounds_x_low,     "terrain_out_of_bounds",   "X within four quarter-tiles of the left edge") \
  X(bounds_x_high,    "terrain_out_of_bounds",   "X past the right edge — the one exit that keeps its own compare's carry") \
  X(bounds_y_negative,"terrain_out_of_bounds",   "a negative Y")                       \
  X(bounds_y_low,     "terrain_out_of_bounds",   "Y within two tiles of the top edge") \
  X(bounds_y_high,    "terrain_out_of_bounds",   "Y past the bottom edge")             \
  X(bounds_inside,    "terrain_out_of_bounds",   "the point is on the map, which is the only way out with carry clear") \
  X(speed_dir_still,  "step_propose",       "direction zero, so both deltas are zero and the candidate is where it already is") \
  X(speed_dir_moving, "step_propose",       "any of the eight real directions") \
  X(speed_single,     "step_propose",       "the mask and the tick disagree, so one pixel on each axis") \
  X(speed_double,     "step_propose",       "...and when they agree, two — which is the whole of how speed is expressed") \
  X(tether_mover_a,   "step_tether_blocked", "player A is asking, so the reference is player B") \
  X(tether_mover_b,   "step_tether_blocked", "...and anyone else asking is measured against player A") \
  X(tether_alone,     "step_tether_blocked", "the reference record is zero, which is every frame of a one-player game") \
  X(tether_inside,    "step_tether_blocked", "the candidate is inside the 224x176 window, the only exit that is not arithmetic") \
  X(tether_outside_x, "step_tether_blocked", "too far apart on X") \
  X(tether_outside_y, "step_tether_blocked", "...or on Y, which needs X to have passed first") \
  X(tether_closing,   "step_tether_blocked", "outside the window but strictly closing the gap, so allowed anyway") \
  X(tether_equal,     "step_tether_blocked", "outside, and exactly as far as the players already are — the BEQ that refuses a tie") \
  X(tether_leashed,   "step_tether_blocked", "outside, and not closing: the leash, and the only carry-set exit") \
  X(wide_floor_first, "terrain_blocked_wide", "the very first tile is below the priority threshold — the one exit that leaves Y as the caller passed it") \
  X(wide_floor_other, "terrain_blocked_wide", "...one of the other nine is, and that one has set Y itself") \
  X(wide_attr_upper,  "terrain_blocked_wide", "a tile in the top row of five carries attribute bit 1") \
  X(wide_attr_lower,  "terrain_blocked_wide", "...or one in the row below, which needs all five above it to pass") \
  X(wide_clear,       "terrain_blocked_wide", "all ten tiles pass both tests, which is falling off the end of the tenth LSR") \
  X(bit2_outside,     "terrain_point_bit2",  "the point is off the map, and the JSL answers before the routine reads a tile") \
  X(bit2_hit,         "terrain_point_bit2",  "...or it is on the map and its tile carries bit 2") \
  X(bit2_clear,       "terrain_point_bit2",  "...or it does not, the only way out with carry clear") \
  X(bit8_hit,         "terrain_point_bit8",  "the tile under the point carries bit 8") \
  X(bit8_clear,       "terrain_point_bit8",  "...or it does not") \
  X(bit3_hit,         "terrain_tile_bit3",   "the tile carries bit 3") \
  X(bit3_clear,       "terrain_tile_bit3",   "...or it does not") \
  X(bit12_gap_upper,  "terrain_footprint_bit12", "one of the three tiles across the top lacks bit 12, so the footprint is off the surface") \
  X(bit12_gap_lower,  "terrain_footprint_bit12", "...or one in the row below, which needs all three above it to carry it") \
  X(bit12_all,        "terrain_footprint_bit12", "all six carry it — the inverted answer, and the only carry-clear exit") \
  X(partner_no_a,     "partner_near",        "player A's record ANDs to zero with the caller's, which means there is no player A") \
  X(partner_no_b,     "partner_near",        "...or player B's does, which is every frame of a one-player game") \
  X(partner_mover_a,  "partner_near",        "the caller is player A, so the reference is B") \
  X(partner_mover_b,  "partner_near",        "...or it is anything else, and the reference is A") \
  X(partner_far_x,    "partner_near",        "more than $80 apart on X") \
  X(partner_far_y,    "partner_near",        "...or on Y, which needs X to have passed first") \
  X(partner_close,    "partner_near",        "inside the square on both axes, which is what the one caller is waiting to hear") \
  X(lzss_read_spent,  "lzss_read_byte",      "the stream is exhausted — the SEC exit, and the only end marker the format has") \
  X(column_priority,  "tilemap_copy_column", "a tile below the level's priority threshold, so bit 13 is forced on as it is copied") \
  X(column_plain,     "tilemap_copy_column", "...and one at or above it, copied across untouched") \
  X(row_priority,     "tilemap_copy_row",    "the same rule one axis over: a tile under the threshold, priority forced on") \
  X(row_plain,        "tilemap_copy_row",    "...and one at or above it") \
  X(request_pending,  "vram_queue_request",  "a transfer was already asked for -- the BIT/BMI exit, whose Z is the caller's A") \
  X(request_made,     "vram_queue_request",  "the frame's transfer actually requested") \
  X(split_x_left,     "camera_split_x",      "the tilemap cursor is in the left screen, so the overflow lands at $400") \
  X(split_x_right,    "camera_split_x",      "...or in the right one, so it wraps back to word 0 instead") \
  X(scroll_at_limit,  "camera_scroll",       "the camera is as far as the map goes, so nothing happens -- the CMP exit") \
  X(scroll_at_zero,   "camera_scroll",       "...or against the near edge, the one exit that hands back a carry it never set") \
  X(scroll_mid_tile_fwd,"camera_scroll",     "a pixel of movement that crossed no tile boundary, going towards the far edge") \
  X(scroll_mid_tile_back,"camera_scroll",    "...and the same going the other way, where the boundary is a remainder of 7") \
  X(scroll_x_split,   "camera_scroll_x",     "a new column whose two halves come from two places in the map") \
  X(scroll_x_whole,   "camera_scroll_x",     "...and one the tilemap's wrap falls exactly on, copied in a single call") \
  X(follow_held,      "camera_follow",       "bit 14 of $26 set -- the camera held still, which $80:AB8D does across a bulk tilemap blit") \
  X(follow_no_players,"camera_follow",       "neither player on the board, so there is nothing to centre on") \
  X(follow_midpoint,  "camera_follow",       "both players up, so the view centres on the midpoint of the two") \
  X(follow_player_a,  "camera_follow",       "player A alone, which is every frame of a one-player game") \
  X(follow_player_b,  "camera_follow",       "...and player B alone, which needs A gone from a two-player one") \
  X(follow_left,      "camera_follow",       "the target is behind the camera on X") \
  X(follow_right,     "camera_follow",       "...or ahead of it") \
  X(follow_x_still,   "camera_follow",       "...or exactly on it, the one X delta that scrolls nothing") \
  X(follow_up,        "camera_follow",       "the target is above the camera") \
  X(follow_down,      "camera_follow",       "...or below it") \
  X(follow_y_still,   "camera_follow",       "...or exactly on it")                \
                                                                                   \
  /* $82:8F93 boss_step — the speed the caller asked for, the two probes of each   \
     pass, the axis that pass commits, and whether anything moved at all. */       \
  X(boss_step_double, "boss_step",           "the caller passed #$6969, so the deltas double and $2C ticks") \
  X(boss_step_single, "boss_step",           "...or anything else, which is a single step") \
  X(boss_cardinal,    "boss_step",           "a cardinal direction: one axis, one pass") \
  X(boss_diagonal,    "boss_step",           "...or a diagonal, which gets a pass per axis and may take one of them") \
  X(boss_lead_blocked,"boss_step",           "the first of the pass's two probes is in terrain, so the axis is refused") \
  X(boss_lead_clear,  "boss_step",           "...or is clear, and the second is worth testing") \
  X(boss_trail_blocked,"boss_step",          "the second probe is in terrain -- one corner of the leading edge fits and the other does not") \
  X(boss_commit_x,    "boss_step",           "bit 3 of the probe index set, so this pass writes $1E62") \
  X(boss_commit_y,    "boss_step",           "...or clear, and it writes $1E64") \
  X(boss_moved_x,     "boss_step",           "X ended somewhere else, which is the first thing the exit compares") \
  X(boss_moved_y,     "boss_step",           "X held but Y moved -- a diagonal that took only its vertical half") \
  X(boss_stuck,       "boss_step",           "neither moved: carry set, and the caller reaches for the RNG") \
                                                                                   \
  /* $82:9265, $82:92D6 — the four hitboxes under the big figure, and the box   \
     it walks on things with. */                                                   \
  X(boss_parts_plain, "boss_place_parts",    "$36 is zero, so the four parts trail down and to the right") \
  X(boss_parts_mirrored,"boss_place_parts",  "...or it is not, and the same four X offsets come from the second half of the table") \
                                                                                   \
  /* $80:CC13, $80:CC27 -- a command with its argument built in. */               \
  X(apu_fixed_1,      "apu_fixed_command",   "sound effect $32, by command 1") \
  X(apu_fixed_2,      "apu_fixed_command",   "...and $32 by command 2") \
                                                                                  \
  /* $80:CCBF apu_next_byte — the 16-bit cursor incremented eight bits at a time. */ \
  X(apu_src_step,     "apu_next_byte",       "the low byte advanced without carrying, which is 255 calls in 256") \
  X(apu_src_wrap,     "apu_next_byte",       "...and the 256th, where the second INC runs and takes over the flags") \
                                                                                   \
  /* $80:CC7C apu_load_set -- a count, a block, and the bytes under it. */         \
  X(apu_set_end,      "apu_load_set",        "a count of zero, which ends the set") \
  X(apu_set_block,    "apu_load_set",        "...or not, and command $0A announces a block") \
  X(apu_set_count,    "apu_load_set",        "a byte sent with the count's low byte still nonzero") \
  X(apu_set_borrow,   "apu_load_set",        "...or zero, so the high byte is decremented first") \
                                                                                   \
  /* $80:CB1A apu_boot, and the IPL upload at $80:CB61 inside it. */              \
  X(ipl_block,        "apu_boot",            "a block of the driver goes over byte by byte") \
  X(ipl_done,         "apu_boot",            "the size of zero, and the jump into the driver") \
                                                                                   \
  /* $80:9D5B spawn_has_room — the two ceilings every spawn in the game clears. */ \
  X(spawn_load_full,  "spawn_has_room",      "the weighted census is at 138 or past it, so the spawner sleeps a frame") \
  X(spawn_load_ok,    "spawn_has_room",      "...or under it, and the thread count is worth asking about") \
  X(spawn_threads_full,"spawn_has_room",     "eighteen live threads: room on the board, none in the scheduler") \
  X(spawn_room,       "spawn_has_room",      "both ceilings clear -- the only answer that lets an actor exist") \
                                                                                   \
  /* $80:9C90 sin_deg — the table's three kinds of entry. */                       \
  X(sin_positive,     "sin_deg",             "a byte with bit 7 clear, masked to $00FF") \
  X(sin_negative,     "sin_deg",             "...or set, and sign-extended with ORA #$FF00") \
  X(sin_sentinel,     "sin_deg",             "the $FF at index 90, the one answer a signed byte could not hold") \
                                                                                   \
  /* $80:F327 actor_publish_pos — one record or two. */                            \
  X(publish_one,      "actor_publish_pos",   "a single record, written through $08 as an index") \
  X(publish_two,      "actor_publish_pos",   "...or a stacked pair, the upper one placed a pixel down and a Z in front") \
                                                                                   \
  /* $81:8024 nearest_player_dist — who is on the board, and who turned out nearer. */ \
  X(nearest_has_a,    "nearest_player_dist", "player A is up, so a real distance goes into $1E") \
  X(nearest_no_a,     "nearest_player_dist", "...or is not, and $1E keeps the $FFFF it was primed with") \
  X(nearest_has_b,    "nearest_player_dist", "player B is up") \
  X(nearest_no_b,     "nearest_player_dist", "...or is not, which is every call of a one-player game") \
  X(nearest_a_wins,   "nearest_player_dist", "A strictly nearer -- the BCC exit, whose flags are a discarded subtraction") \
  X(nearest_b_wins,   "nearest_player_dist", "B strictly nearer, which needs two players and cannot happen without them") \
  X(nearest_tie,      "nearest_player_dist", "the two are exactly equidistant, and the tie goes to B") \
                                                                                   \
  /* $80:9570 wave_hdma_build — one frame of the screen wobble. */                  \
  X(wave_over,        "wave_hdma_build",     "the length went negative: the effect is finished and nothing is written") \
  X(wave_building,    "wave_hdma_build",     "...or it has not, and the whole table is rebuilt") \
  X(wave_second_header,"wave_hdma_build",    "X reached $F1, so the second repeat header goes in over a parameter's high byte") \
  X(wave_off_axis,    "wave_hdma_build",     "the last parameter was not zero, so the table keeps its length this frame") \
  X(wave_hold,        "wave_hdma_build",     "...it was zero, but the hold counter has frames left") \
  X(wave_retract,     "wave_hdma_build",     "...and it has not: one scanline comes off, at the one moment it cannot show") \
                                                                                   \
  /* $81:9BF3 actor_step_bearing — a step, per axis, against three tests. */        \
  X(bearing_rest,     "actor_step_bearing",  "a rest frame: one in four, on which nothing is even tested") \
  X(bearing_move,     "actor_step_bearing",  "...or one of the other three") \
  X(bearing_terrain,  "actor_step_bearing",  "the candidate is on a tile an enemy may not stand on") \
  X(bearing_bounds,   "actor_step_bearing",  "...or off the edge of the level") \
  X(bearing_occupied, "actor_step_bearing",  "...or somebody else is already standing there") \
  X(bearing_clear,    "actor_step_bearing",  "...or all three agree and the axis is allowed") \
  X(bearing_took_x,   "actor_step_bearing",  "the X step was taken, so the Y step is tested from the new column") \
  X(bearing_took_y,   "actor_step_bearing",  "the Y step was taken") \
                                                                                   \
  /* $81:C16B, $81:C00B — the giant ant's walk cycle and what it carries. */        \
  X(ant_anim_hold,"ant_anim",                "the leg timer has not expired, so $2C is last frame's facing") \
  X(ant_anim_advance,"ant_anim",             "...or it has, and the walk takes its next leg") \
  X(ant_anim_mirror,"ant_anim",              "a west-facing direction: set the flip bit and return without placing the load") \
  X(ant_anim_plain,"ant_anim",               "...or one of the other six, which clears it and does place it") \
  X(ant_empty_handed,"ant_place_carried","holding nothing -- $28 is $FFFF and the TAX never happens")         \
  X(ant_carrying, "ant_place_carried","...or holding something, which gets put beside whichever way it faces")         \
                                                                                   \
  /* $81:BB75, $81:BBA4 — the two states that decide where the ant goes. */         \
  X(ant_board_far,"ant_seek",                "nothing of the four ids within $D0, so ask about the two players instead") \
  X(ant_player_about,"ant_seek",             "...and one of them is close enough, so the creature stays") \
  X(ant_gives_up, "ant_seek",                "...or neither is, and INC $2A ends the thread at the bottom of its loop") \
  X(ant_dead_band,"ant_seek",                "between $B4 and $D0: too far to chase, too near to count as an empty board") \
  X(ant_hands_full,"ant_seek",               "inside $B4 but $26 is set, so it will not start a second chase") \
  X(ant_hands_free,"ant_seek",               "...or it is empty-handed, and the chase state is installed") \
  X(ant_drops_victim,"ant_deliver",          "home to within 16 pixels on both axes and holding something, which is freed") \
  X(ant_still_travelling,"ant_deliver","...or not home, or home with empty hands -- one instruction serves all three")         \
  X(ant_nothing_near,"ant_deliver",          "the shared tail: nothing inside $B4, so the state stands") \
  X(ant_gives_chase,"ant_deliver",           "...or something is, and $12 gets $BEE3 whatever is still being carried") \
                                                                                   \
  /* $81:BEE3 ant_chase, in readable C. */                                         \
  X(chase_gave_up,    "ant_chase",           "nothing within $B4, so it wanders off in a random straight line") \
  X(chase_straight,   "ant_chase",           "the target straight up, down, left or right") \
  X(chase_diagonal,   "ant_chase",           "...or on a diagonal, so it closes the smaller gap first") \
  X(chase_stepped,    "ant_chase",           "the step taken") \
  X(chase_met_someone,"ant_chase",           "an actor where the step lands, so it waits") \
  X(chase_met_ground, "ant_chase",           "solid ground and nothing to leap, so it waits") \
  X(chase_leapt,      "ant_chase",           "...or something to leap, so it leaps") \
                                                                                   \
  /* The zombies, in readable C: port/zombie.h. Both kinds share each site. */      \
  X(zombie_walked,    "zombie_*_walk",       "a step straight ahead") \
  X(zombie_waited,    "zombie_*_walk",       "someone standing in the way, so it waits") \
  X(zombie_turned,    "zombie_*_walk",       "solid ground ahead, so it turns and follows the wall") \
  X(zombie_rounded_corner, "zombie_*_follow", "the wall gave way, so it turns back towards it") \
  X(zombie_followed_wall, "zombie_*_follow", "a step along the wall") \
  X(zombie_chased,    "zombie_*_chase",      "a step towards whoever is nearest") \
  X(zombie_lost_target, "zombie_*_chase",    "the target too far away, so it gives up") \
  X(zombie_on_top,    "zombie_*_chase",      "...or right on top of it, likewise") \
  X(zombie_chase_stuck, "zombie_fast_chase", "a fast chase's step that went nowhere") \
  X(zombie_wandered,  "zombie_*_chase",      "a random straight heading, and a walk along it") \
  X(zombie_spawned,   "zombie_*_spawn",      "charged to the level's load, and a record made a zombie's") \
  X(zombie_risen,     "zombie_*_risen",      "up out of the ground: touchable, off a random way, and asleep") \
  X(zombie_noticed,   "zombie_*_decide",     "something near enough, so it gives chase") \
  X(zombie_left,      "zombie_*_decide",     "neither player within reach, so it leaves") \
  X(zombie_quiet,     "zombie_fast_decide",  "$24 not negative, so it does not look") \
  /* The evil dolls, in readable C: port/doll.h. */                              \
  X(doll_left, "doll_seek", "nobody within reach, so it leaves") \
  X(doll_swung, "doll_seek", "within 16 on both axes, so it swings its axe") \
  X(doll_swing_waited, "doll_seek", "...on a frame the step timer had not run out") \
  X(doll_on_diagonal, "doll_seek", "exactly on a diagonal, so it throws and steps") \
  X(doll_threw, "doll_seek", "an axe thrown") \
  X(doll_throw_waited, "doll_seek", "...or not, the last throw too recent") \
  X(doll_stepped_across, "doll_seek", "a step across") \
  X(doll_stepped_down, "doll_seek", "a step up or down") \
  X(doll_step_blocked, "doll_seek", "both ways blocked by solid ground") \
  X(doll_dashed, "doll_seek", "lined up, so it charges") \
  X(doll_dash_short, "doll_seek", "...too close to be worth a charge") \
  X(doll_dash_spent, "doll_dash", "a charge run out") \
  X(doll_knocked_back, "doll_seek", "hit, and knocked back") \
  X(doll_knock_faceless, "doll_seek", "...not, with no facing to be knocked back from") \
  X(doll_knock_ground, "doll_seek", "...not, solid ground where it would land") \
  X(doll_knock_edge, "doll_seek", "...not, the edge of the level there") \
  X(doll_landed, "doll_knocked", "down from a knock-back") \
  X(doll_threw_on_landing, "doll_knocked", "...and an axe thrown on landing") \
  X(doll_leapt_out, "doll_leap_out", "out of the toy box and on the floor") \
  /* The player's poses, in readable C: port/pose.h. */                          \
  X(pose_changed, "pose_*", "the buttons changed, so the pose starts again") \
  X(pose_stood, "pose_*", "a stand started") \
  X(pose_walked, "pose_*", "a walk started") \
  X(pose_stepped, "pose_walk*", "the walk cycle moved on") \
  X(pose_band_b_fired, "pose_walk_band_b", "the step that starts the cycle again: a shot") \
  X(pose_band_b_stepped, "pose_walk_band_b", "...and any other step") \
  X(pose_6c_ended, "pose_walk_6c", "the fourth picture shown: the pose starts again") \
  X(pose_punched, "pose_walk_6c", "a picture of the swing: those in the fist's box told") \
  X(pose_punch_begun, "pose_stand_begin", "a stand with $6C set: the monster's punch, to its sound") \
  X(pose_walk_firing_kicked, "pose_walk_firing_shot", "the firing walk back from its shot, after weapon 5's kick") \
  X(punch_told_nobody, "ts_punch", "the punch's first picture: nobody in the fist's box is told") \
  X(player_leaves_as_is, "ts_player_leaves", "a player out by the exit, in a state with nothing to end it") \
  X(bystander_too_soon, "ts_bystander_meets", "a player in the bystander's box within sixty frames of the last") \
  X(bystander_meets, "ts_bystander_meets", "...or later: it shows what it has to say") \
  X(bystander_dimmed, "bystander_dim", "the screen dimmed for its words") \
  X(bystander_watched, "ts_bystander_looked", "ten frames on, neither pad changed: the other picture") \
  X(bystander_left_be, "ts_bystander_looked", "...or one did: its first picture, and the panel back") \
  X(bystander_lit, "bystander_lit", "the screen lit again") \
  X(bystander_back_slept, "ts_bystander_back", "back from its words: five ticks") \
  X(bystander_back_ended, "ts_bystander_back", "...or it has been told to end") \
  X(wait_frames_more, "ts_wait_frames", "a frame of a wait of several, `WAI` by `WAI`") \
  X(wait_frames_done, "ts_wait_frames", "...and the last") \
  X(player_leaves_ended, "ts_player_leaves", "...or with a routine that ends it, which is asked first") \
  X(player_gone_alone, "ts_player_gone", "out, with one record between the players: it is kept") \
  X(player_gone_let_go, "ts_player_gone", "...or with two: the player's is let go") \
  X(player_gone_again, "ts_player_gone_again", "nine minutes on, the long sleep again") \
  X(monster_ends_pictured, "ts_monster_ends_shown", "the potion spent: the end's pictures, by the player") \
  X(monster_ends_shown, "ts_monster_ends_after", "...and after them, its words cleared") \
  X(player_frame_ghost, "player_frame", "...or slot 3's potion's") \
  X(player_frame_ghost_over, "player_frame", "slot 3's potion's last frame: on to its end") \
  X(player_ghost_state_alone, "player_ghost_state", "slot 3's potion's state, in a frame that is the ROM's") \
  X(wander_walked, "wander_walk", "the wanderer's walk") \
  X(wander_walked_twice, "wander_walk", "...twice, on an odd frame") \
  X(wanderer_ignored, "thread_call_handler", "the wanderer told of something not a player's: nothing") \
  X(wanderer_hit, "thread_call_handler", "...or of a player's hit, which takes one") \
  X(wanderer_downed, "thread_call_handler", "......its last: health nought and the ordinary state") \
  X(ghost_walked, "ghost_walk", "slot 3's potion's walk") \
  X(player_frame_monster_over, "player_frame", "the monster's last frame: on to its end") \
  X(monster_ends_unshown, "ts_monster_ends", "the monster ended by the exit: no pictures, its words cleared") \
  X(punch_told, "ts_punch", "...or a later one: those in it are") \
  X(pose_reached, "pose_walk_6c", "...and the tile the fist is at looked at") \
  X(pose_wall_broken, "pose_walk_6c", "......and it is a wall that comes down") \
  X(pose_reach_busy, "pose_walk_6c", "...or not, with a wall already coming down") \
  X(pose_swung, "pose_walk_6c", "the swing's first picture, which makes a sound") \
  X(pose_fired, "pose_*", "a round taken and the shot's thread started") \
  X(pose_fire_empty, "pose_*", "...or no rounds left, and nothing happens") \
  X(pose_fire_recoiled, "pose_fire", "...weapon 5's shot, which goes on to a pose of its own") \
  X(pose_fire_waited, "pose_fire", "asked on its own, with the last shot's delay still running") \
  X(pose_recoil_began, "pose_recoil_begin", "weapon 5's kick: the picture, and the step back set") \
  X(pose_band_b_aimed, "pose_band_b_aim", "a second-band weapon raised, standing") \
  X(pose_band_b_shot, "pose_band_b_shoot", "...and its shot") \
  X(pose_band_b_lowered, "pose_band_b_lower", "...and the picture after it") \
  X(pose_weapon_shown, "pose_*", "the hand weapon shown, the way the player faces") \
  X(pose_arc_ready, "pose_arc_ready", "the picture before a leap, its time up") \
  X(pose_arc_flew, "pose_arc", "a frame through the air") \
  X(pose_arc_fell, "pose_arc", "...high up and on the way down") \
  X(pose_arc_landed, "pose_arc", "...or down from the second leap, on the ground") \
  X(pose_arc_splashed, "pose_arc", "...or from the first, into the water: the frame stops at its sound") \
  X(leap_splash, "ts_leap_splash", "down in the water, and the splash's pictures asked for") \
  X(soak_splash, "ts_soak_splash", "down in the water off a trampoline, and the splash's pictures asked for") \
  X(stagger_began, "ts_stagger_begin", "level 29's creature staggered: the stagger's handler, and the spin begun") \
  X(stagger_spun, "ts_stagger_spin", "...the next picture of the spin") \
  X(stagger_spun_out, "ts_stagger_spin", "...or the spin over, and the first list") \
  X(stagger_dazed_again, "ts_stagger_daze", "...the second list again") \
  X(stagger_dazed_last, "ts_stagger_daze", "...or the last list") \
  X(stagger_over, "ts_stagger_over", "...and itself again") \
  X(player_splashed, "player_splashed", "the splash over: swimming begun, and the rest of the frame") \
  X(player_soaked, "player_soaked", "the splash off a trampoline over: the same") \
  X(pose_leapt, "player_walk", "a leap toward a point: into the water from the walk") \
  X(walk_edge_jumped_again, "player_walk", "...and again on the other axis, the same frame") \
  X(pose_climbed_out, "swim_walk", "out of the water onto the bank the swim found") \
  X(pose_bounce_began, "player_walk", "onto a trampoline from the walk") \
  X(pose_stood_aiming, "pose_stand_begin", "a stand with a second-band weapon ready: on into its shot") \
  X(square_made, "ts_square_made", "nobody level with a square: its record") \
  X(square_told, "ts_square_told", "...everything round it told, and its last pictures") \
  X(square_freed, "ts_square_freed", "...its record freed, and its place among the five") \
  X(exit_door_begun, "ts_exit_door_enter", "the exit door's search begun") \
  X(exit_door_player_unsteady, "ts_exit_door_looked", "the player not on solid ground: a tick more") \
  X(exit_door_nobody, "ts_exit_door_looked", "...or out of the game: the thread ends") \
  X(exit_door_other_player, "ts_exit_door_looked", "...or out of the level: the other player's way instead") \
  X(exit_door_way_next, "ts_exit_door_*", "a way refused, and the next one tried") \
  X(exit_door_ways_out, "ts_exit_door_*", "...or all eight refused: a tick more") \
  X(exit_door_found, "ts_exit_door_tile_top", "a way that passes: the door goes there") \
  X(exit_door_made, "ts_exit_door_made", "its record, and its picture") \
  X(exit_door_touched, "ts_exit_door_wait", "both players have touched it: ten ticks") \
  X(exit_door_no_players, "ts_exit_door_wait", "...or nobody is in the game: it goes") \
  X(exit_door_waiting, "ts_exit_door_wait", "...or somebody is left to rescue: two ticks") \
  X(exit_door_untouchable, "ts_exit_door_wait", "...or nobody is: it cannot be touched, and ten ticks") \
  X(exit_door_toucher_in, "ts_exit_door_paused", "after them, the player who touched it is still in") \
  X(exit_door_toucher_out, "ts_exit_door_paused", "...or is out: it goes") \
  X(player_record_filed_first, "player_record_file", "the first player's record, and its thread filed with it") \
  X(rest_begun, "ts_rest_begun", "a tick's rest, the player's flag cleared") \
  X(rest_ended, "ts_rest_ended", "...and cleared again after, for a caller other than the slime") \
  X(player_out_unloads, "ts_player_out", "a player out, with neighbours still to save, and the other in: its weight given back") \
  X(player_out_forever, "ts_player_out", "...or the sentinel's page: it sleeps for good") \
  X(player_out_drops, "ts_player_out_freed", "...its first weapon and its tenth item dropped where it was") \
  X(slime_died_unpaid, "ts_slime_fate", "a slime dead with nothing to pay: its end") \
  X(slime_died_paid, "ts_slime_fate", "...or counted, and its killer paid") \
  X(decoy_ended, "ts_decoy_ended", "a decoy's last tick: one fewer out, and no handler") \
  X(decoy_entered, "ts_decoy_enter", "a decoy's start: its weight, and to its record") \
  X(breakable_entered, "ts_breakable_enter", "record 36's thing's start: its weight, and to its record") \
  X(bubbled, "ts_bubbled", "a creature bubbled: what it was kept, and the bubble's handler") \
  X(bubble_over, "ts_bubble_over", "...and let go: all of it back") \
  X(frankenstein_entered, "ts_frankenstein_enter", "Frankenstein's monster's start: its weight, and to its record") \
  X(frankenstein_walks_off, "frankenstein_woke", "walking off its stuck steps: it does not look round") \
  X(frankenstein_sees, "frankenstein_woke", "somebody within 320: it decides next") \
  X(frankenstein_walked, "frankenstein_woke", "a step its way") \
  X(frankenstein_walked_into_ground, "frankenstein_woke", "...or the ground there: a quarter turn") \
  X(frankenstein_walked_into_somebody, "frankenstein_woke", "...or somebody there: no step") \
  X(frankenstein_turned_back, "frankenstein_woke", "turning: the way an eighth back is open") \
  X(frankenstein_turned, "frankenstein_woke", "...and a step") \
  X(frankenstein_turned_again, "frankenstein_woke", "...or neither is: another quarter turn") \
  X(frankenstein_gives_up, "frankenstein_woke", "deciding: nobody within 300, it wanders") \
  X(frankenstein_attacks, "frankenstein_woke", "...somebody within 80: it attacks") \
  X(frankenstein_on_top, "frankenstein_woke", "...or on top of it: no way, it wanders") \
  X(frankenstein_makes_for, "frankenstein_woke", "...or a step their way") \
  X(frankenstein_stuck, "frankenstein_woke", "a step their way that went nowhere") \
  X(frankenstein_stuck_too_long, "frankenstein_woke", "a hundred of them: it walks as long") \
  X(frankenstein_attack_again, "frankenstein_woke", "its attack's pictures from the first again") \
  X(frankenstein_attack_over, "frankenstein_woke", "nobody within 96: the attack over") \
  X(frankenstein_throws, "frankenstein_woke", "a draw under 12 and a thing free: it throws") \
  X(frankenstein_throws_none_free, "frankenstein_woke", "...or none is free") \
  X(frankenstein_throw_heard, "frankenstein_made", "on the screen: the sound of a throw") \
  X(frankenstein_throw_unseen, "frankenstein_made", "...or off it") \
  X(frankenstein_thing_turns, "frankenstein_woke", "a thing's turns up: towards whoever is nearest") \
  X(frankenstein_thing_lost, "frankenstein_woke", "...nobody is: it is freed") \
  X(frankenstein_thing_spent, "frankenstein_woke", "a thing's life up: freed") \
  X(frankenstein_thing_landed, "frankenstein_woke", "a thing met the ground: freed") \
  X(frankenstein_thing_moved, "frankenstein_woke", "a thing moved") \
  X(frankenstein_dies, "frankenstein_woke", "its handler said it died: its things' lives ended") \
  X(frankenstein_died, "frankenstein_dies_woke", "none of its things out: to be paid for") \
  X(cast_begins, "cast_begins", "the cast after level 48: the screen off") \
  X(cast_record_made, "cast_record_made", "...its record, in the middle") \
  X(cast_storm_asked, "cast_record_handled", "...the storm's threads begun") \
  X(cast_faded_in, "cast_faded_in", "...faded in, and the roll call") \
  X(cast_turn, "cast_blank_waited", "a kind of monster shown") \
  X(cast_last_turn, "cast_blank_waited", "...or the eighteen done") \
  X(cast_count_most, "cast_sign_written", "more than 999 of a kind killed: 999") \
  X(cast_count_digit, "cast_sign_written", "a count of one digit written") \
  X(cast_count_digits, "cast_count_waited", "...of two") \
  X(cast_count_hundreds, "cast_count_waited", "...of three") \
  X(cast_counted, "cast_count_written", "the count a step up") \
  X(cast_end_bank, "cast_end_heard", "a kind's last pictures in a bank of their own") \
  X(cast_end_same_bank, "cast_end_heard", "...or in the bank of its first") \
  X(cast_waits, "cast_start_waited", "waiting for Start") \
  X(cast_start_a, "cast_start_waited", "the first player's Start") \
  X(cast_start_b, "cast_start_waited", "...or the second's") \
  X(cast_ends, "cast_faded_out", "faded out: the colour maths put back") \
  X(cast_colours_wait, "cast_colours_job", "the colours' job: a frame nearer the next set") \
  X(cast_colours_turn, "cast_colours_job", "...the next set sent") \
  X(cast_colours_wrap, "cast_colours_job", "...the first again, after the sixth") \
  X(cast_storm_across_again, "cast_storm_across", "the storm: a place in the middle, drawn again") \
  X(cast_storm_down_again, "cast_storm_down", "...too far down, drawn again") \
  X(cast_storm_lit, "cast_storm_lights", "...the screen lit") \
  X(cast_storm_unlit, "cast_storm_lights", "...or not") \
  X(cast_storm_job, "cast_storm_job", "...the job that sends its colour") \
  X(giant_spider_wakes, "giant_spider", "the giant spider: a player came near, and it comes up") \
  X(giant_spider_tiles_wait, "giant_spider", "...its tiles still going up: a tick more") \
  X(giant_spider_tiles_sent, "giant_spider", "...its tiles up, and where it is") \
  X(giant_spider_record_made, "giant_spider", "...its record, blinking at the point") \
  X(giant_spider_seen, "giant_spider", "...a player within 65: its cries") \
  X(giant_spider_blinks, "giant_spider", "...nobody yet: its picture, five ticks") \
  X(giant_spider_blink_heard, "giant_spider", "...and every 45th, a sound") \
  X(giant_spider_quiet, "giant_spider", "$83:AF43: `$1F52` is not 3, no sound") \
  X(giant_spider_heard, "giant_spider", "...it is 3: sound $27") \
  X(giant_spider_picture_mirrored, "giant_spider", "$83:A448: the picture mirrored, `$50` negative") \
  X(giant_spider_picture_flips, "giant_spider", "...put up by `boss_bg_queue_flip`") \
  X(giant_spider_picture_shown, "giant_spider", "...or by `boss_bg_queue`") \
  X(giant_spider_rise_turn, "giant_spider", "risen: the next of two pictures") \
  X(giant_spider_rise_no_puff, "giant_spider", "a mosaic step with no puff, by the draw") \
  X(giant_spider_rise_puff, "giant_spider", "...or a puff about it") \
  X(giant_spider_rise_no_room, "giant_spider", "...and no room for its thread") \
  X(giant_spider_parts_made, "giant_spider", "its six parts made") \
  X(giant_spider_waits, "giant_spider", "$83:AADC: waiting a frame more") \
  X(giant_spider_chooses, "giant_spider", "$83:AAE1: a way chosen at random") \
  X(giant_spider_next_picture, "giant_spider", "$83:A541: the next of its four pictures") \
  X(giant_spider_plays_ends, "giant_spider", "$83:A580: a part's little script at its end") \
  X(giant_spider_plays, "giant_spider", "...its next picture") \
  X(giant_spider_plays_gone, "giant_spider", "...a part with no picture: none begun") \
  X(giant_spider_plays_begins, "giant_spider", "...one begun") \
  X(giant_spider_last_life, "giant_spider", "broken with no part left: its last life") \
  X(giant_spider_life_lost, "giant_spider", "...or a part goes") \
  X(giant_spider_dies, "giant_spider", "...or none left at all: it dies") \
  X(giant_spider_life_36, "giant_spider", "...ten less health on level 36") \
  X(giant_spider_web_spread, "giant_spider", "$83:A690: a shot done bursting: its tiles") \
  X(giant_spider_web_spreads, "giant_spider", "...bursting: a picture and a box told") \
  X(giant_spider_web_lands, "giant_spider", "...flown its way: its burst begun") \
  X(giant_spider_web_flies, "giant_spider", "...flying") \
  X(giant_spider_tile_bare, "giant_spider", "a tile about a burst that cannot break") \
  X(giant_spider_tile_webbed, "giant_spider", "...or one that does") \
  X(giant_spider_webs_wait, "giant_spider", "broken, it waits for its shots") \
  X(giant_spider_dead, "giant_spider", "dead") \
  X(giant_spider_unpaid, "giant_spider", "...with nobody to pay") \
  X(giant_spider_death_no_room, "giant_spider", "its death: no room for a thread") \
  X(giant_spider_death_puff, "giant_spider", "...a puff, the mosaic coarser") \
  X(giant_spider_death_flash, "giant_spider", "...a flash") \
  X(giant_spider_leaves_48, "giant_spider", "on level 48: what comes after it") \
  X(giant_spider_leaves_36, "giant_spider", "on level 36: a gold sparkle") \
  X(giant_spider_sparkle_again, "giant_spider", "...no room: tried again") \
  X(giant_spider_after_waits, "giant_spider", "...18 records about: a wait") \
  X(giant_spider_after_again, "giant_spider", "...no room: tried again") \
  X(giant_spider_tile_36, "giant_spider", "$83:B11F: the tile put down, level 36") \
  X(giant_spider_ends, "giant_spider", "its thread ends") \
  X(giant_spider_picture_waits, "giant_spider", "$83:A4F1: the last picture not up yet") \
  X(giant_spider_picture_put, "giant_spider", "...a new one put up") \
  X(giant_spider_flashing, "giant_spider", "$83:A4A0: flashing, a frame more") \
  X(giant_spider_unflash, "giant_spider", "...the flash over") \
  X(giant_spider_flash, "giant_spider", "...hit: a flash begun") \
  X(giant_spider_flash_last, "giant_spider", "...on its last life, its colours too") \
  X(giant_spider_nobody_near, "giant_spider", "$83:A87B: nobody within reach") \
  X(giant_spider_player_near, "giant_spider", "...a player") \
  X(giant_spider_other_near, "giant_spider", "...something else") \
  X(giant_spider_probe_told, "giant_spider", "$83:A8ED: a box told at a probe") \
  X(giant_spider_probe_wide, "giant_spider", "...its wide test stops it") \
  X(giant_spider_probe_ground, "giant_spider", "...the ground stops it") \
  X(giant_spider_steps, "giant_spider", "...it steps, and its parts with it") \
  X(giant_spider_stopped, "giant_spider", "$83:AAFC: stopped, a new way") \
  X(giant_spider_to_spiders, "giant_spider", "...by the draw, to its spiders") \
  X(giant_spider_to_webs, "giant_spider", "...by the draw, to spit") \
  X(giant_spider_goes_on, "giant_spider", "...or on its way") \
  X(giant_spider_no_spiders, "giant_spider", "$83:AB3F: fifteen records about, no spiders") \
  X(giant_spider_script_begins, "giant_spider", "$83:A552: the mouth's script begun") \
  X(giant_spider_script_ends, "giant_spider", "...at its end") \
  X(giant_spider_script_plays, "giant_spider", "...its next picture") \
  X(giant_spider_spiders_no_room, "giant_spider", "$83:AB58: no room left for spiders") \
  X(giant_spider_spiders_36, "giant_spider", "...one on level 36") \
  X(giant_spider_spider_no_room, "giant_spider", "...no room for one") \
  X(giant_spider_spider, "giant_spider", "...a spider begun") \
  X(giant_spider_no_webs, "giant_spider", "$83:ABDB: no player near: no spit") \
  X(giant_spider_webs, "giant_spider", "...it spits") \
  X(giant_spider_webs_done, "giant_spider", "$83:AC13: done spitting") \
  X(giant_spider_webs_again, "giant_spider", "...the next shot, the next way round") \
  X(giant_spider_webs_full, "giant_spider", "$83:A79D: three shots out already") \
  X(giant_spider_webs_none_free, "giant_spider", "...no slot free") \
  X(giant_spider_web, "giant_spider", "...a shot") \
  X(giant_spider_hit_self, "giant_spider_collide", "its handler: the part touched wears id 0 or 9") \
  X(giant_spider_hit_flashing, "giant_spider_collide", "...flashing: no hit") \
  X(giant_spider_hit_ignore, "giant_spider_collide", "...an id below a player's shot's") \
  X(giant_spider_hit_tossed, "giant_spider_collide", "...$60 or $70, by the tick") \
  X(giant_spider_hit_6f, "giant_spider_collide", "...$6F, by the tick") \
  X(giant_spider_hit_as_5c, "giant_spider_collide", "...$61 or $62, as $5C") \
  X(giant_spider_hit_turns, "giant_spider_collide", "...stung enough to turn") \
  X(giant_spider_hit_broken, "giant_spider_collide", "...its health under nought") \
  X(giant_spider_hit_no_damage, "giant_spider_collide", "...a hit that cost nothing") \
  X(giant_spider_hit_hurt, "giant_spider_collide", "...a hit") \
  X(spider_hit_ignore, "spider_collide", "a spider touched by an id below a shot's") \
  X(spider_hit_dead, "spider_collide", "...$5E: dead") \
  X(spider_hit_freeze, "spider_collide", "...$5D, into $81:847E") \
  X(spider_hit_died, "spider_collide", "...its health under nought") \
  X(spider_hit_no_damage, "spider_collide", "...a hit that cost nothing") \
  X(spider_hit_survived, "spider_collide", "...a hit, and into $81:8506") \
  X(palcycle_head_stepped, "palcycle_head", "Dr. Tongue's head's colours: the next row") \
  X(palcycle_head_restarted, "palcycle_head", "...and after the eighth, the first") \
  X(dr_tongue_picture_plain, "dr_tongue", "a picture put up as it is") \
  X(dr_tongue_picture_mirrored, "dr_tongue", "a picture put up mirrored") \
  X(dr_tongue_unflash, "dr_tongue", "its flash over: its colours back") \
  X(dr_tongue_flash, "dr_tongue", "hit: its colours white for two frames") \
  X(dr_tongue_picture_ticks, "dr_tongue", "twelve frames since its picture changed") \
  X(dr_tongue_picture_new, "dr_tongue", "another picture wanted, put up") \
  X(dr_tongue_tongue_back, "dr_tongue", "a tongue coming back") \
  X(dr_tongue_tongue_bites, "dr_tongue", "...each fourth frame it hurts about it") \
  X(dr_tongue_tongue_goes, "dr_tongue", "a tongue going out") \
  X(dr_tongue_tongue_side, "dr_tongue", "...across") \
  X(dr_tongue_tongue_down, "dr_tongue", "...down") \
  X(dr_tongue_tongue_turns, "dr_tongue", "a tongue at its end, or stopped: back") \
  X(dr_tongue_tongue_gone, "dr_tongue", "a tongue in, its record freed") \
  X(dr_tongue_tongue_out, "dr_tongue", "a tongue sent out") \
  X(dr_tongue_nearest_near, "dr_tongue", "something near enough") \
  X(dr_tongue_nearest_player, "dr_tongue", "...a player, or a decoy") \
  X(dr_tongue_nearest_none, "dr_tongue", "...or nothing to go at") \
  X(dr_tongue_probe_told, "dr_tongue", "each 32nd frame, what is at a probe told") \
  X(dr_tongue_probe_open, "dr_tongue", "a probe not in a wall") \
  X(dr_tongue_probe_on_map, "dr_tongue", "...and on the map") \
  X(dr_tongue_moves, "dr_tongue", "it moves, its six records with it") \
  X(dr_tongue_facing_none, "dr_tongue", "no way faced: the way down") \
  X(dr_tongue_facing_plain, "dr_tongue", "its picture for a way faced") \
  X(dr_tongue_facing_mirrored, "dr_tongue", "...a way to the left, mirrored") \
  X(dr_tongue_broken, "dr_tongue", "its health gone under") \
  X(dr_tongue_life_gone, "dr_tongue", "a life gone: three puffs and 35 health") \
  X(dr_tongue_life_cry, "dr_tongue", "...a cry, with the sound set to 3") \
  X(dr_tongue_player_counted, "dr_tongue", "a player counted") \
  X(dr_tongue_player_above, "dr_tongue", "...above it") \
  X(dr_tongue_player_left, "dr_tongue", "...to its left") \
  X(dr_tongue_sweeps, "dr_tongue", "it sweeps from side to side above them") \
  X(dr_tongue_sweep_player_above, "dr_tongue", "a player above it: it goes to a side") \
  X(dr_tongue_sweep_stung, "dr_tongue", "hurt enough: it charges") \
  X(dr_tongue_sweep_target, "dr_tongue", "a player to go at") \
  X(dr_tongue_sweep_close, "dr_tongue", "within 12 across: it means to lick") \
  X(dr_tongue_sweep_target_above, "dr_tongue", "the player above it") \
  X(dr_tongue_sweep_left, "dr_tongue", "sweeping left") \
  X(dr_tongue_sweep_far, "dr_tongue", "twenty or more above the player") \
  X(dr_tongue_sweep_level, "dr_tongue", "between: neither") \
  X(dr_tongue_sweep_up, "dr_tongue", "under 85 above: up") \
  X(dr_tongue_sweep_down, "dr_tongue", "105 or more above: down") \
  X(dr_tongue_sweep_turns, "dr_tongue", "stopped: it turns") \
  X(dr_tongue_to_charge, "dr_tongue", "it charges") \
  X(dr_tongue_to_side, "dr_tongue", "it goes to a side") \
  X(dr_tongue_lick_above, "dr_tongue", "about to lick: the player above it") \
  X(dr_tongue_lick_waits, "dr_tongue", "...it sweeps on") \
  X(dr_tongue_lick_far, "dr_tongue", "40 or more across: it sweeps on") \
  X(dr_tongue_lick_tongue, "dr_tongue", "a tongue down, on its first two lives") \
  X(dr_tongue_lick_spits, "dr_tongue", "spitting, on its last two") \
  X(dr_tongue_spit_pair, "dr_tongue", "two shots down") \
  X(dr_tongue_lick_begins, "dr_tongue", "no tongue out: it licks") \
  X(dr_tongue_licking_done, "dr_tongue", "its licking over") \
  X(dr_tongue_licking_aim, "dr_tongue", "each fourth frame of it, aimed again") \
  X(dr_tongue_licking_above, "dr_tongue", "...the player above it") \
  X(dr_tongue_licking_tongue, "dr_tongue", "...a tongue down") \
  X(dr_tongue_licking_spits, "dr_tongue", "...spitting") \
  X(dr_tongue_licking_spit_pair, "dr_tongue", "...two shots down") \
  X(dr_tongue_back_to_sweep, "dr_tongue", "back to sweeping") \
  X(dr_tongue_sides, "dr_tongue", "it goes up and down at a side") \
  X(dr_tongue_side_two_players, "dr_tongue", "two players") \
  X(dr_tongue_side_split, "dr_tongue", "...on its two sides: it charges") \
  X(dr_tongue_side_stung, "dr_tongue", "hurt enough: it charges") \
  X(dr_tongue_side_target, "dr_tongue", "a player to go at") \
  X(dr_tongue_side_level, "dr_tongue", "within 12 of the player: it means to lick") \
  X(dr_tongue_side_player_left, "dr_tongue", "the player to its left") \
  X(dr_tongue_side_rises, "dr_tongue", "going up") \
  X(dr_tongue_side_far, "dr_tongue", "twenty or more across") \
  X(dr_tongue_side_between, "dr_tongue", "between: neither") \
  X(dr_tongue_side_away, "dr_tongue", "under 85 across: away") \
  X(dr_tongue_side_closer, "dr_tongue", "105 or more across: closer") \
  X(dr_tongue_side_turns, "dr_tongue", "stopped: it turns") \
  X(dr_tongue_side_lick_waits, "dr_tongue", "about to lick across: it goes on") \
  X(dr_tongue_side_lick_begins, "dr_tongue", "no tongue out: it licks") \
  X(dr_tongue_side_lick_far, "dr_tongue", "80 or more off: it goes on") \
  X(dr_tongue_side_lick_right, "dr_tongue", "to the right") \
  X(dr_tongue_side_lick_tongue, "dr_tongue", "a tongue across, on its first two lives") \
  X(dr_tongue_side_lick_spits, "dr_tongue", "spitting, on its last two") \
  X(dr_tongue_side_spit_pair, "dr_tongue", "two shots across") \
  X(dr_tongue_side_spit_right, "dr_tongue", "...to the right") \
  X(dr_tongue_side_licking_done, "dr_tongue", "its licking over") \
  X(dr_tongue_side_licking_aim, "dr_tongue", "each fourth frame of it, aimed again") \
  X(dr_tongue_side_licking_tongue, "dr_tongue", "...a tongue across") \
  X(dr_tongue_side_licking_spits, "dr_tongue", "...spitting") \
  X(dr_tongue_side_licking_spit_pair, "dr_tongue", "...two shots across") \
  X(dr_tongue_bounces, "dr_tongue", "it goes off a way at random") \
  X(dr_tongue_charges, "dr_tongue", "it charges at the nearest player") \
  X(dr_tongue_charge_wanders, "dr_tongue", "going its way") \
  X(dr_tongue_charge_aims, "dr_tongue", "going at the player") \
  X(dr_tongue_charge_steps, "dr_tongue", "a step") \
  X(dr_tongue_charge_stops, "dr_tongue", "stopped, or its time up") \
  X(dr_tongue_charge_done, "dr_tongue", "its way gone: back to sweeping") \
  X(dr_tongue_charge_bounce, "dr_tongue", "its charge over: off at random") \
  X(dr_tongue_tiles_sent, "dr_tongue", "the head's tiles are up") \
  X(dr_tongue_colours_begun, "dr_tongue", "its colours' turning begun") \
  X(dr_tongue_begins, "dr_tongue", "Dr. Tongue appears") \
  X(dr_tongue_tongues_wait, "dr_tongue", "dead: a tongue still out") \
  X(dr_tongue_dies, "dr_tongue", "its last life gone, its tongues in") \
  X(dr_tongue_pays, "dr_tongue", "whoever hit it last is paid 20,000") \
  X(dr_tongue_blinks, "dr_tongue", "no player within 65: he blinks") \
  X(dr_tongue_blink_cry, "dr_tongue", "...and every 45 frames a cry") \
  X(dr_tongue_drinks, "dr_tongue", "a player near: he drinks the potion") \
  X(dr_tongue_cry, "dr_tongue", "a cry, with the sound set to 3") \
  X(dr_tongue_death, "dr_tongue", "twelve puffs, its colours flashing") \
  X(dr_tongue_death_flash, "dr_tongue", "the mosaic coarser, and a flash") \
  X(dr_tongue_death_puff, "dr_tongue", "...or a puff") \
  X(dr_tongue_door, "dr_tongue", "the map's block at (4, 2) put down again") \
  X(dr_tongue_shot_begins, "dr_tongue_shot", "a shot") \
  X(dr_tongue_shot_shown, "dr_tongue_shot", "half a second hidden: it flies") \
  X(dr_tongue_shot_gone, "dr_tongue_shot", "gone: it pops") \
  X(dr_tongue_shot_homes, "dr_tongue_shot", "each fourth frame, it turns to the nearest") \
  X(dr_tongue_shot_turns_x, "dr_tongue_shot", "...faster across, to 3") \
  X(dr_tongue_shot_turns_y, "dr_tongue_shot", "...faster down, to 3") \
  X(dr_tongue_shot_flies, "dr_tongue_shot", "a step") \
  X(dr_tongue_shot_ends, "dr_tongue_shot", "in a wall, or three seconds up") \
  X(dr_tongue_shot_frame, "dr_tongue_shot", "its next picture") \
  X(dr_tongue_hit_self, "dr_tongue_collide", "its handler: the record touched wears id 0 or 9") \
  X(dr_tongue_hit_flashing, "dr_tongue_collide", "...it is flashing") \
  X(dr_tongue_hit_ignore, "dr_tongue_collide", "...an id below a player's shot's") \
  X(dr_tongue_hit_touched, "dr_tongue_collide", "...a player's touch: off at random") \
  X(dr_tongue_hit_tossed, "dr_tongue_collide", "...$60 or $70, as $5D or $5C") \
  X(dr_tongue_hit_6f, "dr_tongue_collide", "...$6F, as $5D, $63 or $5C") \
  X(dr_tongue_hit_as_5c, "dr_tongue_collide", "...$61 or $67, as $5C") \
  X(dr_tongue_hit_62, "dr_tongue_collide", "...$62, as $5C one tick in four") \
  X(dr_tongue_hit_broken, "dr_tongue_collide", "...its health under nought") \
  X(dr_tongue_hit_no_damage, "dr_tongue_collide", "...a hit that cost nothing") \
  X(dr_tongue_hit_hurt, "dr_tongue_collide", "...a hit") \
  X(dr_tongue_shot_hit_ignore, "dr_tongue_shot_collide", "its shot touched by an id below a player's shot's") \
  X(dr_tongue_shot_hit, "dr_tongue_shot_collide", "...by a player, or a player's shot: gone") \
  X(level_end_lit, "level_end_fading_in", "the screen faded in") \
  X(level_end_saved_cut, "level_end_fading_in", "the two saved more than ten: one fewer each") \
  X(level_end_saved_shown, "level_end_ticked", "a neighbour saved shown") \
  X(level_end_saved_row, "level_end_saved_b_heard", "five shown: each paid for") \
  X(level_end_saved_paid, "level_end_paid_a", "50 points for a neighbour") \
  X(level_end_no_bonuses, "level_end_ticked", "the level lists no bonuses") \
  X(level_end_bonus_unported, "level_end_ticked", "a bonus whose handler is not ported: the 65816 runs it") \
  X(level_end_bonus_paid, "level_end_ticked", "a bonus paid") \
  X(level_end_bonus_none, "level_end_ticked", "...of nothing: the other sound") \
  X(level_end_more_saved, "level_end_ticked", "both playing, and one saved more") \
  X(level_end_ten_saved, "level_end_ticked", "ten saved by a player") \
  X(level_end_frankenstein_bonus, "level_end_ticked", "two or more Frankenstein's monsters killed: FRANKENSTEIN DESTROY BONUS") \
  X(level_end_bonus_cfeb, "level_end_ticked", "the bonus at $82:CFEB: $1FE4 and $1FE6") \
  X(level_end_ten_cheerleaders, "level_end_ticked", "TEN CHEERLEADER BONUS: ten saved between the two") \
  X(level_end_massive_destruction, "level_end_ticked", "MASSIVE DESTRUCTION: $1FC2 50 or more") \
  X(level_end_pass_completion, "level_end_ticked", "BONUS FOR PASS COMPLETION: $1FC4 ten or more") \
  X(level_end_weed_cutting, "level_end_ticked", "WEED CUTTING BONUS: $1FC8 300 or more") \
  X(level_end_no_bazooka, "level_end_ticked", "NO BAZOOKA FIRED BONUS: $1FCC nought") \
  X(level_end_martian_bubbled, "level_end_ticked", "MARTIAN BUBBLED BONUS: $1FDC ten or more") \
  X(level_end_monster_frozen, "level_end_ticked", "MONSTER FROZEN BONUS: $1FE0 40 or more") \
  X(level_end_extermination, "level_end_ticked", "EXTERMINATION BONUS: $1FD4 ten or more") \
  X(level_end_chainsaw_begone, "level_end_ticked", "CHAINSAW BEGONE: $1FD0, with the other's, seven or more") \
  X(level_end_fish_fry, "level_end_ticked", "FISH FRY BONUS: $1FD8, with the other's, ten or more") \
  X(level_end_vampire_destroyed, "level_end_ticked", "VAMPIRE DESTROYED: $1FEC, with the other's, two or more") \
  X(level_end_level_bonus, "level_end_ticked", "the level's own bonus, $82:D0CB") \
  X(level_end_level_words, "level_end_ticked", "...with words and a wait for a pad") \
  X(level_end_counts_up, "level_end_ticked", "a score a hundred nearer") \
  X(level_end_bonuses_paid, "level_end_ticked", "the bonuses paid: the lives") \
  X(level_end_life_earned, "level_end_ticked", "a score past the next life") \
  X(level_end_life_as_saved, "level_end_ticked", "...and under ten saved: a neighbour more instead") \
  X(level_end_lives_full, "level_end_ticked", "...or five lives: 5,000 points instead") \
  X(level_end_password, "level_end_ticked", "a level whose number is a multiple of four: the password") \
  X(level_end_rests, "level_end_ticked", "no password: three seconds") \
  X(level_end_rest_cut, "level_end_rest_waited", "...cut short by a pad") \
  X(vampire_entered, "ts_vampire_enter", "a vampire's start: its place in the level's list marked gone") \
  X(game_lost, "ts_game_lost", "nobody left playing: carry set, and out of the main loop") \
  X(item_use_ghost, "player_potion", "slot 3's potion: one fewer, and to its change") \
  X(item_use_random, "player_potion", "the random potion: to its draw") \
  X(wander_begun, "ts_wander_begin", "the random potion's wanderer begun") \
  X(wander_turned_away, "ts_wander_drawn", "a draw of 1: the way opposite the pad's") \
  X(wander_followed_pad, "ts_wander_drawn", "a draw of 2: the pad's") \
  X(wander_near, "ts_wander_nearest", "a player within $41: toward them") \
  X(wander_far, "ts_wander_nearest", "...or not, and it moved: slowly on") \
  X(wander_stood, "ts_wander_nearest", "...or it stood still: a way at random") \
  X(wander_over, "ts_wander_drawn", "its frames spent: the end") \
  X(wander_ends_spent, "ts_wander_ends", "the end: the flashing") \
  X(wander_ends_asked, "ts_wander_ends", "...or something asks it to end") \
  X(wander_ended, "ts_wander_ended", "its words cleared, and can be touched") \
  X(box_colours_set, "box_colours_set", "the box: the screen's colours set, and brightened") \
  X(box_brighter, "box_up_job", "two brighter") \
  X(box_brightest, "box_up_job", "...or at the top: to the dimming") \
  X(box_dimmer, "box_down_job", "two dimmer") \
  X(box_dimmed, "box_down_job", "...or at the bottom: the level's colours back") \
  X(ppu_multiply, "ppu_multiply", "A by X, by the PPU's multiplier") \
  X(spirit_made, "ts_spirit_made", "a spirit from the box: its record") \
  X(spirit_found, "ts_spirit_placed", "a look: something to chase") \
  X(spirit_gave_up, "ts_spirit_placed", "...or the looks spent: it flies off") \
  X(spirit_lost, "ts_spirit_woke", "the one it chased gone: another look") \
  X(spirit_told, "ts_spirit_woke", "...or near enough: everything about it told") \
  X(spirit_tired, "ts_spirit_woke", "...or between, with no tries left: another look") \
  X(spirit_chased, "ts_spirit_woke", "...or with tries: toward it") \
  X(spirit_on_course, "ts_spirit_bearing", "the way it goes already toward it") \
  X(spirit_turned_up, "ts_spirit_bearing", "...or a step round one way") \
  X(spirit_turned_down, "ts_spirit_bearing", "...or the other") \
  X(spirit_gone, "ts_spirit_woke", "flown off: to its end") \
  X(item_use_box, "player_potion", "the box: to its opening") \
  X(box_busy, "ts_box_open", "the box, with spirits out: refused") \
  X(box_opened, "ts_box_open", "...or opened") \
  X(box_all_gone, "ts_box_waited", "all three spirits gone") \
  X(random_drew_monster, "ts_random_drawn", "the random potion: the monster drawn") \
  X(random_drew_other, "ts_random_drawn", "...or another") \
  X(random_monster_blocked, "ts_random_monster_asked", "the monster, on solid ground: nothing") \
  X(random_monster, "ts_random_monster_asked", "...or not: one fewer, and the change") \
  X(random_healed, "ts_random_healed", "health back to ten") \
  X(random_poisoned, "ts_random_poisoned", "health halved") \
  X(random_sped, "ts_random_sped", "the running shoes") \
  X(one_fewer_left, "ts_one_fewer", "one fewer, and some left") \
  X(one_fewer_none, "ts_one_fewer", "...or none: the next item") \
  X(potion_pictured, "ts_potion_pictured", "a potion drunk: its pictures, by the player") \
  X(flash_begun, "ts_flash_begin", "the flashing begun") \
  X(flash_again, "ts_flash_hidden", "...another flash") \
  X(flash_over, "ts_flash_hidden", "...or the last") \
  X(ghost_begun, "ts_ghost_begin", "the potion of slot 3 drunk") \
  X(ghost_ends_spent, "ts_ghost_ends", "its frames spent: the ground asked about") \
  X(ghost_ends_asked, "ts_ghost_ends", "...or something asks it to end") \
  X(ghost_ends_clear, "ts_ghost_ends_asked", "clear ground: it ends, with the flashing") \
  X(ghost_ends_later, "ts_ghost_ends_asked", "...or solid: five frames more") \
  X(ghost_ended, "ts_ghost_ended", "its words cleared, to the hands back") \
  X(artifact_made, "ts_artifact_made", "weapon 4's shot: its record, off the screen") \
  X(artifact_stepped, "ts_artifact_woke", "a step: its picture, and where its owner is") \
  X(artifact_masked, "ts_artifact_woke", "...a picture whose mask clears flags") \
  X(artifact_ended, "ts_artifact_woke", "...or the eighth past: to its end") \
  X(sparkle_made, "ts_sparkle_made", "a sparkle's record, with no handler") \
  X(sparkle_waits, "ts_sparkle_asked", "nobody near: three ticks more") \
  X(sparkle_let_go, "ts_sparkle_gone", "...or somebody came: the record let go") \
  X(sparkle_found, "ts_sparkle_asked", "a player within $55") \
  X(sparkle_blinked, "ts_sparkle_asked", "...or not: a frame of the blink") \
  X(sparkle_ticked, "ts_sparkle_asked", "...or its countdown started again, with its tick") \
  X(sparkle_quiet, "ts_sparkle_asked", "...or without, another sample set loaded") \
  X(level_done, "ts_level_done", "the level done and the screen black: carry clear, and out") \
  X(level_next_credits, "ts_level_next", "the main thread after a level: 49 next, the credits") \
  X(level_next_last, "ts_level_next", "...or 48, the last level's ending") \
  X(level_next_screen, "ts_level_next", "...or the screen after a level") \
  X(level_step_on, "ts_level_step", "the level number a step on") \
  X(level_step_wraps, "ts_level_step", "...or past the records, back to nought") \
  X(fade_out_darker, "ts_fade_out_step", "the fade to black: a step darker, and another tick") \
  X(fade_out_black, "ts_fade_out_step", "...or under nought: blanked, and a `WAI`") \
  X(main_back_over, "ts_main_back", "the main thread back from the level: the game over") \
  X(main_back_next, "ts_main_back", "...or the next level") \
  X(level_ending_none_rescued, "ts_level_ending", "no neighbours left, and none saved: the game is lost") \
  X(level_ending_first_leaves, "ts_level_ending", "...or the first player playing: their way out begun") \
  X(level_ending_first_out, "ts_level_ending", "...or not playing") \
  X(level_ending_second_leaves, "ts_level_ending_second", "the second player playing: their way out begun") \
  X(level_ending_second_out, "ts_level_ending_second", "...or not: the second loop's first sleep") \
  X(object_put_back_in_gone, "object_put_back", "what was held put back where an object was taken") \
  X(object_put_back_at_end, "object_put_back", "...or at the list's end, which moves on") \
  X(stuck_state_ended, "ts_stuck_freed", "the last frame stuck: the ordinary state again") \
  X(panel_side_first, "ts_panel_side", "the first player's side of the panel") \
  X(panel_side_second, "ts_panel_side", "...or the second's") \
  X(vampire_start_heard, "ts_vampire_made", "its record made, where the sample set has its sound: sound $26") \
  X(vampire_start_unheard, "ts_vampire_made", "...or not, and it goes on to come at whoever is nearest") \
  X(creature_unhandled, "ts_*_dead", "a werewolf or a chainsaw maniac dead: no handler") \
  X(werewolf_second_freed, "ts_werewolf_unhandled", "...and the werewolf's second record freed") \
  X(chainsaw_counted, "ts_chainsaw_scored", "the maniac counted by the side that killed it, and its last pictures") \
  X(chainsaw_ended, "ts_chainsaw_ended", "...its weight given back, and its record freed") \
  X(hover_begun, "ts_hover_enter", "the hoverer begun, with its weight") \
  X(hover_made, "ts_hover_made", "...its record and handler, and its first sleep") \
  X(hover_found, "ts_hover_ranged", "a player within range, which it steers by") \
  X(hover_drops, "ts_hover_ranged", "...close across under it, on a draw: it drops something") \
  X(hover_stopped, "ts_hover_ground_x", "the ground or something in the way stopped it, and it turns about") \
  X(hover_turned, "ts_hover_ground_x", "...or its count ran out, and it turns about") \
  X(hover_died, "ts_hover_ground_x", "its fate set: it leaves the loop") \
  X(hover_ended, "ts_hover_ended", "its weight given back, and its record freed") \
  X(drop_made, "ts_drop_made", "the thing dropped, under the hoverer") \
  X(drop_stopped, "ts_drop_woke", "...told to stop, and freed at once") \
  X(drop_landed, "ts_drop_ground", "...it reached the ground: its pictures") \
  X(drop_spent, "ts_drop_ground", "...or fell its 45 ticks without, and the same") \
  X(prize_blast_begun, "ts_prize_blast", "the fourth's blast begun beside the player") \
  X(prize_blast_ended, "ts_prize_blast_shown", "...its pictures over: its weight given back, and its record freed") \
  X(breakable_marked, "ts_breakable_broken", "broken: its place in the level's list marked gone") \
  X(breakable_unmarked, "ts_breakable_broken", "...or it had none") \
  X(breakable_ended, "ts_breakable_gone", "its weight given back, and its record freed") \
  X(chainsaw_second_freed, "ts_chainsaw_freed", "...and the second record it had") \
  X(zombie_freed, "ts_zombie_freed", "a zombie's weight given back, after its record") \
  X(clone_freed, "ts_clone_freed", "...or the hunting clone's") \
  X(werewolf_counted, "ts_werewolf_counted", "a werewolf a player killed: counted, and its last pictures") \
  X(vampire_counted, "ts_vampire_counted", "a vampire a player killed: counted, and by the killer's side") \
  X(vampire_spent, "vampire_struck_shown", "struck with its strength spent: it flies off") \
  X(vampire_fled, "vampire_frame", "a frame of its flight") \
  X(vampire_gone, "vampire_frame", "...off the level or the screen: its loop ends") \
  X(fishman_died, "ts_fishman_fate", "a fishman dead: told of nothing more") \
  X(fishman_second_freed, "ts_fishman_unhandled", "...and its second record freed") \
  X(fishman_counted, "ts_fishman_counted", "...counted, by the side that killed it, and heard") \
  X(fishman_patrol_ended, "ts_fishman_patrol_ended", "a patrolling fishman's weight given back, and its record freed") \
  X(fishman_patrol_second_freed, "ts_fishman_patrol_freed", "...and its second record") \
  X(bolt_entered, "ts_bolt_enter", "a bolt begun: its weight and its sound") \
  X(bolt_made, "ts_bolt_made", "...its record, its handler, and its first sleep") \
  X(pause_dimmed, "ts_pause_dim", "a pause: the screen dimmed") \
  X(pause_over, "ts_pause_over", "...Start let go of again: the volume up") \
  X(pause_resumed, "ts_pause_resumed", "...and the screen bright again") \
  X(main_frame_rest, "ts_main_frame_rest", "the main loop's frame after a pause: on") \
  X(main_frame_rest_nobody, "ts_main_frame_rest", "...or nobody playing") \
  X(main_frame_rest_saved, "ts_main_frame_rest", "...or no neighbours left") \
  X(pose_bounce_rose, "pose_bounce", "up from a trampoline") \
  X(pose_bounce_fell, "pose_bounce", "...and down onto it again") \
  X(pose_bounce_down, "pose_bounce", "...and down, on the tile the walk found") \
  X(pose_bounce_again, "pose_bounce", "......which has bit 3, so a wait on it") \
  X(pose_bounce_waited, "pose_bounce_wait", "on it, between two bounces") \
  X(pose_bounce_jumped, "pose_bounce_wait", "...or the wait over, and a jump off it") \
  X(pose_bounce_partner_far, "pose_bounce_wait", "...or not, the other player too far: the other bounce") \
  X(pose_bounce_jump_again, "pose_bounce_wait", "...or a jump off onto bit 0 and not bit 8: the other bounce") \
  X(pose_bounced_again, "pose_bounce_wait", "the other bounce begun, where they are") \
  X(pose_bounce_up_fast, "pose_bounce_up", "the other bounce: up, fast") \
  X(pose_bounce_up_slowed, "pose_bounce_up", "...or under four, and the next handler") \
  X(pose_bounce_top_shown, "pose_bounce_top", "about the top: the second or third picture") \
  X(pose_bounce_top_down, "pose_bounce_top", "...or the fourth") \
  X(pose_bounce_top_passed, "pose_bounce_top", "...or past it, and the last handler") \
  X(pose_bounce_fall_on, "pose_bounce_fall", "falling") \
  X(pose_bounce_fall_down, "pose_bounce_fall", "...or down") \
  X(pose_bounced_off, "pose_bounce_off", "off it, across the ground") \
  X(pose_bounce_off_again, "pose_bounce_off", "...and down on a trampoline again") \
  X(pose_bounce_off_down, "pose_bounce_off", "...or down on the ground") \
  X(pose_bounce_lay, "pose_bounce_landed", "down beside it, a frame of the wait") \
  X(pose_bounce_got_up, "pose_bounce_landed", "...or the wait over, and up") \
  X(pose_bounce_soaked, "pose_bounce_landed", "...or the wait over in the water: stopped at the sound") \
  X(pose_swim_waited, "pose_swim", "a frame of a picture's ten") \
  X(pose_swim_stroked, "pose_swim", "the next picture of the stroke") \
  X(pose_swim_wrapped, "pose_swim", "...which is the first again") \
  X(pose_swim_still, "pose_swim", "facing nowhere: no movement") \
  /* The clones, in readable C: port/clone.h. */                                 \
  X(clone_copied, "clone_frame", "a frame of moving as its player moves") \
  X(clone_chased, "clone_frame", "a frame of coming for the nearer player") \
  X(clone_left, "clone_frame", "chasing with neither player near enough, so it leaves") \
  X(clone_new_picture, "clone_frame", "the walk cycle moved on") \
  X(clone_changed_mode, "clone_frame", "the mode ran out, and a random time of the other began") \
                                                                                   \
  /* $81:CCE8 -- the slimes' frame. */                                             \
  X(slime_crawled, "slime_frame", "a pass of going straight on") \
  X(slime_felt, "slime_frame", "a pass of feeling along what turned it") \
  X(slime_turned_back, "slime_frame", "...where the way back round was clear, and taken") \
  X(slime_met_ground, "slime_frame", "solid ground where the lunge would end") \
  X(slime_met_someone, "slime_frame", "...or somebody standing there") \
  X(slime_faced, "slime_frame", "a turn towards whoever is nearest") \
  X(slime_faced_diagonal, "slime_frame", "...who was on a diagonal, so the table chose the axis") \
  X(slime_chose_attack, "slime_frame", "thinking: the draw said attack") \
  X(slime_chose_face, "slime_frame", "...or turn to face") \
  X(slime_set_off, "slime_frame", "an attack thought better of: a random way instead") \
  X(slime_attacked, "slime_frame", "...or begun: its handler taken away, and off to its pictures") \
  X(slime_left, "slime_frame", "...or carry on, with neither player near, so it leaves") \
  X(slime_flash_ended, "slime_frame", "the last pass of a hit's flash") \
  X(slime_lunge_ended, "slime_frame", "the fifth picture, and the record moved up") \
  X(slime_glob_turned, "slime_glob_frame", "the top of its rise: moved across, to fall") \
  X(slime_glob_landed, "slime_glob_frame", "on the ground, so the splash is next") \
                                                                                   \
  /* $81:99F6, $81:9A5A -- the martians' frame. */                                 \
  X(martian_walked, "martian_frame", "a pass of walking") \
  X(martian_arrived, "martian_frame", "a pass of coming in across the top") \
  X(martian_held_fire, "martian_frame", "something lined up with it while it cooled") \
  X(martian_fired, "martian_frame", "...or with nothing to wait for, arriving: it fired, and the frame ends at the shot's spawn") \
  X(martian_walker_fired, "martian_frame", "...or walking: likewise") \
  X(martian_woke, "martian_wake", "the rest of a walking pass that fired") \
  X(martian_arrival_woke, "martian_wake", "the rest of an arriving pass that fired") \
  X(martian_arrival_entered, "ts_martian_arrival_enter", "a martian that comes in over the top: its place asked about") \
  X(martian_arrival_blocked, "ts_martian_arrival_placed", "...which is in the ground or off the level, so there is none") \
  X(martian_arrival_free, "ts_martian_arrival_placed", "...which is free") \
  X(player_flashing_last_frame, "player_flashing_state", "the frame the flashing ends on: as far as the call that ends it") \
  X(player_flashing_ended, "ts_flashing_end", "a player's flashing ended: drawn again, and the state under it put back") \
  X(player_hit_shown, "ts_player_hit_show", "a player hit: the picture they had is kept while they are shown hurt") \
  X(player_hit_back, "ts_player_hit_shown", "...and put back") \
  X(martian_began, "martian_begin", "a martian's record and its page set up") \
  X(martian_shot_begun, "martian_shoot", "the picture it fires in, and the shot's thread asked for") \
  X(martian_shot_cooling, "martian_shoot", "called while it cools: one counted off") \
  X(martian_shown, "martian_show", "the walking picture, called by the ROM") \
  X(martian_backed_off, "martian_frame", "a look that found its target too close") \
  X(martian_lined_up, "martian_frame", "...or near enough to line up with") \
  X(martian_approached, "martian_frame", "...or far enough to come closer to") \
  X(martian_left, "martian_frame", "...or out of sight, with neither player near, so it leaves") \
  X(martian_rested, "martian_frame", "the pass in four on which it does not step") \
  X(martian_step_refused, "martian_frame", "a step whose second axis was not allowed") \
  X(martian_came_down, "martian_frame", "arriving: a player above it, so it walks from now") \
  X(martian_climbed, "martian_frame", "...too near above its target: up on a slant, two steps") \
  X(martian_dropped, "martian_frame", "...too far above: down on one") \
                                                                                   \
  /* $83:B299 -- the spiders' frame. */                                            \
  X(spider_wandered, "spider_frame", "a pass of going straight on") \
  X(spider_felt, "spider_frame", "a pass of feeling along what turned it") \
  X(spider_turned_back, "spider_frame", "...where the way back round was clear, and taken") \
  X(spider_turned, "spider_frame", "a step refused, so a quarter turn") \
  X(spider_took_aim, "spider_frame", "someone near enough to run at") \
  X(spider_gave_up, "spider_frame", "...or too far by the time it aimed again, so it wanders") \
  X(spider_ran, "spider_frame", "a pass of running at its target") \
  X(spider_ran_twice, "spider_frame", "...of two steps") \
  X(spider_left, "spider_frame", "nobody about and neither player near, so it leaves") \
                                                                                   \
  /* $82:ABBD -- the colour fade's frame. */                                        \
  X(palfade_row_moved, "palfade_frame", "a row with a colour not yet its target's") \
  X(palfade_background_spared, "palfade_frame", "the background's eighth row, which is left alone") \
  X(palfade_swept, "palfade_frame", "the eighth row of a sweep that moved something: send the colours") \
  X(palfade_over, "palfade_frame", "...or of one that moved nothing, and the thread ends") \
  X(palfade_slept_sooner, "palfade_frame", "it sleeps a tick less from now on") \
                                                                                   \
  /* $80:D468 -- a player stuck fast. */                                           \
  X(stuck_frame, "stuck", "a frame of being stuck") \
  X(stuck_hurt, "stuck", "the hurt timer had run out, so they are hit again") \
  X(stuck_shook, "stuck", "right after left or left after right: a shake") \
  X(stuck_turned, "stuck", "a direction held, which they turn to face") \
  X(stuck_freed, "stuck", "the countdown over: free, and their hands as they were") \
                                                                                   \
  /* $82:8138 -- the big figure's colours. */                                      \
  X(figure_colours_set, "figure_colours_set", "sixteen colours into the background's eighth row") \
  X(figure_sprite_colours_set, "figure_sprite_colours_set", "...or into the sprites' last row") \
                                                                                   \
  /* $82:DD5C -- the bystander's frame. */                                         \
  X(bystander_slept, "bystander_frame", "no player in the box") \
  X(bystander_met, "bystander_frame", "a player in the box") \
  X(bystander_one_drawn, "bystander_frame", "one record on screen, which is not looked at") \
  X(bystander_ended, "bystander_frame", "told to end") \
                                                                                   \
  /* $82:87B1, $82:83E3 -- the flying saucer's pass. */                            \
  X(saucer_hunted, "saucer_frame", "a pass hunting") \
  X(saucer_on_target, "saucer_frame", "its quarry under the spot: it opens over them") \
  X(saucer_far, "saucer_frame", "its quarry far off: it swoops") \
  X(saucer_spent_swooped, "saucer_frame", "out of shots, and the draw said swoop") \
  X(saucer_spent_opened, "saucer_frame", "...or said open") \
  X(saucer_shot, "saucer_frame", "a shot") \
  X(saucer_shot_waited, "saucer_frame", "the draw said shoot, too soon after the last") \
  X(saucer_changed_sides, "saucer_frame", "its quarry crossed it, and the spot changed sides") \
  X(saucer_held, "saucer_frame", "a slanted way, on the pass in four it does not move") \
  X(saucer_clamped, "saucer_frame", "a move from left of the left margin, brought to it") \
  X(saucer_edge_across, "saucer_frame", "the move across is off the level, and is not taken") \
  X(saucer_edge_down, "saucer_frame", "...and the move down") \
  X(saucer_lost_them, "saucer_frame", "on target with no player under the spot: it shuts and hunts") \
  X(saucer_on_target_wobbled, "saucer_frame", "on target, a step of the circle") \
  X(saucer_swooped, "saucer_frame", "a pass swooping") \
  X(saucer_swoop_stopped, "saucer_frame", "a swoop stopped by the level's edge") \
  X(saucer_swoop_over, "saucer_frame", "a swoop's passes ran out: it opens") \
  X(saucer_open_wobbled, "saucer_frame", "open, a step of the circle") \
  X(saucer_open_timed_out, "saucer_frame", "open for long enough: it shuts and hunts") \
  X(saucer_open_reached, "saucer_frame", "open with its quarry within reach: the same") \
  X(saucer_hatch_opened, "saucer_frame", "a record taken for the hatch") \
  X(saucer_hatch_shut, "saucer_frame", "...and given back") \
  X(saucer_hatch_turned, "saucer_frame", "the hatch's next picture") \
  X(saucer_flash_began, "saucer_frame", "hit since the last pass: the flash's colours and mosaic") \
  X(saucer_flash_over, "saucer_frame", "the flash ran out: its own colours again") \
  X(saucer_shown, "saucer_frame_shown", "the rest of a pass that slept showing the hatch") \
  X(saucer_lights_changed, "saucer_frame", "the fifth pass: the lights change") \
  X(saucer_shot_down, "saucer_frame", "its health gone: the thread goes on to its end") \
                                                                                   \
  /* $80:9748, $80:99C1 -- the two screens before a game. */                       \
  X(title_menu_waited, "title_menu_frame", "a pass with no press that counts") \
  X(title_menu_blinked, "title_menu_frame", "the tenth pass: the chosen one blinks") \
  X(title_menu_over, "title_menu_frame", "the count ran out, or a choice ran it out") \
  X(players_screen_waited, "players_screen_frame", "a pass with no press that counts") \
  X(players_screen_blinked, "players_screen_frame", "the tenth pass: who has not joined blinks") \
  X(players_screen_over, "players_screen_frame", "the count ran out") \
  X(title_menu_first_pass, "title_menu_pass", "the menu's first pass, with no count") \
  X(title_menu_confirm, "title_menu_frame", "a button that takes the choice") \
  X(title_menu_move, "title_menu_frame", "...or any other, and the other choice") \
  X(players_screen_first_pass, "players_screen_first_pass", "the screen's first pass") \
  X(players_screen_join, "players_screen_frame", "Start: a player joins") \
  X(players_screen_ignored, "players_screen_frame", "another button, with somebody joined") \
  X(players_screen_swap, "players_screen_frame", "...and with nobody: the characters change places") \
  X(title_menu_timed_out, "title_menu_result", "nobody chose") \
  X(title_menu_game, "title_menu_result", "the game was chosen") \
  X(title_menu_password, "title_menu_result", "...or a password, and whose pad enters it") \
  X(players_screen_left, "players_screen_over", "somebody joined") \
  X(players_screen_nobody, "players_screen_over", "nobody did: both sprites drawn a last frame") \
  X(title_menu_begin, "menus_title_menu_begin", "the menu's four words zeroed") \
  X(title_menu_moved, "menus_title_menu_moved", "after a move's sound: the wait begun again") \
  X(title_menu_confirmed, "menus_title_menu_confirmed", "after a choice's sound: the wait run out") \
  X(title_menu_flags_kept, "menus_title_menu_over", "the last test's flags pushed") \
  X(title_menu_fade_sleep, "menus_title_menu_fade_sleep", "sixteen frames for the fade") \
  X(title_menu_drift_stop, "menus_title_menu_drift_stop", "the backdrop's job, to be taken out") \
  X(title_menu_free_first, "menus_title_menu_free_first", "the first choice's record, to be freed") \
  X(title_menu_free_second, "menus_title_menu_free_second", "...and the second's") \
  X(title_menu_password_pad, "menus_title_menu_password_pad", "the pad pulled for the password's screen") \
  X(title_menu_password_checked, "menus_title_menu_password_checked", "what the password's check found, against a level") \
  X(title_menu_go, "menus_title_menu_go", "carry set: on to the players' screen") \
  X(players_screen_begin, "menus_players_screen_begin", "its counts zeroed and its scroll's job asked") \
  X(players_screen_joined, "menus_players_screen_joined", "after the first player's join") \
  X(players_screen_joined_2, "menus_players_screen_joined_2", "...and the second's") \
  X(players_screen_swapped, "menus_players_screen_swapped", "the portraits drawn again, and the sound") \
  X(players_screen_sleep, "menus_players_screen_sleep", "a tick to sleep, as after a swap's sound") \
  X(players_screen_fade_sleep, "menus_players_screen_fade_sleep", "sixteen frames for the fade") \
  X(players_screen_scroll_stop, "menus_players_screen_scroll_stop", "its scroll's job, to be taken out") \
  X(players_screen_free_first, "menus_players_screen_free_first", "the first sprite's record, to be freed") \
  X(players_screen_free_second, "menus_players_screen_free_second", "...and the second's") \
  X(players_screen_go, "menus_players_screen_go", "carry clear: a game") \
  X(players_screen_idle_free_first, "menus_players_screen_idle_free_first", "the first sprite's record, with nobody joined") \
  X(players_screen_idle_free_second, "menus_players_screen_idle_free_second", "...and the second's") \
  X(players_screen_idle, "menus_players_screen_idle", "carry set: the demonstration") \
  X(portraits_first, "menus_portraits_first", "the first player's portrait asked for") \
  X(portraits_second, "menus_portraits_second", "...and the second's") \
  X(portraits_send_ask, "menus_portraits_send_ask", "the job that sends them") \
  X(portraits_sent, "menus_portraits_sent", "...and its end") \
                                                                                   \
  /* $81:9878 chainsaw_frame -- the chainsaw maniac's four states. */              \
  X(chainsaw_charged, "chainsaw_frame", "a pass straight on") \
  X(chainsaw_charge_turned, "chainsaw_frame", "stopped by the ground: a quarter turn by a draw") \
  X(chainsaw_charge_wandered, "chainsaw_frame", "...or with no count left, a turn back and it wanders") \
  X(chainsaw_wandered, "chainsaw_frame", "a pass wandering") \
  X(chainsaw_gave_chase, "chainsaw_frame", "somebody within 300: it chases") \
  X(chainsaw_strode_turned, "chainsaw_frame", "a pass after a turn") \
  X(chainsaw_turn_over, "chainsaw_frame", "its passes after a turn ran out") \
  X(chainsaw_turned_at_opening, "chainsaw_frame", "the step a quarter turn round was clear, so it turned") \
  X(chainsaw_turned_back, "chainsaw_frame", "a step was refused, so it turned back") \
  X(chainsaw_chased, "chainsaw_frame", "a pass chasing") \
  X(chainsaw_swung, "chainsaw_frame", "somebody beside it and the draw let it: it swings") \
  X(chainsaw_lost_them, "chainsaw_frame", "nobody within 250: it charges") \
  X(chainsaw_on_them, "chainsaw_frame", "on the same spot as its quarry: the same") \
  X(chainsaw_chase_gave_up, "chainsaw_frame", "the 120th short step of a chase") \
  X(chainsaw_began_cutting, "chainsaw_frame", "a hedge beside it: it begins to cut") \
  X(chainsaw_died, "chainsaw_frame", "its health gone: the thread goes on to its end") \
  X(chainsaw_cut_pass, "chainsaw_cut_pass", "a pass in the cut's state, gone to its body") \
  X(chainsaw_stagger_pass, "chainsaw_cut_pass", "...or in the stagger's") \
  X(chainsaw_pass_shown, "chainsaw_pass_shown", "the end of a pass the cut took: shown, and its health tested") \
  X(chainsaw_swing_began, "chainsaw_frame", "a pass in the swing's state: the saw's record, and the first picture") \
  /* $81:9598 chainsaw_swing_next -- where a swing wakes. */              \
  X(chainsaw_swing_turned, "chainsaw_swing_next", "the next picture of the turn") \
  X(chainsaw_swing_wrapped, "chainsaw_swing_next", "...past the table's first way, so on from its last") \
  X(chainsaw_swing_ended, "chainsaw_swing_next", "the turn made: the saw's record freed, and a chase") \
                                                                                   \
  /* $81:E4B2, $81:E558 fishman_frame -- the fishman's states.      */             \
  X(fishman_swam, "fishman_frame", "a pass the way it faces") \
  X(fishman_swam_turned, "fishman_frame", "...and one turning at every opening") \
  X(fishman_turned_at_wall, "fishman_frame", "it could not swim on: a quarter turn") \
  X(fishman_turned_at_opening, "fishman_frame", "it could swim a quarter turn round, so it turned") \
  X(fishman_closed_in, "fishman_frame", "somebody within 128: it closes in") \
  X(fishman_looked_about, "fishman_frame", "the draw said stop and look about: it faces a way and shows its pictures") \
  X(fishman_looked_on, "fishman_look_about_after", "it has looked about, and swims on") \
  X(fishman_leapt, "fishman_frame", "it is to leap, and sleeps a few ticks first") \
  X(fishman_leap_off_level, "fishman_frame", "the spot a leap would come down is off the level") \
  X(fishman_leap_taken, "fishman_frame", "...or has somebody on it") \
  X(fishman_closing_in, "fishman_frame", "a pass closing in") \
  X(fishman_bit, "fishman_frame", "somebody within 24: it bites") \
  X(fishman_lost_them, "fishman_frame", "nobody within 175: it swims on, or leaves") \
  X(fishman_patrolled, "fishman_frame", "a pass of its patrol") \
  X(fishman_turned_about, "fishman_frame", "stopped on its patrol: it turns about") \
  X(fishman_patrol_bit, "fishman_frame", "patrolling with somebody within 24: it bites") \
  X(fishman_in_column, "fishman_frame", "somebody within 24 across: it lines up down") \
  X(fishman_in_row, "fishman_frame", "...or within 24 down: it lines up across") \
  X(fishman_lining_up_down, "fishman_frame", "a pass lining up down") \
  X(fishman_lining_up_across, "fishman_frame", "...and one across") \
  X(fishman_lined_up, "fishman_frame", "within 16: it patrols again") \
  X(fishman_flew, "fishman_frame", "a pass of a leap") \
  X(fishman_dived, "fishman_frame", "...and one of the dive back into the water") \
  X(fishman_came_down, "fishman_frame", "its height came to nothing: it has landed") \
  X(fishman_landed_ashore, "fishman_frame", "landed, and it sets off some way by a draw") \
  X(fishman_landed_lurking, "fishman_frame", "landed, the one that keeps to its pool") \
  X(fishman_stalked, "fishman_frame", "a pass on land, at whoever is nearest") \
  X(fishman_walk_stopped, "fishman_frame", "...stopped by the ground one way, so it looks for water past it") \
  X(fishman_found_water, "fishman_frame", "...and finds it: a few ticks, and the dive") \
  X(fishman_dived_stepped, "fishman_dive_wake", "the dive set up past the ground leaves carry clear: the step is taken") \
  X(fishman_stalk_found_water, "fishman_frame", "on land with water to go back to: it sleeps a few ticks first") \
  X(fishman_stalk_sweeps, "fishman_frame", "...somebody within 28 and to one side: it sweeps again") \
  X(fishman_stalk_beside, "fishman_frame", "...or under 8 across: a step all the same") \
  X(fishman_stalk_left, "fishman_frame", "...nobody within 175 and no player near: it leaves") \
  X(fishman_stalk_goes_about, "fishman_frame", "...or a player is: it goes about as the other one does") \
  X(fishman_sweep_turned, "fishman_frame", "landed: it turns to them, and stops at three pictures") \
  X(fishman_dive_began, "fishman_frame", "off the ground, and the first pass of the dive") \
  X(fishman_splashed, "fishman_frame", "back in the water: it stops at two pictures") \
  X(fishman_ashore_goes_after, "fishman_frame", "going about on land with somebody within 128: it walks at them") \
  X(fishman_ashore_found_water, "fishman_frame", "...with water to go back to: it sleeps a few ticks first") \
  X(fishman_ashore_stepped, "fishman_frame", "...a step the way it faces") \
  X(fishman_ashore_turned, "fishman_frame", "...stopped: a quarter turn") \
  X(fishman_ashore_turned_back, "fishman_frame", "...a quarter turn back, that way being clear") \
  X(fishman_bite_began, "fishman_frame", "a bite: its second record, at the first place round") \
  X(fishman_bite_went_on, "fishman_bite_tick", "the next place round") \
  X(fishman_bite_over_closes_in, "fishman_bite_tick", "eight ticks: the record goes, and it closes in again") \
  X(fishman_bite_over_patrols, "fishman_bite_tick", "...or the one that patrols does that again") \
  X(fishman_leap_too_short, "fishman_leap_wake", "the spot is under 32 across: no leap after all") \
  X(fishman_leap_began, "fishman_leap_wake", "the leap set up, and a splash left behind it") \
  X(fishman_dive_straight, "fishman_dive_wake", "the water is straight above or below: no dive") \
  X(fishman_dive_again,"fishman_dive_wake",   "the rest of the pass found water past the ground again, and dives again") \
  X(fishman_dive_set, "fishman_dive_wake", "the dive set up, from its next pass") \
  X(fishman_sweep_began, "fishman_sweep_begin", "its second record, at the first place in the ring") \
  X(fishman_wants_water, "fishman_sweep_after", "the sweep over: the one that keeps to its pool wants water") \
  X(fishman_swept_ashore, "fishman_sweep_after", "...and the other walks on") \
  X(fishman_swims_again, "fishman_splash_after", "in the water again, some way by a draw") \
  X(fishman_splash_began, "fishman_splash_begin", "the splash a leap leaves: its record, to its pictures") \
  X(fishman_left, "fishman_frame", "neither player within 208: it leaves") \
  X(sched_tables_cleared, "sched_tables_clear", "the threads' tables and the vblank queues cleared") \
  X(top_scores_defaulted, "top_scores_default", "the cartridge's top scores copied in") \
  X(fishman_landing_good, "fishman_landing", "all six tiles are somewhere to land") \
  X(fishman_landing_bad, "fishman_landing", "one of them is not") \
  X(fishman_begin_no_room, "fishman_patrol_begin", "the level has no room for it") \
  X(fishman_begin_not_water, "fishman_patrol_begin", "it was not put on deep water") \
  X(fishman_begun, "fishman_patrol_begin", "it begins, to its first sleep") \
  X(fishman_begun_ashore, "fishman_ashore_begin", "...the one that comes ashore, swimming some way by a draw") \
  X(fishman_ended, "fishman_patrol_end", "one that left of itself: its record given back") \
  X(fishman_left_unshown, "fishman_frame", "...found when it came to show itself") \
  X(fishman_swept, "fishman_sweep_tick", "its second record at the next place in the ring") \
  X(fishman_sweep_over, "fishman_sweep_tick", "...or the five ticks are up, and the record is freed") \
                                                                                   \
  /* $81:AC1E werewolf_frame -- the werewolf's three states. */                    \
  X(werewolf_ran, "werewolf_frame", "a pass running") \
  X(werewolf_left, "werewolf_frame", "its target exactly 360 away: it leaves") \
  X(werewolf_unset_way, "werewolf_frame", "...on its first pass, with its way never set") \
  X(werewolf_unset_way_shown, "werewolf_frame", "...and its picture read by that way") \
  X(werewolf_on_them, "werewolf_frame", "on the same spot as its target: no step") \
  X(werewolf_hopped_hurt, "werewolf_frame", "hurt since it last looked: it chooses somewhere near to hop to") \
  X(werewolf_pounce_too_far, "werewolf_frame", "the draw said pounce, with its target 325 or more away") \
  X(werewolf_pounce_too_near, "werewolf_frame", "...or under 70 by the sum of the gaps") \
  X(werewolf_pounced, "werewolf_frame", "...or placed for it: it chooses where to come down") \
  X(werewolf_spot_nineteen, "werewolf_frame", "the spot is exactly 19 across from it, which is never taken") \
  X(werewolf_spot_no_ground, "werewolf_frame", "...or is not all ground to land on") \
  X(werewolf_spot_taken, "werewolf_frame", "...or has somebody on it") \
  X(werewolf_spot_off_level, "werewolf_frame", "...or is off the level") \
  X(werewolf_crouched, "werewolf_frame", "...or is good, and it crouches") \
  X(werewolf_struck, "werewolf_frame", "its target beside it: a strike begins") \
  X(werewolf_striking, "werewolf_frame", "a pass of a strike") \
  X(werewolf_blow_shown, "werewolf_frame", "a picture from the sixth on: the blow is drawn") \
  X(werewolf_strike_over, "werewolf_frame", "a strike's pictures ran out: the pass stops at giving the blow's record back") \
  X(werewolf_crouching, "werewolf_frame", "a crouch: it faces the spot, and the pass stops at its pictures") \
  X(werewolf_landing, "werewolf_frame", "down: it can be hurt again, and the pass stops at its pictures") \
  X(werewolf_landed_struck, "werewolf_landed_wake", "after them, its target beside it: a strike") \
  X(werewolf_landed_rests, "werewolf_landed_wake", "...or not, and it rests a draw of ticks") \
  X(werewolf_not_due, "ts_werewolf_enter", "a werewolf's thread with no werewolves due: it ends at once") \
  X(werewolf_entered, "ts_werewolf_enter", "...or with them due: it weighs in the level's load") \
  X(werewolf_howled, "ts_werewolf_howl_check", "the level's sample set has its howl: it howls") \
  X(werewolf_unheard, "ts_werewolf_howl_check", "...or has not, and the game leaves it out") \
  X(square_held, "ts_square_pass", "somebody is still in the band: it sleeps six ticks") \
  X(square_left, "ts_square_pass", "...or nobody is, and what follows is the ROM's") \
  X(square_done, "ts_square_pass", "...or the band is held and the thread was told to end") \
  X(flyoff_on, "ts_flyoff_pass", "a bonus object flies on") \
  X(flyoff_gone, "ts_flyoff_pass", "...or its ticks are up, and its record is given back") \
  X(bystander_stepped, "ts_bystander_step", "the two words step, and it waits another frame") \
  X(bystander_stepped_last, "ts_bystander_step", "...or the first is eight, and its words are asked for") \
  X(freeze_held, "ts_freeze_pass", "a frozen creature stays frozen ten ticks more") \
  X(freeze_over, "ts_freeze_pass", "...or its count is spent, and it is put back") \
  X(ant_freeze_held, "ts_ant_freeze_pass", "a frozen ant stays frozen ten ticks more") \
  X(ant_freeze_over, "ts_ant_freeze_pass", "...or its count is spent, and it is put back") \
  X(cut_heard, "ts_cut_heard", "the level's sample set is the first: the saw is heard") \
  X(cut_unheard, "ts_cut_heard", "...or it is not, and the game leaves it out") \
  X(cut_in_the_way, "ts_cut_placed_across", "somebody is at the place drawn: another draw") \
  X(cut_placed, "ts_cut_placed_across", "...or nobody, and the maniac is put there") \
  X(cut_chips_turned, "ts_cut_made", "cutting from side seven, the chips are drawn the other way") \
  X(cut_first_list_over, "ts_cut_made", "the first list is over, and the maniac is drawn again") \
  X(cut_second_list_over, "ts_cut_tiled", "the second list is over, and the chips are given back") \
  X(cut_swapped, "cut_swap", "the hedge's block swapped for its pair") \
  X(doll_stunned, "doll_frame", "a doll hit by id $61: one picture, and nothing reaches it") \
  X(doll_stun_over, "doll_stun_over", "...32 ticks on, its handler back and seeking again") \
  X(death_no_end_due, "ts_death_sounded", "a player dead in a state with no end due") \
  X(death_state_ended, "ts_death_sounded", "...or with one, which is called") \
  X(death_of_the_monster, "ts_death_shown", "the potion's monster shows one picture thirty ticks") \
  X(death_shown_a_list, "ts_death_shown", "...anyone else a list of pictures") \
  X(death_lives_left, "ts_death_counted", "a life gone and one left: health again, and flashing") \
  X(death_none_left, "ts_death_counted", "...or none left, which is the ROM's") \
  X(lost_someone_saved, "ts_lost_check", "no neighbours left, but somebody saved one: back to the loop") \
  X(lost_state_kept, "ts_lost_check", "...or none saved, in state 6 or 14: back too") \
  X(lost_no_end_due, "ts_lost_check", "...or in another, with no end due") \
  X(lost_state_ended, "ts_lost_check", "...or with one, which is called") \
  X(lost_panel, "ts_lost_panel", "that player's side of the panel blanked") \
  X(lost_shown, "ts_lost_shown", "their one picture, and the first long sleep") \
  X(lost_again, "ts_lost_again", "...and every one after") \
  X(spider_no_room, "ts_spider_enter", "a spider begun with no room for it: the thread ends") \
  X(spider_entered, "ts_spider_enter", "...or with room, and a record asked for") \
  X(spider_made, "ts_spider_made", "its record, a draw of its way, and the first sleep") \
  X(walker_no_room, "ts_walker_enter", "a walker begun with no room for it: the thread ends") \
  X(walker_entered, "ts_walker_enter", "...or with room, and a record asked for") \
  X(walker_made, "ts_walker_made", "its record, and its first pictures asked for") \
  X(walker_shown, "ts_walker_shown", "its handler, a draw of its way, and the first sleep") \
  X(chainsaw_entered, "ts_chainsaw_enter", "the chainsaw maniac's weight, and a record asked for") \
  X(stung_spared, "ts_stung", "a player stung with no health: they only return") \
  X(stung, "ts_stung", "...or a point of it gone, and a sound") \
  X(stung_heard, "ts_stung_heard", "their picture, and nothing told what touches them") \
  X(stung_held, "ts_stung_held", "...and 75 ticks") \
  X(ant_flash, "ts_ant_flash", "an ant hit: its attributes for two ticks") \
  X(footballer_off_pictured, "footballer_off_shown", "a footballer sent off: the state for its next pass") \
  X(ant_flashed, "ts_ant_flashed", "...and back") \
  X(chainsaw_made, "ts_chainsaw_made", "its place, its record, health and no saw, and it wanders") \
  X(chainsaw_set, "ts_chainsaw_set", "its entry in the level's list") \
  X(chainsaw_sounded, "ts_chainsaw_marked", "its sound, on a level with no samples") \
  X(chainsaw_unheard, "ts_chainsaw_marked", "...or its first pictures at once") \
  X(chainsaw_heard, "ts_chainsaw_heard", "its first pictures, after the sound") \
  X(chainsaw_shown, "ts_chainsaw_shown", "what can touch it, and its handler") \
  X(chainsaw_handled, "ts_chainsaw_handled", "the first sleep") \
  X(slimed, "ts_slimed", "a player caught in a slime's splash: covered, and a tick's sleep") \
  X(slimed_rested, "ts_slimed_rested", "...and after it, what they hold put aside") \
  X(door_buzzing_already, "ts_door_buzz", "a locked door pushed while it buzzes: the new thread only ends") \
  X(door_buzz_begun, "ts_door_buzz", "...or it is not, and the first buzz") \
  X(vampire_land_heard, "ts_vampire_land", "the vampire landed where the sample set has its sound: sound $27") \
  X(vampire_land_unheard, "ts_vampire_land", "...or the set is another, and the pictures of landing") \
  X(vampire_spawns_more, "ts_vampire_spawned", "a tracker begun and another to come: three ticks' sleep") \
  X(vampire_spawned_all, "ts_vampire_spawned", "...or the last, and the pictures after") \
  X(vampire_way_on, "ts_vampire_spawn_again", "the next tracker a way round from the last") \
  X(vampire_way_wrapped, "ts_vampire_spawn_again", "...or from the first way, the eighth") \
  X(vampire_next_hides, "ts_vampire_next", "fired: it watches, and will hide") \
  X(vampire_next_fires, "ts_vampire_next", "...or watches, to fire again") \
  X(vampire_next_darts, "ts_vampire_next", "...or holds, and will dart") \
  X(vampire_loop_slept, "ts_vampire_next", "a state ended: the loop sleeps") \
  X(vampire_loop_ended, "ts_vampire_next", "...or ends") \
  X(figure_waits, "ts_figure_waited", "the figure's tiles not all up: another frame") \
  X(figure_placed, "ts_figure_waited", "...or up: its place, and its first part asked for") \
  X(figure_part_made, "ts_figure_part", "a part made, and the next asked for") \
  X(figure_parts_made, "ts_figure_part", "...or the fourth, and off to choose") \
  X(saucer_downed_paid, "ts_saucer_shot_down", "shot down: whoever hit it last is paid") \
  X(saucer_downed_open, "ts_saucer_scored", "counted, with its hatch open: it is shut") \
  X(saucer_downed_shut, "ts_saucer_scored", "...or with it shut already") \
  X(saucer_falls_lit, "ts_saucer_falls", "falling, on a tick without bit 1: its own colours") \
  X(saucer_falls_flashing, "ts_saucer_falls", "...or with it: the flash's, and its sound") \
  X(saucer_fallen, "ts_saucer_shake_woke", "a tick that is a multiple of 32: the shaking is over") \
  X(saucer_mosaics_over, "ts_saucer_mosaic_woke", "the fifteenth mosaic: its plane cleared") \
  X(saucer_plane_clearing, "ts_saucer_plane_woke", "its plane not all cleared: another tick") \
  X(saucer_plane_cleared, "ts_saucer_plane_woke", "...or cleared: the mosaic off") \
  X(saucer_gone, "ts_saucer_gone", "its weight given back, and the thread's end") \
  X(saucer_mosaic_job, "saucer_mosaic_job", "the mosaic by the tick, as the saucer dies") \
  X(werewolf_dressed, "ts_werewolf_made", "its record made: its picture, and twenty ticks' sleep") \
  X(werewolf_leapt, "ts_werewolf_crouched", "a crouch's pictures shown: it is in the air") \
  X(werewolf_flew, "werewolf_frame", "a pass of a pounce") \
  X(werewolf_came_down, "werewolf_frame", "its height came to nothing exactly") \
  X(werewolf_landed_beside, "werewolf_frame", "...beside whoever it pounced at") \
                                                                                   \
  /* $81:C8A1 footballer_frame -- the footballers' four states. */                 \
  X(footballer_stood, "footballer_frame", "a pass standing") \
  X(footballer_set_off, "footballer_frame", "its stand is over: it runs") \
  X(footballer_ran_loose, "footballer_frame", "a pass running loose") \
  X(footballer_veered, "footballer_frame", "the draw said veer") \
  X(footballer_ran_veering, "footballer_frame", "a pass of a veer") \
  X(footballer_straightened, "footballer_frame", "a veer's passes are up, and the draw said straighten out") \
  X(footballer_veered_again, "footballer_frame", "...or veer on") \
  X(footballer_went_at_them, "footballer_frame", "a player within 32, to one side: it goes at them") \
  X(footballer_turned_back, "footballer_frame", "stopped by the ground: it turns") \
  X(footballer_left, "footballer_frame", "neither player within 320: it leaves") \
  X(footballer_shown, "footballer_show", "its picture, called by the ROM") \
  X(footballer_from_left, "footballer_enter", "one coming on from the left of the screen") \
  X(footballer_from_right, "footballer_enter", "...or from the right") \
  X(footballer_began, "footballer_begin", "its record, and its page cleared") \
  X(scores_line,      "scores_line",        "a line of the top scores to print") \
  X(scores_printed,   "scores_line",        "...and all ten printed") \
  X(scores_screen_begin, "scores_screen_begin", "the data bank kept and set") \
  X(scores_screen_dim, "scores_screen_dim", "the picture to be blanked") \
  X(scores_backdrop_ask, "scores_backdrop_ask", "which of the backdrop's colours") \
  X(scores_first_line, "scores_first_line", "the last line asked for first") \
  X(scores_title_ask, "scores_title_ask", "the screen's title, to be printed") \
  X(scores_screen_shown, "scores_screen_shown", "black, but no longer blank") \
  X(scores_screen_undim, "scores_screen_undim", "the blanking bit off") \
  X(scores_pads_forget, "scores_pads_forget", "what the pads held forgotten") \
  X(scores_wait_begin, "scores_wait_begin", "six seconds to wait") \
  X(scores_screen_dark, "scores_screen_dark", "faded down, and blanked") \
  X(scores_screen_end, "scores_screen_end", "the caller's data bank") \
  X(footballer_first_off, "footballer_frame", "its first pass sent off: no handler, a turn, and off") \
  X(footballer_handled, "footballer_frame", "the pass its handler left: no handler, and to its pictures") \
  X(footballer_shown_after, "footballer_off_shown", "...and the pass's end") \
  X(footballer_sent_off, "footballer_frame", "a pass sent off") \
  X(footballer_off_turned, "footballer_frame", "...stopped by the ground: it turns") \
  X(footballer_ran_off, "footballer_frame", "...and its picture is off the screen: it ends") \
  X(footballer_started, "footballer_start", "a footballer's thread begun, as far as its first sleep") \
  X(footballer_start_blocked, "footballer_start", "...or not: the ground where it comes on is solid") \
  X(footballer_start_outside, "footballer_start", "...or off the level") \
                                                                                   \
  /* $80:C872, $80:C8B8, $80:A084, $80:A09E, $82:D88C -- DMA and its jobs. */       \
  X(dma_to_cgram, "dma_to_cgram", "colours sent") \
  X(dma_to_vram, "dma_to_vram", "bytes sent to VRAM") \
  X(dma_to_cgram_at, "dma_to_cgram_at", "bytes of colours sent, from a colour the caller names") \
  X(hud_tiles_job, "hud_tiles_job", "the third layer's tiles sent to VRAM") \
  X(hud_layer_set, "hud_layer_set", "where the third layer's map and tiles are") \
  X(window_hdma_setup, "window_hdma_setup", "three channels set up to move the windows' edges") \
  X(camera_job_begin, "camera_job_begin", "the first layer's map placed, and its scroll job loaded") \
  X(camera_reset, "camera_reset", "the camera at the map's corner") \
  X(camera_jobs_queue, "camera_jobs_queue", "the camera's two vblank jobs queued") \
  X(walk_squares_clear, "walk_squares_clear", "the walk's five squares forgotten") \
  X(players_begin_playing, "players_begin", "a player in the game: a thread begun for them") \
  X(players_begin_absent, "players_begin", "...or not in it") \
  X(players_seed_playing, "players_seed", "a player in the game: what they start it with") \
  X(players_seed_absent, "players_seed", "...or not in it") \
  X(level_record_next, "level_record_find", "the record of the level the game is on") \
  X(level_record_again, "level_record_find", "...or of the one $1F50 names, and the level counted down") \
  X(spawn_low_took,   "thread_spawn_low",   "one of the first fifteen slots free, and a thread begun in it") \
  X(spawn_low_full,   "thread_spawn_low",   "all fifteen live, so no thread") \
  /* $80:86A2 a level loaded from its record -- see port/level_load.h. */      \
  X(scene_cache_ask, "scene_cache_ask", "where the sprites' frames are, for the cache") \
  X(scene_job_ask, "scene_job_ask", "the second layer's scroll job, to be queued") \
  X(level_map_ask, "level_map_ask", "the map's blocks, its first row and its size") \
  X(level_attrs_ask, "level_attrs_ask", "where the tiles' attributes are") \
  X(level_tiles_ask, "level_tiles_ask", "where the tiles' pictures are, and all of them to be sent") \
  X(level_camera_ask, "level_camera_ask", "halfway between the players' starts, less half a screen") \
  X(level_screen_ask, "level_screen_ask", "the first layer's map at $7800") \
  X(level_palette_ask, "level_palette_ask", "where the colours are") \
  X(level_sprite_palette_ask, "level_sprite_palette_ask", "where the sprites' colours are") \
  X(level_thread_ask, "level_thread_ask", "the level's own thread, to be begun") \
  X(level_thread_none, "level_thread_ask", "...or the record has none") \
  X(level_spawner_ask, "level_spawner_ask", "the spawner's thread and its list") \
  X(level_victims_thread_ask, "level_victims_thread_ask", "the victims' thread and their list") \
  X(level_victims_ask, "level_victims_ask", "the victims' list, to be parsed") \
  X(level_objects_ask, "level_objects_ask", "the second spawner's thread and its list") \
  X(level_extras_begin, "level_extras_begin", "the record's other threads: their table kept on the stack") \
  X(level_extra_next, "level_extra_next", "the next of them, to be begun") \
  X(level_extra_none, "level_extra_next", "...or the table's end") \
  X(tiles_upload_begin, "tiles_upload_begin", "a run of tiles' pictures worked out for the upload job") \
  X(tiles_upload_end, "tiles_upload_end", "the direct page taken back after the upload") \
  X(camera_place_on, "camera_place", "the camera put at a place on the map") \
  X(camera_place_kept, "camera_place", "...or at the nearest the map allows") \
  X(palette_job_ask, "palette_job_ask", "the job that sends the colours, to be queued") \
  X(screen_tiles_queue, "screen_tiles_queue", "the screen's rows and column written past the VRAM queue's end") \
  X(screen_tiles_queued, "screen_tiles_queued", "...and counted in") \
  X(screen_tiles_end, "screen_tiles_end", "the caller's direct page and data bank taken back") \
  X(colour_window_reset, "colour_window_reset", "both windows given to the colour arithmetic, edges at zero") \
  X(intro_begin, "intro_begin", "the logo screens' routine begun with the screen off") \
  X(intro_map_send_ask, "intro_map_send_ask", "the tilemap it made, to be sent") \
  X(intro_map_2_unpack_ask, "intro_map_2_unpack_ask", "the second layer's map, to be unpacked") \
  X(intro_map_2_send_ask, "intro_map_2_send_ask", "...and sent") \
  X(intro_tiles_unpack_ask, "intro_tiles_unpack_ask", "the tiles' pictures, to be unpacked") \
  X(intro_tiles_send_ask, "intro_tiles_send_ask", "...and sent") \
  X(intro_job_ask, "intro_job_ask", "the screen's vblank job, to be queued") \
  X(intro_job_kept, "intro_job_kept", "the slot the job was given, kept") \
  X(intro_slide_begin, "intro_slide_begin", "full brightness, and the slide's first tile") \
  X(intro_sweep_colours_ask, "intro_sweep_colours_ask", "the sweep's colours, to be copied") \
  X(intro_sweep_begin, "intro_sweep_begin", "ten times round the sweep") \
  X(intro_sweep_2_begin, "intro_sweep_2_begin", "...and the second") \
  X(intro_job_remove_ask, "intro_job_remove_ask", "the job's slot, to be given back") \
  X(intro_job_forgotten, "intro_job_forgotten", "...and forgotten") \
  X(intro_blank, "intro_blank", "the screen off again") \
  X(intro_end, "intro_end", "the caller's direct page and data bank taken back") \
  X(intro_layers_setup, "intro_layers_setup", "the logo screens' mode, maps and tiles set") \
  X(intro_layers_on, "intro_layers_on", "their layers placed and turned on") \
  X(queue_a_remove, "vbl_queue_a_remove", "a job taken out of vblank queue A") \
  X(level_card_begin, "level_card_begin", "the screen before a level begun with the screen off") \
  X(level_card_colours_ask, "level_card_colours_ask", "its colours, to be sent") \
  X(level_card_tiles_unpack_ask, "level_card_tiles_unpack_ask", "the letters' pictures, to be unpacked") \
  X(level_card_tiles_send_ask, "level_card_tiles_send_ask", "...and sent") \
  X(level_card_map_clear_ask, "level_card_map_clear_ask", "back out, to clear the letters' map") \
  X(level_card_first_drop_begin, "level_card_first_drop_begin", "sixteen frames for the first string to come down in") \
  X(level_card_song_ask, "level_card_song_ask", "the level's record kept, and its song asked for") \
  X(level_card_second_words_ask, "level_card_second_words_ask", "the second string, to be drawn") \
  X(level_card_second_drop_begin, "level_card_second_drop_begin", "...and sixteen frames for it") \
  X(level_card_blocks_unpack_ask, "level_card_blocks_unpack_ask", "the level's blocks, to be unpacked") \
  X(level_card_blocks_unpacked, "level_card_blocks_unpacked", "...and the argument pulled") \
  X(level_card_blank, "level_card_blank", "the screen off again") \
  X(level_card_bounce_begin, "level_card_bounce_begin", "a string down, and sixteen frames of bounce") \
  X(level_card_layer, "level_card_layer", "the letters' layer set up and turned on") \
  X(level_card_layers_back, "level_card_layers_back", "the level's layers put back") \
  X(text_big_sent, "text_big_sent", "the big letters' map queued, and back to the caller") \
  X(text_big_queue_full, "text_big_sent", "...or the queue full, and asked again") \
  X(text_map_send_ask, "text_map_send_ask", "the job that sends a line's map, to be queued") \
  X(text_map_sent, "text_map_sent", "queued, and back to the caller") \
  X(text_map_queue_full, "text_map_sent", "...or the queue full, and asked again") \
  X(text_lines_sent, "text_lines_sent", "several lines' map queued, and back to the caller") \
  X(text_lines_queue_full, "text_lines_sent", "...or the queue full, and asked again") \
  X(palfade_begin, "palfade_begin", "a colour fade's thread begun") \
  X(frontend_first_pass, "frontend_first_pass", "the front end's first pass, and the screen before the title") \
  X(frontend_later_pass, "frontend_first_pass", "...or a later one, straight to the title")   X(frontend_opening_skipped, "frontend_first_pass", "...or the first with the logos skipped, and the same") \
  X(frontend_region_check, "frontend_region_check", "the console is the one the game was made for") \
  X(frontend_region_read, "frontend_region_read", "...asked of the port's own, which is") \
  X(frontend_scroll_job_ask, "frontend_scroll_job_ask", "the job that sends the layers' scroll, asked for") \
  X(frontend_scroll_job_asked, "frontend_scroll_job_asked", "...and where it went in the queue kept") \
  X(frontend_fade_in_ask, "frontend_fade_in_ask", "a screen's brightness to be counted up") \
  X(frontend_fade_out_ask, "frontend_fade_out_ask", "...and down") \
  X(frontend_show_sleep, "frontend_show_sleep", "128 frames of the screen before the title") \
  X(frontend_title_begin, "frontend_title_begin", "the title's backdrop set down and its wave begun") \
  X(frontend_title_song_ask, "frontend_title_song_ask", "the title's song asked for") \
  X(title_first_pass, "title_first_pass", "the title the first time, and the wave to come down") \
  X(title_later_pass, "title_first_pass", "...or come back to, with no wave") \
  X(frontend_vram_clear_ask, "frontend_vram_clear_ask", "VRAM to be cleared a kilobyte a frame") \
  X(opening_hold_begin, "opening_hold_begin", "148 frames more of the screen before the title") \
  X(opening_hold_on, "opening_hold", "a frame of them, and more to come") \
  X(opening_hold_done, "opening_hold", "...or the last") \
  X(opening_hold_ended, "opening_hold", "...or Start, and the screen ended") \
  X(opening_begin, "opening_begin", "the screen before the title's layers turned on") \
  X(screen_show_begin, "screen_show_begin", "the third layer alone, and its map's send set out") \
  X(screen_show_end, "screen_show_end", "every layer off") \
  X(title_hdma_setup, "title_hdma_setup", "the wave's channel pointed at its table") \
  X(title_layers, "title_layers", "the title's mode and layers") \
  X(title_hdma_on, "title_hdma_on", "the wave's channel on") \
  X(title_hdma_off, "title_hdma_off", "...and off") \
  X(title_menu_layers, "title_menu_layers", "the sprites on with the title's layers") \
  X(portraits_layers, "portraits_layers", "the players' screen's layers and their arithmetic") \
  X(cursor_screen_layers, "cursor_screen_layers", "a screen with a cursor's layers, blanked") \
  X(backdrop_layers, "backdrop_layers", "where the backdrop's map and tiles are") \
  X(words_layer_setup, "words_layer_setup", "the first layer set up for words") \
  X(scores_layers, "scores_layers", "the top scores' layers on") \
  X(frontend_scroll_job_stop, "frontend_scroll_job_stop", "the scroll's job, to be taken out") \
  X(frontend_title_left_on, "frontend_title_left", "the menu over, and the players' screen next") \
  X(frontend_title_left_again, "frontend_title_left", "...or the title again") \
  X(frontend_players_left_game, "frontend_players_left", "somebody joined: a game") \
  X(frontend_players_left_demo, "frontend_players_left", "...or nobody: the demonstration") \
  X(apu_song_begin, "apu_song_begin", "a song and its sounds asked for") \
  X(apu_song_sounds, "apu_song_sounds", "the song's set sent, and the sounds' to send") \
  X(apu_song_play, "apu_song_play", "both sent, and the command that plays") \
  X(apu_song_end, "apu_song_end", "the caller's page put back") \
  X(apu_sfx_bank_begin, "apu_sfx_bank_begin", "a set asked for by itself") \
  X(apu_sfx_bank_play, "apu_sfx_bank_play", "...sent, and its command") \
  X(apu_sfx_bank_end, "apu_sfx_bank_end", "...and the caller's page put back") \
  X(apu_command_13, "apu_command_13", "command $13, the volume, on page zero") \
  X(apu_command_13_end, "apu_command_13_end", "command $13 sent, and the page put back") \
  X(apu_set_announce, "apu_set_announce", "a set's number, to be sent before it") \
  X(apu_set_announced, "apu_set_announced", "...and the number pulled for the upload") \
  X(send_args, "send_args", "what a screen's next send is called with") \
  X(palette_job, "palette_job", "all 256 colours sent") \
  X(background_job, "background_job", "the background's second copy sent") \
  X(tile_anim_job_sent, "tile_anim_job", "an animated tile's frame sent") \
                                                                                   \
  /* $80:A0C1, $80:A236, $80:A27D, $80:A106, $80:A180 -- the colour animations. */  \
  X(palcycle_turn_begin, "palcycle_six_begin", "a turn's thread begun: the bank and page, and a byte pulled") \
  X(palcycle_figure_begin, "palcycle_figure_begin", "the figure's thread begun at its first row") \
  X(palcycle_turn_stepped, "palcycle_turn_*", "the run turned a place") \
  X(palcycle_turn_wrapped, "palcycle_turn_*", "...and the counter started over") \
  X(palcycle_pulse_between, "palcycle_pulse", "the green between its ends") \
  X(palcycle_pulse_top, "palcycle_pulse", "at the top, so the step turns down") \
  X(palcycle_pulse_floor, "palcycle_pulse", "back at the bottom, so it turns up") \
  X(palcycle_figure_stepped, "palcycle_figure", "the next arrangement") \
  X(palcycle_figure_restarted, "palcycle_figure", "the tenth, and back to the first") \
                                                                                   \
  /* $80:9CB2 -- the demo's playback. */                                           \
  X(demo_job_held, "demo_job", "the recording's pad held another frame") \
  X(demo_job_read_pair, "demo_job", "...or its frames ran out, and the next pair read") \
  X(demo_job_ended, "demo_job", "a real pad pressed, and the demo over") \
                                                                                   \
  /* $83:8255, $80:953B -- two jobs of the screens outside a level. */             \
  X(intro_screen_job, "intro_screen_job", "the logo screens' colours, scrolls and tile sent") \
  X(backdrop_drift_waited, "backdrop_drift_job", "not a fourth frame") \
  X(backdrop_drift_stepped, "backdrop_drift_job", "the backdrop moved a step along its path") \
  X(backdrop_drift_wrapped, "backdrop_drift_job", "...the last, and back to the first") \
                                                                                   \
  /* $82:B1F9, $80:9A1B -- two more, and $80:8A00's, the game over. */             \
  X(backdrop_slide_waited, "backdrop_slide_job", "not a fourth frame") \
  X(backdrop_slide_moved, "backdrop_slide_job", "the third layer moved a pixel and was sent") \
  X(portrait_scroll_waited, "portrait_scroll_job", "the first layer alone") \
  X(portrait_scroll_fifth, "portrait_scroll_job", "a fifth frame: the third layer too") \
  X(game_over_scroll_job, "game_over_scroll_job", "the third layer's height sent") \
  X(game_over_layer_job, "game_over_layer_job", "the third layer's map placed, and its tiles' send asked for") \
  X(game_over_scroll_set, "go_scroll_set", "the shadow 32 lines down, and the text map's job asked for") \
  X(game_over_ask, "go_text_map_ask", "one of the game over's jobs asked for") \
  X(game_over_sprite, "go_sprite_0", "one of its sprites called for") \
  X(game_over_last_sprite, "go_last_sprite", "...and the fourth, fallen into") \
  X(game_over_rest, "go_rest", "a sleep asked for") \
  X(game_over_fade, "go_wait", "the brightness a step down") \
  X(game_over_blank, "go_wait", "...and at nothing, the screen blanked") \
  X(game_over_job_sent, "go_text_map_sent", "a job's send done: the word pulled, and carry clear") \
  X(top_scores_check, "top_scores_check", "neither score as good as the tenth") \
  X(top_scores_goes_in, "top_scores_check", "...or one is: its name asked for") \
  X(top_scores_filed, "top_scores_filed", "a name and score filed") \
  X(top_scores_rows_move, "top_scores_filed", "...below the tenth's row, so rows move down") \
  X(demo_all_played, "demo_begin", "all four demos played: all four again") \
  X(demo_drawn_again, "demo_begin", "a demo drawn that has been played: again") \
  X(demo_drawn, "demo_begin", "one not played yet, and its level and recording") \
  X(demo_unpack, "demo_unpack", "its level's map, to be unpacked") \
  X(demo_unpacked, "demo_unpacked", "...and the word given it pulled") \
  X(demo_rest, "demo_rest", "sixteen ticks") \
  X(demo_scroll, "demo_scroll", "the scroll's job, to be taken off") \
  X(demo_song, "demo_song", "the level's song") \
  X(demo_lives, "demo_lives", "no lives") \
  X(demo_clear, "demo_clear", "the frame count and the random state from nothing") \
  X(demo_job_ask, "demo_job_ask", "the job that plays the recording") \
  X(demo_played_ended, "demo_played", "a pad ended it: the screen faded out") \
  X(demo_played_out, "demo_played", "it played out") \
  X(demo_ended_by_pad, "demo_ended", "ended by a pad: no top scores") \
  X(demo_ended_scores, "demo_ended", "played out: the top scores") \
  X(demo_over, "demo_over", "the first level and side again") \
  X(demo_back_title, "demo_return", "back to the title") \
  X(demo_back_start, "demo_return", "back to the front end's start") \
  X(game_over_colours_job, "game_over_colours_job", "three colours sent") \
  X(game_over_fell_one, "game_over_fall", "four sprites a pixel down") \
  X(game_over_fell_two, "game_over_fall", "an odd frame: two pixels") \
                                                                                   \
  /* $81:810F -- a frame of the level's spawn list. */                             \
  X(spawnlist_held, "spawnlist_frame", "no room on the board") \
  X(spawnlist_rested, "spawnlist_frame", "the place was resting, and counted down") \
  X(spawnlist_nearer, "spawnlist_frame", "a ready place, the nearest so far") \
  X(spawnlist_farther, "spawnlist_frame", "...or no nearer than the nearest") \
  X(spawnlist_none_near, "spawnlist_frame", "the end of the list, with nothing within 256") \
  X(spawnlist_started, "spawnlist_frame", "...or the nearest set resting, to be started") \
  X(spawnlist_began, "spawnlist_begin", "the thread's start: every place ready, the list's bank installed") \
  X(react_flash_on, "enemy_flash_begin", "a survivor's thread woken to flash") \
  X(react_flash_off, "enemy_flash_end", "...and the flash over, two ticks on") \
  X(clone_began, "clone_begin", "a clone's start, as far as its sound") \
  X(clone_grew_first, "clone_grow_first", "the first picture of the growing") \
  X(clone_began_drawn, "clone_begin", "...with both players in the game, so whose double is a draw") \
  X(clone_began_unplayed, "clone_begin", "...or with neither, after a game over, so the thread ends at once") \
  X(clone_grew, "clone_grow", "the next picture of the growing") \
  X(clone_grown, "clone_grow", "...or the last shown, and it can be hit") \
                                                                                   \
  /* $80:CDFE -- a frame of a player. */                                           \
  X(player_frame_normal, "player_frame", "the ordinary state, which reads the pad") \
  X(player_frame_stuck, "player_frame", "...or stuck in slime") \
  X(player_frame_turning, "player_frame", "...or one of the two the pad only turns the player in") \
  X(player_monster_state_alone, "player_monster_state", "the monster's state, in a frame that is the ROM's") \
  X(player_turning_state_alone, "player_turning_state", "the turning state, in a frame that is the ROM's") \
  X(player_flashing_state_alone, "player_flashing_state", "the flashing, in a frame that is the ROM's") \
  X(player_frame_monster, "player_frame", "...or the potion's monster") \
  X(player_frame_flashing_normal, "player_frame", "...or flashing, over the ordinary state") \
  X(player_frame_flashing_turning, "player_frame", "......or over the turning one") \
  X(player_frame_nobody_left, "player_frame", "nobody left to rescue and somebody rescued: the level goes on") \
  X(player_frame_hurt_timer_running, "player_frame", "the hurt timer counted down") \
  X(player_frame_hurt_timer_out, "player_frame", "...or had run out, and stays at minus one") \
  X(player_frame_hit_back, "player_frame", "...or a hit took nothing, and the frame goes on") \
  X(player_frame_hit_shows, "player_frame", "...or took health and shows: the frame stops there") \
  X(player_frame_still, "player_frame", "no movement handler: the player stands still") \
  X(player_frame_walked, "player_frame", "...or the walk is it") \
                                                                                   \
  /* $80:BE0C, $80:BE41 — a record's two ends. */                                   \
  X(slot_alloc_scan,  "actor_slot_alloc",    "this slot is taken, so try the one below it") \
  X(slot_alloc_took,  "actor_slot_alloc",    "...or it is free, and gets $0001 and the head of the list") \
  X(slot_alloc_full,  "actor_slot_alloc",    "all 32 are taken: A comes back holding a flags word, not a zero") \
  X(slot_free_not_mine,"actor_slot_free",    "ACTOR_THREAD is not the running thread, so the free does nothing and says nothing") \
  X(slot_free_already,"actor_slot_free",     "...or the record is not allocated, which declines the same way") \
  X(slot_free_took,   "actor_slot_free",     "...or it is ours and live: clear the flags word and install page zero") \
  X(slot_free_head,   "actor_slot_free",     "it was the head, so the list head becomes its link") \
  X(slot_free_walk,   "actor_slot_free",     "...or it is further down, and this link is not it") \
  X(slot_free_unlink, "actor_slot_free",     "...this one is: the predecessor's link jumps over it") \
  X(slot_free_unlisted,"actor_slot_free",    "walked off the end without finding it -- cleared, and still on the list") \
                                                                                   \
  /* $80:C07F and $80:C0A3 / $80:C139 — which panel, and whether to upload. */      \
  X(hud_phase_p1,     "hud_refresh",         "the toggle came up zero, so this call looks at player 1") \
  X(hud_phase_p2,     "hud_refresh",         "...or nonzero, and it looks at player 2") \
  X(hud_upload_idle,  "hud_refresh",         "not one of the six tests fired: no job queued, nothing to upload") \
  X(hud_upload_queued,"hud_refresh",         "...or something changed, so $1E7A is cleared and the tilemap goes on queue A") \
  X(hud_upload_accepted,"hud_refresh",       "queue A had room, so X comes back as the slot the search stopped on") \
  X(hud_upload_refused,"hud_refresh",        "...or all 16 were busy, and the upload is silently dropped for this frame") \
  X(hud_panel_off,    "hud_panel",           "$1E88/$1E8A is zero -- this player is not in the game, and the panel is skipped") \
  X(hud_panel_on,     "hud_panel",           "...or they are, and all six tests run") \
                                                                                   \
  /* The six change tests, in the order the panel makes them. */                    \
  X(hud_health_changed,"hud_panel",          "health differs from its shadow, so the bar is redrawn") \
  X(hud_health_same,  "hud_panel",           "...or it does not, and nothing is") \
  X(hud_item_changed, "hud_panel",           "a different item is selected, so its icon is redrawn") \
  X(hud_item_same,    "hud_panel",           "...or the same one still is") \
  X(hud_score_changed,"hud_panel",           "the 32-bit score moved, so eight digits are redrawn") \
  X(hud_score_same,   "hud_panel",           "...or both halves match their shadows") \
  X(hud_score_high_only,"hud_panel",         "the low half matched and the high half did not -- a carry past $9999 since the last look") \
  X(hud_item_count_changed,"hud_panel",      "the selected item's count moved") \
  X(hud_item_count_same,"hud_panel",         "...or it did not") \
  X(hud_weapon_changed,"hud_panel",          "a different weapon is selected, so its icon is redrawn") \
  X(hud_weapon_same,  "hud_panel",           "...or the same one still is") \
  X(hud_weapon_count_changed,"hud_panel",    "the selected weapon's count moved") \
  X(hud_weapon_count_same,"hud_panel",       "...or it did not") \
                                                                                   \
  /* $80:C766 / $80:C77D and $80:C702 / $80:C71B — the adapters that can refuse. */ \
  X(hud_weapon_shown, "hud_icon_adapter",    "a weapon is selected, so its 2x2 icon is drawn") \
  X(hud_weapon_none,  "hud_icon_adapter",    "...or none is, and the icon and the count beside it are both cleared") \
  X(hud_item_shown,   "hud_icon_adapter",    "an item is selected, so its 2x2 icon is drawn") \
  X(hud_item_none,    "hud_icon_adapter",    "...or none is, and both blocks are cleared") \
  X(hud_count_shown,  "hud_count_adapter",   "the selection indexes a real inventory slot, so three digits are drawn") \
  X(hud_count_none,   "hud_count_adapter",   "nothing is selected, so the three columns are blanked instead") \
  X(hud_count_over,   "hud_count_adapter",   "...or the slot is past the end of the inventory, which blanks them the same way") \
                                                                                   \
  /* $80:C4EC and the coda both number renderers share. */                          \
  X(near_wait_found,  "near_wait",           "a player within 250: the wait is over") \
  X(near_wait_on,     "near_wait",           "...or neither is: four more ticks") \
  X(frankenstein_wait_found,  "frankenstein_wait",           "a player within 80: the wait is over") \
  X(frankenstein_wait_same_picture,"frankenstein_wait",      "nobody, and the picture has ticks left") \
  X(frankenstein_wait_next_picture,"frankenstein_wait",      "...or has none, and the next goes up") \
  X(frankenstein_wait_gone,   "frankenstein_wait",           "its record was taken away while it waited") \
  X(frankenstein_wait_on,     "frankenstein_wait",           "...or was not: two more ticks") \
  X(hits_wait_same_picture,"hits_wait",      "the picture has ticks left") \
  X(hits_wait_next_picture,"hits_wait",      "...or has none, and the next goes up") \
  X(hits_wait_first_picture,"hits_wait",     "...which after the fourth is the first") \
  X(hits_wait_quiet,  "hits_wait",           "nothing hit it: two more ticks") \
  X(hits_wait_hit,    "hits_wait",           "...or something did, and it can take more") \
  X(hits_wait_broken, "hits_wait",           "...or it cannot: the wait is over") \
  X(hits_wait_gone,   "hits_wait",           "its record was taken away while it waited") \
  X(hud_digit_printed,"hud_digit",           "a digit worth showing: tile $3C07 plus it, and the rotate remembers") \
  X(hud_digit_blank,  "hud_digit",           "...or a leading zero, which writes an empty tile and leaves carry alone") \
  X(hud_digits_printed,"hud_digits_end",     "at least one digit printed, so the number stands as drawn") \
  X(hud_digits_all_zero,"hud_digits_end",    "...or none did, and the last column is forced to a literal 0")

// `$80:AD2B blockmap_expand` has none either, and for the same reason:
// `src/port/levelmap.c` is written, one call is about six frames long, and the
// harness abandons every one of them. Its helper `$80:ACF6` is registered and
// has no sites of its own because it has no branches at all -- seven
// instructions, straight through.
//
// The two "nothing selected" paths inside `$80:C5C2` and `$80:C666` have no
// sites, and that one is not about frames. Both are live 65816 code with a
// `BMI` in front of them, and both are unreachable: each is reached only from
// adapters that have already branched on the same word. `src/port/hud.c` does
// not implement either, so there is nothing to mark — and a mark would have sat
// in the untaken list forever describing a thing no input can do, which is the
// same trap `src/port/apu.c` fell into once and was pulled back out of.
//
// `$80:CD20 lzss_decompress` has no sites here on purpose. `src/port/lzss.c` is
// written and is not registered — the harness cannot check a routine that
// outlives a frame, and `src/cosim/routines.c` says why at length. A site for a
// routine nothing calls is untaken forever, and three of those would quietly
// inflate the one number this file exists to keep honest.

typedef enum {
#define PORT_COVER_ENUM_(id, routine, what) PORT_COVER_##id,
  PORT_COVER_SITES(PORT_COVER_ENUM_)
#undef PORT_COVER_ENUM_
  PORT_COVER_COUNT
} PortCoverId;

#ifdef PORT_COVERAGE

// One counter per site, in enum order. Exposed directly because the whole point
// is that a harness can read it, snapshot it and put it back.
extern unsigned long port_cover_hits[PORT_COVER_COUNT];

#define PORT_COVER(id) ((void)(port_cover_hits[PORT_COVER_##id]++))

// A two-way decision whose branches are not otherwise separate statements. Both
// sides get a site, because "this never went the other way" is the finding.
#define PORT_COVER_IF(cond, yes, no) \
  ((void)((cond) ? port_cover_hits[PORT_COVER_##yes]++ \
                 : port_cover_hits[PORT_COVER_##no]++))

// The table's three columns, for whoever prints the report.
const char* port_cover_name(int id);     // "emit_flip_y"
const char* port_cover_routine(int id);  // "sprite_emit"
const char* port_cover_what(int id);     // "a piece mirrored vertically"

void port_cover_reset(void);

// Snapshot and restore, so a caller can run the port speculatively without the
// dry run showing up as coverage. `buf` holds `PORT_COVER_COUNT` counters.
void port_cover_save(unsigned long* buf);
void port_cover_restore(const unsigned long* buf);

#else

#define PORT_COVER(id) ((void)0)
#define PORT_COVER_IF(cond, yes, no) ((void)0)

#endif  // PORT_COVERAGE

#endif
