/***********************************************************************************************

	Sega System C/C2 Driver
	-----------------------
	Version 0.54 - 02 Feb 2003
	(for changes see drivers\segac2.c)

	The video of the System C/C2 boards: the VDP itself is in vidhrdw/segavdp.c.

***********************************************************************************************/

#include "driver.h"
#include "segac2.h"


/******************************************************************************
	Video Start Functions
*******************************************************************************

	The palette RAM is shared by the VDP (CRAM writes) and the board.

******************************************************************************/

static int start_vdp(int sp_palbase, int display_enable, int scanbase, int line_scale, int set_visible_area)
{
	struct segavdp_interface intf;

	/* reset the palettes */
	memset(paletteram16, 0, 0x800 * sizeof(data16_t));

	intf.cram_mode        = SEGAVDP_CRAM_PALETTERAM;
	intf.cram_base        = 0;
	intf.bg_palbase       = 0x000;
	intf.sp_palbase       = sp_palbase;
	intf.scanbase         = scanbase;
	intf.line_scale       = line_scale;
	intf.display_enable   = display_enable;
	intf.set_visible_area = set_visible_area;
	intf.irq_update       = NULL;
	return segavdp_start(&intf);
}


VIDEO_START( segac2 )
{
	paletteram16 = auto_malloc(0x800 * sizeof(data16_t));

	/* the display is enabled by the board (control_w) */
	return start_vdp(0x100, 0, 0, 1, 1);
}


/* end-of-frame callback to mark the start of VBLANK */
VIDEO_EOF( segac2 )
{
	segavdp_eof();
}



/******************************************************************************
	Screen Refresh Functions
******************************************************************************/

/* core refresh: computes the final screen */
VIDEO_UPDATE( segac2 )
{
	int y;

	/* generate the final screen */
	for (y = cliprect->min_y; y <= cliprect->max_y; y++)
		segavdp_draw_line((UINT16 *)bitmap->line[y], y, 0);
}

