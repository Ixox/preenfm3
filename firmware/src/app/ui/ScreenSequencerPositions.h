/*
 * Copyright 2019 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef SCREEN_SEQUENCER_POSITIONS
#define SCREEN_SEQUENCER_POSITIONS

// Screen geometry constants for the sequencer screen.

// --- Screen ---
#define SEQ_SCREEN_X 0   // screen origin x
#define SEQ_SCREEN_Y 0   // screen origin y
#define SEQ_SCREEN_W 240 // screen width

// --- Frame / header ---
#define SEQ_HEADER_H       21  // header bar height
#define SEQ_HEADER_X       0   // header bar origin x
#define SEQ_HEADER_Y       0   // header bar origin y
#define SEQ_HEADER_TITLE_X 2   // "SEQ " text x
#define SEQ_HEADER_TITLE_Y 2   // "SEQ " text y
#define SEQ_MEMORY_X       210 // memory % text x
#define SEQ_MEMORY_Y       6   // memory % text y
#define SEQ_CLOCK_RIGHT    236 // clock text right edge
#define SEQ_CLOCK_Y        25  // clock + bar:beat text y
#define SEQ_FRAME_LEFT     2   // body frame left border x
#define SEQ_FRAME_RIGHT    238 // body frame right border x
#define SEQ_FRAME_TOP      52  // body top
#define SEQ_FRAME_BOTTOM   262 // body bottom
#define SEQ_FRAME_THICK    1   // border thickness
#define SEQ_BODY_X         2   // body clear rect origin x
#define SEQ_BODY_Y         74  // body clear rect origin y
#define SEQ_BODY_W         236 // body clear rect width
#define SEQ_BODY_H         188 // body clear rect height

// --- Beat / transport bar ---
#define SEQ_BEATBAR_X      0   // bar origin x
#define SEQ_BEATBAR_Y      42  // bar top y
#define SEQ_BEATBAR_W      240 // bar width
#define SEQ_BEATBAR_H      5   // bar height
#define SEQ_BEATBAR_TICK_W 2   // bar-start tick width
#define SEQ_BEATBAR_BAR_W  60  // px per bar (4 bars)
#define SEQ_BEATBAR_BEAT_W 15  // px per beat cell
#define SEQ_BEAT_TEXT_X    4   // "4:1" text x
#define SEQ_BEAT_TEXT_Y    25  // "4:1" text y

// --- Track page ---
#define SEQ_TRACK_TOP          100 // first row y (below the patt header)
#define SEQ_TRACK_PATT_X       8   // "patt" label x (left aligned)
#define SEQ_TRACK_PATT_Y       60  // "patt" label x (left aligned)
#define SEQ_TRACK_HEADER_Y     82  // column header y ("Seq"/"Live"/"Mix")
#define SEQ_TRACK_ROW_PITCH    26  // row spacing
#define SEQ_TRACK_ROW_H        25  // row clear height
#define SEQ_TRACK_ROW_CLEAR_DY -3  // row clear y offset
#define SEQ_TRACK_NUM_X        4   // row number x
#define SEQ_TRACK_NAME_X       22  // timbre name x
#define SEQ_TRACK_NAME_DY      2   // text y offset in row
#define SEQ_TRACK_SEQNUM_X     96  // track sequence number x
#define SEQ_TRACK_FLAGS_X      144 // record glyph + live len x
#define SEQ_TRACK_FLAG_STEP    8   // flag spacing (Font_Small.stepX)
#define SEQ_TRACK_LLEN_X       192 // M/S flags x (former L<n> slot)
#define SEQ_TRACK_METER_X      220 // meter rect x
#define SEQ_TRACK_METER_Y_OFF  -3  // meter y offset
#define SEQ_TRACK_METER_W      12  // meter width
#define SEQ_TRACK_METER_H      22  // meter height

// --- Steps page ---
#define SEQ_STEPS_INST_X     2                                // instrument number x
#define SEQ_STEPS_NAME_X     18                               // timbre name x
#define SEQ_STEPS_HEADER_Y   80                               // header text y
#define SEQ_STEPS_SEQLABEL_X 166                              // "seq" label x
#define SEQ_STEPS_SEQLABEL_Y 84                               // "seq" label y
#define SEQ_STEPS_SEQNUM_X   196                              // seq number x
#define SEQ_STEPS_SEQNUM_Y   80                               // seq number y
#define SEQ_GRID_X           28                               // grid left
#define SEQ_GRID_W           194                              // grid width
#define SEQ_GRID_TOP         107                              // grid top
#define SEQ_GRID_BOTTOM      227                              // grid bottom
#define SEQ_GRID_H           (SEQ_GRID_BOTTOM - SEQ_GRID_TOP) // grid height
#define SEQ_GRID_GAP         10                               // row gap (cursor band)
#define SEQ_CURSOR_H         4                                // cursor height
#define SEQ_CURSOR_Y_OFF     3                                // cursor y offset below baseline
#define SEQ_TICK_Y_OFF       1                                // (unused; ticks drawn above baseline)
#define SEQ_TICK_H           3                                // beat tick height (above baseline)
#define SEQ_PLAYHEAD_W       2                                // playhead marker width (px)
#define SEQ_ENDLINE_Y        228                              // end line y (unused)
#define SEQ_READOUT_Y        235                              // readout row y
#define SEQ_READOUT_F1_X     24                               // readout field1 label x
#define SEQ_READOUT_F1_VX    44                               // readout field1 value x
#define SEQ_READOUT_F2_X     92                               // readout field2 label x
#define SEQ_READOUT_F2_VX    112                              // readout field2 value x
#define SEQ_READOUT_F3_X     152                              // readout field3 label x
#define SEQ_READOUT_F3_VX    172                              // readout field3 value x

// --- Edit pages (Groove / Seq / Patt) ---
// No page title: the top block header is the first line. A block is a header
// plus two rows of cells; a cell is a label and its value.
#define SEQ_EDIT_TOP_HEADER_Y        74  // top block header y
#define SEQ_EDIT_BOT_HEADER_Y        168 // bottom block header y
#define SEQ_EDIT_ROW_HEADER_ROW1_DY 25  // header -> row1, row1 -> row2
#define SEQ_EDIT_ROW_ROW1_ROW2_DY    32  // header -> row1, row1 -> row2
#define SEQ_EDIT_ROW_PARAM_VALUE_DY  14  // param label -> its value
#define SEQ_EDIT_ROW_X               20  // left x of the cells
#define SEQ_EDIT_COLUMN_DX           78  // x pitch between two cells

// --- Help page ---
#define SEQ_HELP_TITLE_X   90  // title x
#define SEQ_HELP_TITLE_Y   80  // title y
#define SEQ_HELP_LINE_X    25  // line left x
#define SEQ_HELP_LINE_Y    110 // first line y
#define SEQ_HELP_LINE_STEP 18  // line spacing

// --- Bottom bar ---
#define SEQ_TABS_Y     270 // first button row y
#define SEQ_TABS_DY    29  // second row offset
#define SEQ_TABS_COL_W 80  // button column pitch
#define SEQ_TABS_COL_X 40  // first column centre x

#endif
