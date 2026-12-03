// See `state.h`.

#include "video/state.h"

void video_state_handle(VideoRegisters* r, uint8_t* obj_pixel, uint8_t* obj_priority,
                        StateHandler* sh) {
  sh_handleBools(sh,
    &r->vram_step_on_high, &r->cgram_second, &r->oam_high, &r->oam_high_written, &r->oam_second,
    &r->obj_from_address, &r->time_over, &r->range_over, &r->obj_interlace, &r->m7_large_field,
    &r->m7_fill, &r->m7_flip_x, &r->m7_flip_y, &r->m7_ext_bg, &r->add_sub, &r->subtract, &r->half,
    &r->math[0], &r->math[1], &r->math[2], &r->math[3], &r->math[4], &r->math[5],
    &r->blank, &r->bg3_front, &r->even_frame, &r->pseudo_hires, &r->overscan,
    &r->frame_overscan, &r->interlace, &r->frame_interlace, &r->direct_colour, &r->h_second,
    &r->v_second, &r->latched, NULL);
  sh_handleBytes(sh,
    &r->vram_remap, &r->cgram_at, &r->cgram_first_byte, &r->oam_at, &r->oam_at_written,
    &r->oam_first_byte, &r->obj_sizes, &r->scroll_latch, &r->hscroll_latch, &r->mosaic_size,
    &r->mosaic_from, &r->m7_latch, &r->window1_left, &r->window1_right, &r->window2_left,
    &r->window2_right, &r->clip, &r->prevent, &r->fixed_r, &r->fixed_g, &r->fixed_b,
    &r->brightness, &r->mode, &r->bus1, &r->bus2, NULL);
  sh_handleWords(sh,
    &r->vram_at, &r->vram_step, &r->vram_ahead, &r->obj_tiles_at[0], &r->obj_tiles_at[1],
    &r->h_count, &r->v_count, NULL);
  sh_handleWordsS(sh,
    &r->m7[0], &r->m7[1], &r->m7[2], &r->m7[3], &r->m7[4], &r->m7[5], &r->m7[6], &r->m7[7], NULL);
  for (int i = 0; i < 4; i++) {
    VideoBg* bg = &r->bg[i];
    sh_handleBools(sh, &bg->map_wide, &bg->map_high, &bg->big_tiles, &bg->mosaic, NULL);
    sh_handleWords(sh, &bg->hscroll, &bg->vscroll, &bg->map_at, &bg->tiles_at, NULL);
  }
  for (int i = 0; i < 5; i++)
    sh_handleBools(sh, &r->main[i], &r->sub[i], &r->main_windowed[i], &r->sub_windowed[i], NULL);
  for (int i = 0; i < VIDEO_LAYERS; i++) {
    VideoWindow* w = &r->window[i];
    sh_handleBools(sh, &w->one, &w->one_inverted, &w->two, &w->two_inverted, NULL);
    sh_handleBytes(sh, &w->logic, NULL);
  }
  sh_handleWordArray(sh, r->vram, 0x8000);
  sh_handleWordArray(sh, r->cgram, 0x100);
  sh_handleWordArray(sh, r->oam, 0x100);
  sh_handleByteArray(sh, r->high_oam, 0x20);
  sh_handleByteArray(sh, obj_pixel, 256);
  sh_handleByteArray(sh, obj_priority, 256);
}
