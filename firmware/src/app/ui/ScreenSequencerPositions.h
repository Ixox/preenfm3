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
// Header cells under the title bar: name over value.
#define SEQ_HEAD_Y         24  // box top
#define SEQ_HEAD_H         32
#define SEQ_HEAD_LABEL_Y   26
#define SEQ_HEAD_VALUE_Y   39  // large font
#define SEQ_HEAD_BPM_X     2
#define SEQ_HEAD_SWING_X   62
#define SEQ_HEAD_SMALL_W   56
#define SEQ_HEAD_PATTERN_X 122
#define SEQ_HEAD_PATTERN_W 116
#define SEQ_BODY_X         2   // body clear rect origin x
#define SEQ_BODY_Y         71  // body clear rect origin y
#define SEQ_BODY_W         236 // body clear rect width
#define SEQ_BODY_H         195 // body clear rect height

// --- Beat / transport bar ---
#define SEQ_BEATBAR_X      0   // bar origin x
#define SEQ_BEATBAR_Y      61  // bar top y
#define SEQ_BEATBAR_W      240 // bar width
#define SEQ_BEATBAR_H      5   // bar height
#define SEQ_BEATBAR_TICK_W 2   // bar-start tick width
#define SEQ_BEATBAR_BAR_W  60  // px per bar (4 bars)
#define SEQ_BEATBAR_BEAT_W 15  // px per beat cell

// --- Track page ---
#define SEQ_TRACK_BODY_Y       68  // body clear rect, below the frame top
#define SEQ_TRACK_BODY_H       195
#define SEQ_TRACK_TOP          71  // first row y
#define SEQ_TRACK_ROW_PITCH    26  // row spacing
#define SEQ_TRACK_NUM_X        5   // row number x
#define SEQ_TRACK_NUM_DY       5   // number y offset in row
#define SEQ_TRACK_SEQNUM_X     24  // "S01" x
#define SEQ_TRACK_SEQNUM_DY    7
// Sequence strip: 4 bars of 8 columns.
#define SEQ_TRACK_STRIP_X      58
#define SEQ_TRACK_STRIP_DY     3   // strip top in the row, inside a 1 px frame
#define SEQ_TRACK_STRIP_H      18
#define SEQ_TRACK_STRIP_COLS   32
#define SEQ_TRACK_STRIP_COL_W  5
#define SEQ_TRACK_METER_X      224 // meter rect x
#define SEQ_TRACK_METER_DY     2   // meter y offset in row
#define SEQ_TRACK_METER_W      10   // meter width
#define SEQ_TRACK_METER_H      22  // meter height

// --- Steps page ---
// One-line boxes above and below the grid: encoders 1 to 3, then 4 to 6.
#define SEQ_STEP_TOP_Y       71
#define SEQ_STEP_BOTTOM_Y    248
#define SEQ_STEP_BOX_X       2
#define SEQ_STEP_BOX_DX      80
#define SEQ_STEP_BOX_W       76
#define SEQ_STEP_BOX_H       18
#define SEQ_STEP_TEXT_DY     3
// Instrument colour bar, at the left edge.
#define SEQ_STEP_BAR_W       8
#define SEQ_GRID_X           14                               // grid left
#define SEQ_GRID_W           224                              // grid width
#define SEQ_GRID_TOP         95                              // grid top
#define SEQ_GRID_BOTTOM      247                              // grid bottom
#define SEQ_GRID_H           (SEQ_GRID_BOTTOM - SEQ_GRID_TOP) // grid height
#define SEQ_GRID_GAP         10                               // row gap (cursor band)
#define SEQ_CURSOR_H         4                                // cursor height
#define SEQ_CURSOR_Y_OFF     1                                // cursor / playhead y offset below baseline
#define SEQ_TICK_Y_OFF       1                                // (unused; ticks drawn above baseline)
#define SEQ_READOUT_LABEL_Y  234                              // parameter name row y
#define SEQ_READOUT_VALUE_Y  248                              // value row y

// --- Edit pages (Groove / Seq / Patt) ---
// No page title: the top block header is the first line. A block is a header
// plus two rows of cells; a cell is a label and its value.
#define SEQ_EDIT_TOP_HEADER_Y       74  // top block header y
#define SEQ_EDIT_BOT_HEADER_Y       170 // bottom block header y
#define SEQ_EDIT_ROW_HEADER_ROW1_DY 24  // header -> row1 label
#define SEQ_EDIT_ROW_ROW1_ROW2_DY   34  // row1 -> row2
#define SEQ_EDIT_ROW_PARAM_VALUE_DY 14  // param label -> its value
#define SEQ_EDIT_ROW_X              3   // left x of the cell texts
#define SEQ_EDIT_COLUMN_DX          81  // x pitch between two cells
#define SEQ_EDIT_VALUE_W            72  // cell text width, 9 characters
#define SEQ_EDIT_CELL_CHARS         9
// Box around a cell, relative to the text position
#define SEQ_EDIT_BOX_DX             -1
#define SEQ_EDIT_BOX_DY             -3
#define SEQ_EDIT_BOX_W              74
#define SEQ_EDIT_BOX_H              32
// Title bar of a block, DY relative to the header
#define SEQ_EDIT_TITLE_X            2
#define SEQ_EDIT_TITLE_W            236
#define SEQ_EDIT_TITLE_DY           -3
#define SEQ_EDIT_TITLE_H            22

// --- Help popup ---
#define SEQ_HELP_H              262 // popup height, from the top of the screen
#define SEQ_HELP_BORDER         2   // popup frame thickness
#define SEQ_HELP_TITLE_Y        26  // title y, below the CPU box (title is centred)
#define SEQ_HELP_LINE_X         8   // line left x
#define SEQ_HELP_TEXT_TOP       42  // text block is centred between these two
#define SEQ_HELP_TEXT_BOTTOM    260
#define SEQ_HELP_LINE_STEP      15  // line spacing, 14 lines max
#define SEQ_HELP_LINES_PER_STEP 2   // lines drawn per refresh step

// --- Bottom bar ---
#define SEQ_TABS_Y     270 // first button row y
#define SEQ_TABS_DY    29  // second row offset
#define SEQ_TABS_COL_W 80  // button column pitch
#define SEQ_TABS_COL_X 40  // first column centre x

#endif
