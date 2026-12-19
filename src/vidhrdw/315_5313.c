/***************************************************************************

	Sega 315-5313 VDP of the Mega Drive based boards (mode 5)

	Ported from 315_5313.cpp of MAME 0.289 (David Haywood): registers, DMA,
	the HV counter and the status port, the line renderer and the line
	timing of the interrupts. The VDP keeps its own line counter, started
	at the VBLANK of the screen; each line it draws the line into its
	render buffer, counts the H-INT and raises V-INT and the Z80 interrupt.

	The VDP occupies addresses C00000h to C0001Fh.

	C00000h    -   Data port (8=r/w, 16=r/w)
	C00002h    -   Data port (mirror)
	C00004h    -   Control port (8=r/w, 16=r/w)
	C00006h    -   Control port (mirror)
	C00008h    -   HV counter (8/16=r/o)
	C0000Ah    -   HV counter (mirror)
	C0000Ch    -   HV counter (mirror)
	C0000Eh    -   HV counter (mirror)
	C00011h    -   SN76489 PSG (8=w/o)
	C00013h    -   SN76489 PSG (mirror)
	C00015h    -   SN76489 PSG (mirror)
	C00017h    -   SN76489 PSG (mirror)

***************************************************************************/

#include "driver.h"
#include "state.h"
#include "vidhrdw/315_5313.h"

#define MD_CLOCK		53693175

#define MEGADRIV_VDP_VRAM(address) vram[(address) & 0x7fff]

#define MEGADRIVE_REG0_IRQ4_ENABLE      ((regs[0x00] & 0x10) >> 4)
#define MEGADRIVE_REG0_SPECIAL_PAL      ((regs[0x00] & 0x04) >> 2)
#define MEGADRIVE_REG0_DISPLAY_DISABLE  ((regs[0x00] & 0x01) >> 0)

#define MEGADRIVE_REG01_DISP_ENABLE     ((regs[0x01] & 0x40) >> 6)
#define MEGADRIVE_REG01_IRQ6_ENABLE     ((regs[0x01] & 0x20) >> 5)
#define MEGADRIVE_REG01_DMA_ENABLE      ((regs[0x01] & 0x10) >> 4)
#define MEGADRIVE_REG01_240_LINE        ((regs[0x01] & 0x08) >> 3)

#define MEGADRIVE_REG02_PATTERN_ADDR_A  ((regs[0x02] & 0x38) >> 3)
#define MEGADRIVE_REG03_PATTERN_ADDR_W  ((regs[0x03] & 0x3e) >> 1)
#define MEGADRIVE_REG04_PATTERN_ADDR_B  ((regs[0x04] & 0x07) >> 0)
#define MEGADRIVE_REG05_SPRITE_ADDR     ((regs[0x05] & 0x7f) >> 0)
#define MEGADRIVE_REG07_BGCOLOUR        ((regs[0x07] & 0x3f) >> 0)
#define MEGADRIVE_REG0A_HINT_VALUE      ((regs[0x0a] & 0xff) >> 0)
#define MEGADRIVE_REG0B_VSCROLL_MODE    ((regs[0x0b] & 0x04) >> 2)
#define MEGADRIVE_REG0B_HSCROLL_MODE    ((regs[0x0b] & 0x03) >> 0)
#define MEGADRIVE_REG0C_RS0             ((regs[0x0c] & 0x80) >> 7)
#define MEGADRIVE_REG0C_SHADOW_HIGLIGHT ((regs[0x0c] & 0x08) >> 3)
#define MEGADRIVE_REG0C_INTERLEAVE      ((regs[0x0c] & 0x06) >> 1)
#define MEGADRIVE_REG0C_RS1             ((regs[0x0c] & 0x01) >> 0)
#define MEGADRIVE_REG0D_HSCROLL_ADDR    ((regs[0x0d] & 0x3f) >> 0)
#define MEGADRIVE_REG0F_AUTO_INC        ((regs[0x0f] & 0xff) >> 0)
#define MEGADRIVE_REG10_VSCROLL_SIZE    ((regs[0x10] & 0x30) >> 4)
#define MEGADRIVE_REG10_HSCROLL_SIZE    ((regs[0x10] & 0x03) >> 0)
#define MEGADRIVE_REG11_WINDOW_RIGHT    ((regs[0x11] & 0x80) >> 7)
#define MEGADRIVE_REG11_WINDOW_HPOS     ((regs[0x11] & 0x1f) >> 0)
#define MEGADRIVE_REG12_WINDOW_DOWN     ((regs[0x12] & 0x80) >> 7)
#define MEGADRIVE_REG12_WINDOW_VPOS     ((regs[0x12] & 0x1f) >> 0)
#define MEGADRIVE_REG13_DMALENGTH1      ((regs[0x13] & 0xff) >> 0)
#define MEGADRIVE_REG14_DMALENGTH2      ((regs[0x14] & 0xff) >> 0)
#define MEGADRIVE_REG15_DMASOURCE1      ((regs[0x15] & 0xff) >> 0)
#define MEGADRIVE_REG16_DMASOURCE2      ((regs[0x16] & 0xff) >> 0)
#define MEGADRIVE_REG17_DMASOURCE3      ((regs[0x17] & 0xff) >> 0)
#define MEGADRIVE_REG17_DMATYPE         ((regs[0x17] & 0xc0) >> 6)

#define CODE_DMA()			(vdp_code & 0x20)
#define CODE_VRAM_COPY()	(vdp_code & 0x10)
#define CODE_VRAM_WRITE()	((vdp_code & 0x0f) == 0x01)
#define CODE_CRAM_WRITE()	((vdp_code & 0x0f) == 0x03)
#define CODE_VSRAM_WRITE()	((vdp_code & 0x0f) == 0x05)

#define MAX_HPOSITION 480

#define RENDER_WIDTH	320
#define RENDER_HEIGHT	480

static const unsigned hres[4] = { 256, 256, 320, 320 };

static struct sega315_5313_interface intf;

static UINT16 vram[0x8000];
static UINT16 cram[0x40];
static UINT16 vsram[0x40];
static UINT16 regs[0x20];
static UINT16 internal_sprite_attribute_table[0x200];
static UINT16 palette_lookup[0x40];
static pen_t pen_normal[64], pen_shadow[64], pen_hilight[64];
static int pen_special_pal;

static int command_pending;
static int command_part1;
static int command_part2;
static int vdp_code;
static int vdp_address;
static int vram_fill_pending;
static int vram_fill_length;
static int irq4counter;
static int imode_odd_frame;
static int sprite_collision;
static int irq6_pending;
static int irq4_pending;
static int scanline_counter;
static int vblank_flag;
static int imode;
static int visible_scanlines;
static int irq6_scanline;
static int z80irq_scanline;
static int total_scanlines;
static int base_total_scanlines;
static int vdp_pal;

static mame_timer *scanline_timer;
static mame_timer *irq6_on_timer;
static mame_timer *irq4_on_timer;
static mame_timer *render_timer;

static UINT8 sprite_renderline[1024];
static UINT8 highpri_renderline[320];
static UINT32 video_renderline[320];
static int line_has_layers;
static int line_shadow_highlight;
static int line_has_sprites;
static int line_has_highpri;
static UINT16 *render_bitmap;

struct nametable_t
{
	UINT32 row;
	int xflip;
	int pri;
	int colour;
};


/******************************************************************************
	Helpers
******************************************************************************/

static int get_hres(void)
{
	return (MEGADRIVE_REG0C_RS0 | (MEGADRIVE_REG0C_RS1 << 1)) & 3;
}

static double scanline_period(void)
{
	return screen_frame_period() / (double)total_scanlines;
}

static void lv6_irq(int state)
{
	if (intf.lv6_irq)
		(*intf.lv6_irq)(state);
}

static void lv4_irq(int state)
{
	if (intf.lv4_irq)
		(*intf.lv4_irq)(state);
}

static void snd_irq(int state)
{
	if (intf.snd_irq)
		(*intf.snd_irq)(state);
}

static void vram_w(int offset, UINT16 data, UINT16 mask)
{
	offset &= 0x7fff;
	vram[offset] = (vram[offset] & ~mask) | (data & mask);
}

static UINT32 get_tile_row(int code, int line)
{
	int base;

	if (imode == 3)
		base = ((code % 1024) * 32 + line * 2) & 0x7fff;
	else
		base = ((code % 2048) * 16 + line * 2) & 0x7fff;

	return ((UINT32)vram[base] << 16) | vram[base + 1];
}


/******************************************************************************
	Interrupt timers
******************************************************************************/

static void irq6_on_timer_callback(int param)
{
	if (MEGADRIVE_REG01_IRQ6_ENABLE)
		lv6_irq(1);
}

static void irq4_on_timer_callback(int param)
{
	lv4_irq(1);
}

void sega315_5313_irq_ack(void)
{
	if (irq6_pending && (regs[0x01] & 0x20))
	{
		irq6_pending = 0;
		lv6_irq(0);
	}
	else if (irq4_pending && (regs[0x00] & 0x10))
	{
		irq4_pending = 0;
		lv4_irq(0);
	}
}


/******************************************************************************
	Data and control ports
******************************************************************************/

static void vdp_address_inc(void)
{
	vdp_address += MEGADRIVE_REG0F_AUTO_INC;
	vdp_address &= 0xffff;
}

static void vdp_vram_write(UINT16 data)
{
	const int sprite_base_address = MEGADRIVE_REG0C_RS1 ? ((MEGADRIVE_REG05_SPRITE_ADDR & 0x7e) << 9) : ((MEGADRIVE_REG05_SPRITE_ADDR & 0x7f) << 9);
	const int spritetable_size = MEGADRIVE_REG0C_RS1 ? 0x400 : 0x200;
	const int lowlimit = sprite_base_address;
	const int highlimit = sprite_base_address + spritetable_size;

	if (vdp_address & 1)
		data = ((data & 0xff) << 8) | ((data >> 8) & 0xff);

	vram_w(vdp_address >> 1, data, 0xffff);

	/* The VDP stores an Internal copy of any data written to the Sprite Attribute Table.
	   This data is _NOT_ invalidated when the Sprite Base Address changes, thus allowing
	   for some funky effects, as used by Castlevania Bloodlines Stage 6-3 */
	if (vdp_address >= lowlimit && vdp_address < highlimit)
		internal_sprite_attribute_table[(vdp_address & (spritetable_size - 1)) >> 1] = data;

	vdp_address_inc();
}

static void vdp_vsram_write(UINT16 data)
{
	vsram[(vdp_address & 0x7e) >> 1] = data;
	vdp_address_inc();
}

static void write_cram_value(int offset, int data)
{
	cram[offset] = data;
	palette_lookup[offset] = ((cram[offset] & 0xe) >> 1) | ((cram[offset] & 0xe0) >> 2) | ((cram[offset] & 0xe00) >> 3);
	pen_special_pal = -1;
}

static void pens_postload(void)
{
	pen_special_pal = -1;
}

static void vdp_cram_write(UINT16 data)
{
	write_cram_value((vdp_address & 0x7e) >> 1, data);
	vdp_address_inc();
}

static void data_port_w(int data)
{
	int count;

	command_pending = 0;

	/*
	0000b : VRAM read
	0001b : VRAM write
	0011b : CRAM write
	0100b : VSRAM read
	0101b : VSRAM write
	1000b : CRAM read
	1100b : VRAM byte read (unhandled)
	*/

	if (vram_fill_pending)
	{
		vdp_address &= 0xffff;

		if (vdp_address & 1)
			vram_w(vdp_address >> 1, data & 0x00ff, 0x00ff);
		else
			vram_w(vdp_address >> 1, (data & 0x00ff) << 8, 0x00ff << 8);

		for (count = 0; count <= vram_fill_length; count++) /* <= for james pond 3 */
		{
			if (vdp_address & 1)
				vram_w(vdp_address >> 1, data & 0xff00, 0xff00);
			else
				vram_w(vdp_address >> 1, (data & 0xff00) >> 8, 0xff00 >> 8);

			vdp_address_inc();
		}

		regs[0x13] = 0;
		regs[0x14] = 0;
	}
	else
	{
		switch (vdp_code & 0x000f)
		{
			case 0x0001:
				vdp_vram_write(data);
				break;

			case 0x0003:
				vdp_cram_write(data);
				break;

			case 0x0005:
				vdp_vsram_write(data);
				break;

			default:
				break;
		}
	}
}

static void vdp_set_register(int regnum, UINT8 value)
{
	/* in mode 4 all writes beyond register 10 are ignored
	   bassmpro relies on this at Sega startup logo */
	if (!(regs[0x01] & 0x04) && regnum > 10)
		return;
	regs[regnum] = value;

	/* We need special handling for the IRQ enable registers, some games turn
	   off the irqs before they are taken, delaying them until the IRQ is turned
	   back on */

	if (regnum == 0x00)
	{
		/* fatalrew/killshow and sesame are very fussy about pending interrupts. */
		if (irq4_pending && MEGADRIVE_REG0_IRQ4_ENABLE)
			timer_adjust(irq4_on_timer, 16.0 * 4.0 / (double)MD_CLOCK, 0, 0);
		else
			lv4_irq(0);
	}

	if (regnum == 0x01)
	{
		if (irq6_pending && MEGADRIVE_REG01_IRQ6_ENABLE)
			timer_adjust(irq6_on_timer, 16.0 * 4.0 / (double)MD_CLOCK, 0, 0);
		else
			lv6_irq(0);
	}
}

static void update_code_and_address(void)
{
	vdp_code = ((command_part1 & 0xc000) >> 14) |
	           ((command_part2 & 0x00f0) >> 2);

	vdp_address = ((command_part1 & 0x3fff) >> 0) |
	              ((command_part2 & 0x0003) << 14);
}

static UINT16 vdp_get_word_from_68k_mem(UINT32 source)
{
	if (source <= 0x3fffff)
		return program_read_word_16be(source);
	else if ((source >= 0xe00000) && (source <= 0xffffff))
		return program_read_word_16be(source);
	else
		return mame_rand();
}

/*  Table from Charles Macdonald


    DMA Mode      Width       Display      Transfer Count
    -----------------------------------------------------
    68K > VDP     32-cell     Active       16
                              Blanking     167
                  40-cell     Active       18
                              Blanking     205
    VRAM Fill     32-cell     Active       15
                              Blanking     166
                  40-cell     Active       17
                              Blanking     204
    VRAM Copy     32-cell     Active       8
                              Blanking     83
                  40-cell     Active       9
                              Blanking     102

*/


/* Note, In reality this transfer is NOT instant, the 68k isn't paused
   as the 68k address bus isn't accessed */

/* Wani Wani World, James Pond 3, Pirates Gold! */
static void insta_vram_copy(UINT32 source, UINT16 length)
{
	int x;

	for (x = 0; x < length; x++)
	{
		UINT8 source_byte;

		if (source & 1) source_byte = MEGADRIV_VDP_VRAM((source & 0xffff) >> 1) & 0x00ff;
		else  source_byte = (MEGADRIV_VDP_VRAM((source & 0xffff) >> 1) & 0xff00) >> 8;

		if (vdp_address & 1)
			vram_w((vdp_address & 0xffff) >> 1, source_byte, 0x00ff);
		else
			vram_w((vdp_address & 0xffff) >> 1, (source_byte << 8), 0x00ff << 8);

		source++;
		vdp_address_inc();
	}
}

/* Instant, but we pause the 68k a bit */
static void insta_68k_to_vram_dma(UINT32 source, int length)
{
	int count;

	if (length == 0x00) length = 0xffff;

	/* This is a hack until real DMA timings are implemented */
	cpu_spinuntil_time(TIME_IN_NSEC(length * 1000 / 3500));

	for (count = 0; count < (length >> 1); count++)
	{
		vdp_vram_write(vdp_get_word_from_68k_mem(source));
		source += 2;
		if (source > 0xffffff) source = 0xe00000;
	}

	vdp_address &= 0xffff;

	regs[0x13] = 0;
	regs[0x14] = 0;

	regs[0x15] = (source >> 1) & 0xff;
	regs[0x16] = (source >> 9) & 0xff;
	regs[0x17] = (source >> 17) & 0xff;
}

static void insta_68k_to_cram_dma(UINT32 source, UINT16 length)
{
	int count;

	if (length == 0x00) length = 0xffff;

	for (count = 0; count < (length >> 1); count++)
	{
		write_cram_value((vdp_address & 0x7e) >> 1, vdp_get_word_from_68k_mem(source));
		source += 2;

		if (source > 0xffffff) source = 0xfe0000;

		vdp_address_inc();
	}

	regs[0x13] = 0;
	regs[0x14] = 0;

	regs[0x15] = (source >> 1) & 0xff;
	regs[0x16] = (source >> 9) & 0xff;
	regs[0x17] = (source >> 17) & 0xff;
}

static void insta_68k_to_vsram_dma(UINT32 source, UINT16 length)
{
	int count;

	if (length == 0x00) length = 0xffff;

	for (count = 0; count < (length >> 1); count++)
	{
		if (vdp_address >= 0x80) return; /* abandon */

		vsram[(vdp_address & 0x7e) >> 1] = vdp_get_word_from_68k_mem(source);
		source += 2;

		if (source > 0xffffff) source = 0xfe0000;

		vdp_address_inc();
	}

	regs[0x13] = 0;
	regs[0x14] = 0;

	regs[0x15] = (source >> 1) & 0xff;
	regs[0x16] = (source >> 9) & 0xff;
	regs[0x17] = (source >> 17) & 0xff;
}

/* This can be simplified quite a lot.. */
static void handle_dma_bits(void)
{
	if (MEGADRIVE_REG17_DMATYPE == 0x0 || MEGADRIVE_REG17_DMATYPE == 0x1)
	{
		const UINT32 source = (MEGADRIVE_REG15_DMASOURCE1 | (MEGADRIVE_REG16_DMASOURCE2 << 8) | ((MEGADRIVE_REG17_DMASOURCE3 & 0x7f) << 16)) << 1;
		const UINT16 length = (MEGADRIVE_REG13_DMALENGTH1 | (MEGADRIVE_REG14_DMALENGTH2 << 8)) << 1;
		int pushed = 0;

		if (MEGADRIVE_REG01_DMA_ENABLE && cpu_getactivecpu() != 0)
		{
			cpuintrf_push_context(0);
			pushed = 1;
		}

		if (CODE_VRAM_WRITE())
		{
			/* The 68k is frozen during this transfer, it should be safe to throw a few cycles away and do 'instant' DMA because the 68k can't detect it being in progress (can the z80?) */
			if (MEGADRIVE_REG01_DMA_ENABLE) insta_68k_to_vram_dma(source, length);
		}
		else if (CODE_CRAM_WRITE())
		{
			/* The 68k is frozen during this transfer, it should be safe to throw a few cycles away and do 'instant' DMA because the 68k can't detect it being in progress (can the z80?) */
			if (MEGADRIVE_REG01_DMA_ENABLE) insta_68k_to_cram_dma(source, length);
		}
		else if (CODE_VSRAM_WRITE())
		{
			/* The 68k is frozen during this transfer, it should be safe to throw a few cycles away and do 'instant' DMA because the 68k can't detect it being in progress (can the z80?) */
			if (MEGADRIVE_REG01_DMA_ENABLE) insta_68k_to_vsram_dma(source, length);
		}

		if (pushed)
			cpuintrf_pop_context();
	}
	else if (MEGADRIVE_REG17_DMATYPE == 0x2)
	{
		if (CODE_VRAM_WRITE() || CODE_CRAM_WRITE() || CODE_VSRAM_WRITE()) /* only effects when code is write */
		{
			if (MEGADRIVE_REG01_DMA_ENABLE)
			{
				vram_fill_pending = 1;
				vram_fill_length = (MEGADRIVE_REG13_DMALENGTH1 | (MEGADRIVE_REG14_DMALENGTH2 << 8));
			}
		}
	}
	else if (MEGADRIVE_REG17_DMATYPE == 0x3)
	{
		if (CODE_VRAM_COPY() || CODE_VRAM_WRITE()) /* 0x21 can be affects? */
		{
			const UINT32 source = (MEGADRIVE_REG15_DMASOURCE1 | (MEGADRIVE_REG16_DMASOURCE2 << 8)); /* source (byte offset) */
			const UINT16 length = (MEGADRIVE_REG13_DMALENGTH1 | (MEGADRIVE_REG14_DMALENGTH2 << 8)); /* length in bytes */

			if (MEGADRIVE_REG01_DMA_ENABLE) insta_vram_copy(source, length);
		}
	}
}

static void ctrl_port_w(int data)
{
	vram_fill_pending = 0; /* ?? */

	if (command_pending)
	{
		/* 2nd part of 32-bit command */
		command_pending = 0;
		command_part2 = data;

		update_code_and_address();
		if (CODE_DMA())
			handle_dma_bits();
	}
	else
	{
		if ((data & 0xc000) == 0x8000)
		{   /* Register Setting Command */
			const int regnum = (data & 0x3f00) >> 8;
			const int value  = (data & 0x00ff);

			vdp_set_register(regnum & 0x1f, value);
			vdp_code = 0;
			vdp_address = 0;
		}
		else
		{
			command_pending = 1;
			command_part1 = data;
			update_code_and_address();
		}
	}
}

WRITE16_HANDLER( sega315_5313_w )
{
	switch (offset << 1)
	{
		case 0x00:
		case 0x02:
			if (!ACCESSING_MSB)
				data = (data & 0x00ff) | data << 8;
			else if (!ACCESSING_LSB)
				data = (data & 0xff00) | data >> 8;
			data_port_w(data);
			break;

		case 0x04:
		case 0x06:
			ctrl_port_w(data);
			break;

		default:
			break;
	}
}

static UINT16 data_port_r(void)
{
	UINT16 retdata = 0;

	command_pending = 0;

	switch (vdp_code & 0x000f)
	{
		case 0x0000:
			retdata = MEGADRIV_VDP_VRAM((vdp_address & 0xfffe) >> 1);
			vdp_address_inc();
			break;

		case 0x0001:
		case 0x0003:
			retdata = mame_rand();
			break;

		case 0x0004:
			retdata = vsram[(vdp_address & 0x7e) >> 1];
			vdp_address_inc();
			break;

		case 0x0005:
			break;

		case 0x0008:
			retdata = cram[(vdp_address & 0x7e) >> 1];
			vdp_address_inc();
			break;

		default:
			retdata = mame_rand();
			break;
	}

	return retdata;
}

/*

 NTSC, 256x224
 -------------

 Lines  Description

 224    Active display
 8      Bottom border
 3      Bottom blanking
 3      Vertical blanking
 13     Top blanking
 11     Top border

 V counter values
 00-EA, E5-FF

PAL, 256x224
 ------------

 Lines  Description

 224    Active display
 32     Bottom border
 3      Bottom blanking
 3      Vertical blanking
 13     Top blanking
 38     Top border

 V counter values
 00-FF, 00-02, CA-FF

 PAL, 256x240
 ------------

 Lines  Description

 240    Active display
 24     Bottom border
 3      Bottom blanking
 3      Vertical blanking
 13     Top blanking
 30     Top border

 V counter values
 00-FF, 00-0A, D2-FF



 Pixels H.Cnt   Description
  256 : 00-7F : Active display
   15 : 80-87 : Right border
    8 : 87-8B : Right blanking
   26 : 8B-ED : Horizontal sync
    2 : ED-EE : Left blanking
   14 : EE-F5 : Color burst
    8 : F5-F9 : Left blanking
   13 : F9-FF : Left border

*/

static UINT16 get_hposition(void)
{
	double elapsed = timer_timeelapsed(scanline_timer);
	double period = scanline_period();

	if (elapsed < period)
		return (UINT16)(MAX_HPOSITION * (elapsed / period));

	/* in some cases (probably due to rounding errors) we get some stupid results (the odd huge value where the time elapsed is much higher than the scanline time??!).. hopefully by clamping the result to the maximum we limit errors */
	return MAX_HPOSITION;
}

static UINT16 ctrl_port_r(void)
{
	/* Battletoads is very fussy about the vblank flag
	   it wants it to be 1. in scanline 224 */

	/* Double Dragon 2 is very sensitive to hblank timing */
	/* xperts is very fussy too */

	/* Game no Kanzume Otokuyou (J) [!] is also fussy
	  - it cares about the bits labeled always 0, always 1.. (!)
	 */

	/* Megalo Mania also fussy - cares about pending flag*/

	const int sprite_overflow = 0;
	int odd_frame = 0;
	int hblank_flag = 0;
	const int dma_active = 0;
	int vblank = vblank_flag;
	const int fifo_empty = 1;
	const int fifo_full = 0;
	UINT16 hpos;

	if (imode & 1) odd_frame = imode_odd_frame ^ 1;

	hpos = get_hposition();

	if (hpos > 400) hblank_flag = 1;
	if (hpos > 460) hblank_flag = 0;

	/* extra case */
	if (MEGADRIVE_REG01_DISP_ENABLE == 0) vblank = 1;

/*

// these aren't *always* 0/1 some of them are open bus return
 d15 - Always 0
 d14 - Always 0
 d13 - Always 1
 d12 - Always 1

 d11 - Always 0
 d10 - Always 1
 d9  - FIFO Empty
 d8  - FIFO Full

 d7  - Vertical interrupt pending
 d6  - Sprite overflow on current scan line
 d5  - Sprite collision
 d4  - Odd frame

 d3  - Vertical blanking
 d2  - Horizontal blanking
 d1  - DMA in progress
 d0  - PAL mode flag
*/

	return (1 << 13) | /* ALWAYS 1 */
			(1 << 12) | /* ALWAYS 1 */
			(1 << 10) | /* ALWAYS 1 */
			(fifo_empty << 9) | /* FIFO EMPTY */
			(fifo_full << 8) | /* FIFO FULL */
			(irq6_pending << 7) | /* exmutants has a tight loop checking this .. */
			(sprite_overflow << 6) |
			(sprite_collision << 5) |
			(odd_frame << 4) |
			(vblank << 3) |
			(hblank_flag << 2) |
			(dma_active << 1) |
			(vdp_pal << 0); /* PAL MODE FLAG checked by striker for region prot.. */
}

static const UINT8 vc_ntsc_224[] =
{
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,    0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a,    0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
	0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a,    0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,    0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a,    0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
	0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,    0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
	0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,    0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
	0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,    0x7b, 0x7c, 0x7d, 0x7e, 0x7f,
	0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a,    0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
	0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,    0x9b, 0x9c, 0x9d, 0x9e, 0x9f,
	0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa,    0xab, 0xac, 0xad, 0xae, 0xaf,
	0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,    0xbb, 0xbc, 0xbd, 0xbe, 0xbf,
	0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca,    0xcb, 0xcc, 0xcd, 0xce, 0xcf,
	0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,    0xdb, 0xdc, 0xdd, 0xde, 0xdf,
	0xe0, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea,/**/0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
	0xea, 0xeb, 0xec, 0xed, 0xee, 0xef, 0xf0, 0xf1, 0xf2, 0xf3, 0xf4,    0xf5, 0xf6, 0xf7, 0xf8, 0xf9,
	0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff
};

static const UINT8 vc_ntsc_240[] =
{
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
	0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
	0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
	0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
	0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f,
	0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
	0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f,
	0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf,
	0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe, 0xbf,
	0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf,
	0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf,
	0xe0, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xeb, 0xec, 0xed, 0xee, 0xef,
	0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05
};

static UINT16 megadriv_read_hv_counters(void)
{
	/* Bubble and Squeek wants vcount=0xe0 */
	/* Dracula is very sensitive to this */
	/* Marvel Land is sensitive to this */

	int vpos = scanline_counter;
	UINT16 hpos = get_hposition();
	int line;

	if (hpos > 460) vpos++; /* when does vpos increase.. also on sms, check game gear manual.. */

	/* shouldn't happen.. */
	if (vpos < 0)
		vpos = total_scanlines;

	line = vpos % total_scanlines;
	if (MEGADRIVE_REG01_240_LINE)
	{
		if (line >= sizeof(vc_ntsc_240))
			line = sizeof(vc_ntsc_240) - 1;
		vpos = vc_ntsc_240[line];
	}
	else
	{
		if (line >= sizeof(vc_ntsc_224))
			line = sizeof(vc_ntsc_224) - 1;
		vpos = vc_ntsc_224[line];
	}

	if (hpos > 0xf7) hpos -= 0x49;

	return ((vpos & 0xff) << 8) | (hpos & 0xff);
}

READ16_HANDLER( sega315_5313_r )
{
	UINT16 retvalue = 0;

	switch (offset << 1)
	{
		case 0x00:
		case 0x02:
			retvalue = data_port_r();
			break;

		case 0x04:
		case 0x06:
			retvalue = ctrl_port_r();
			break;

		case 0x08:
		case 0x0a:
		case 0x0c:
		case 0x0e:
			retvalue = megadriv_read_hv_counters();
			break;

		case 0x10:
		case 0x12:
		case 0x14:
		case 0x16:
			retvalue = 0;
			break;
	}
	return retvalue;
}


/******************************************************************************
	Line renderer
******************************************************************************/

/*

 - The 80th sprite has been drawn in 40-cell mode.
 - The 64th sprite has been drawn in 32-cell mode.
 - Twenty sprites on the same scanline have been drawn in 40 cell mode.
 - Sixteen sprites on the same scanline have been drawn in 32 cell mode.
 - 320 pixels worth of sprite data has been drawn on the same scanline
   in 40 cell mode.
 - 256 pixels worth of sprite data has been drawn on the same scanline
   in 32 cell mode.
 - The currently drawn sprite has a link field of zero.

*/

/*

 $05 - Sprite Attribute Table Base Address
 -----------------------------------------

 Bits 6-0 of this register correspond to bits A15-A09 of the sprite
 attribute table.

 In 40-cell mode, A09 is always forced to zero.

*/

static void render_spriteline_to_spritebuffer(int scanline)
{
	const int ytile_shift = (imode == 3) ? 4 : 3;
	const int yline_mask = (imode == 3) ? 0xf : 0x7;
	const int spr_height = (imode == 3) ? 16 : 8;
	int maxsprites = 0;
	int maxpixels = 0;
	UINT16 base_address = 0;
	int ypos, xpos, addr;
	int drawypos;
	int drawheight;
	int spritemask = 0;
	UINT8 height, width, link, xflip, yflip, colour, pri;
	int spritenum = 0;

	const int screenwidth = get_hres();

	switch (screenwidth & 3)
	{
		case 0: maxsprites = 64; maxpixels = 256; base_address = (MEGADRIVE_REG05_SPRITE_ADDR & 0x7f) << 9; break;
		case 1: maxsprites = 64; maxpixels = 256; base_address = (MEGADRIVE_REG05_SPRITE_ADDR & 0x7f) << 9; break;
		case 2: maxsprites = 80; maxpixels = 320; base_address = (MEGADRIVE_REG05_SPRITE_ADDR & 0x7e) << 9; break;
		case 3: maxsprites = 80; maxpixels = 320; base_address = (MEGADRIVE_REG05_SPRITE_ADDR & 0x7e) << 9; break;
	}

	/* Clear our Render Buffer */
	memset(sprite_renderline, 0, 512);
	line_has_sprites = 0;

	do
	{
		height= ((internal_sprite_attribute_table[(spritenum * 4) + 0x1] & 0x0300) >> 8) + 1;
		width = ((internal_sprite_attribute_table[(spritenum * 4) + 0x1] & 0x0c00) >> 10) + 1;
		link  =  (internal_sprite_attribute_table[(spritenum * 4) + 0x1] & 0x007f) >> 0;
		xpos  =  (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x3) & 0x01ff) >> 0; /* 0x03ff? */ /* pirates gold has a sprite with co-ord 0x200... */

		if (imode == 3)
		{
			ypos  = (internal_sprite_attribute_table[(spritenum * 4) + 0x0] & 0x03ff) >> 0; /* 0x3ff requried in interlace mode (sonic 2 2 player) */
			drawypos = ypos - 256;
			drawheight = height * 16;
		}
		else
		{
			ypos  = (internal_sprite_attribute_table[(spritenum * 4) + 0x0] & 0x01ff) >> 0; /* 0x03ff? */ /* puyo puyo requires 0x1ff mask, not 0x3ff, see speech bubble corners */
			drawypos = ypos - 128;
			drawheight = height * 8;
		}

		if ((drawypos <= scanline) && ((drawypos + drawheight) > scanline))
		{
			int yline, ytile;

			addr  = (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x2) & 0x07ff) >> 0;
			xflip = (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x2) & 0x0800) >> 11;
			yflip = (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x2) & 0x1000) >> 12;
			colour= (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x2) & 0x6000) >> 13;
			pri   = (MEGADRIV_VDP_VRAM(((base_address >> 1) + spritenum * 4) + 0x2) & 0x8000) >> 15;

			if (imode == 3)
				addr &= 0x3ff;

			if (pri == 1) pri = 0x80;
			else pri = 0x40;

			/* FIXME: Checkout this portion */
			/* I'm sure this isn't right but sprite 0 + other sprite seem to do something..
			   maybe spritemask |= 2 should be set for anything < 0x40 ?*/
			if (xpos == 0x00) spritemask |= 1;

			if ((xpos > 0) && (xpos < 0x40)) spritemask |= 2;

			if (spritemask == 0x3)
				return;
			/* end todo: */

			yline = scanline - drawypos;
			ytile = yline >> ytile_shift;
			if (ytile < height)
			{
				int xtile;

				yline &= yline_mask;

				for (xtile = 0; xtile < width; xtile++)
				{
					int xtile_code;
					int ytile_code, yline_addr;
					UINT32 row;
					int xxx, loopcount;

					if (!xflip)
						xtile_code = xtile;
					else
						xtile_code = (width - xtile - 1);

					if (!yflip)
					{
						ytile_code = ytile;
						yline_addr = yline;
					}
					else
					{
						ytile_code = (height - ytile - 1);
						yline_addr = (spr_height - yline - 1);
					}

					xtile_code *= height;

					row = get_tile_row(addr + xtile_code + ytile_code, yline_addr);

					xxx = (xpos + xtile * 8) & 0x1ff;

					for (loopcount = 0; loopcount < 8; loopcount++)
					{
						const UINT8 dat = (row >> (xflip ? loopcount * 4 : 28 - loopcount * 4)) & 0x0f;
						if (dat) { if (!sprite_renderline[xxx]) { sprite_renderline[xxx] = dat | (colour << 4) | pri; line_has_sprites = 1; } else { sprite_collision = 1; } }
						xxx++; xxx &= 0x1ff;
						if (--maxpixels == 0x00) return;
					}
				}
			}
		}

		spritenum = link;
		maxsprites--;
	}
	while ((maxsprites >= 0) && (link != 0));
}

static void get_vcolumn_tilebase(int *vcolumn, int *tile_base, UINT16 base, int vscroll, int scanline, int vsize, int hsize, int hcolumn)
{
	if (imode == 3)
	{
		*vcolumn = (vscroll + scanline) & ((vsize * 16) - 1);
		*tile_base = (base >> 1) + ((*vcolumn >> 4) * hsize) + hcolumn;
	}
	else
	{
		*vcolumn = (vscroll + scanline) & ((vsize * 8) - 1);
		*tile_base = (base >> 1) + ((*vcolumn >> 3) * hsize) + hcolumn;
	}
	*tile_base &= 0x7fff;
}

static void get_window_tilebase(int *tile_base, UINT16 base, int vcolumn, int window_hsize, int hcolumn)
{
	if (imode == 3)
		*tile_base = (base >> 1) + ((vcolumn >> 4) * window_hsize) + hcolumn;
	else
		*tile_base = (base >> 1) + ((vcolumn >> 3) * window_hsize) + hcolumn;

	*tile_base &= 0x7fff;
}

static void get_nametable(UINT16 tile_base, struct nametable_t *tile, int vcolumn)
{
	const UINT16 tile_dat = MEGADRIV_VDP_VRAM(tile_base);
	const int yflip = (tile_dat & 0x1000);
	const int hmask = ((imode == 3) ? 16 : 8) - 1;
	UINT16 code = (tile_dat & 0x07ff);

	tile->xflip = (tile_dat & 0x0800);
	tile->colour = (tile_dat & 0x6000) >> 13;
	tile->pri = (tile_dat & 0x8000) >> 15;

	if (imode == 3)
		code &= 0x3ff;

	if (!yflip) tile->row = get_tile_row(code, vcolumn & hmask);
	else tile->row = get_tile_row(code, (hmask - vcolumn) & hmask);
}

static UINT32 tile_row_reverse(UINT32 v)
{
	v = ((v >> 4) & 0x0f0f0f0f) | ((v & 0x0f0f0f0f) << 4);
	return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24);
}

#define TILE_PIX(i)	((r >> ((i) * 4)) & 0x0f)
#define TILE_LOW(i)	{ const int d = TILE_PIX(i); if (d) dst[i] = d | col; }
#define TILE_FG(i)	{ const int d = TILE_PIX(i); dst[i] = d ? (d | col | 0x80) : (dst[i] | 0x80); }
#define TILE_BG(i)	dst[i] = TILE_PIX(i) | col | 0x80;
#define TILE_HI(i)	{ const int d = TILE_PIX(i); if (d) dst[i] = d | col | 0x80; }
#define TILE_8(m)	m(0) m(1) m(2) m(3) m(4) m(5) m(6) m(7)

static void draw_tile(const struct nametable_t *tile, int start, int end, int *dpos, int is_fg)
{
	const UINT32 row = tile->row;
	const int col = tile->colour << 4;
	int pos = *dpos;
	int n = end - start;
	int s, step;

	*dpos += n;

	if (!row && (!tile->pri || !line_shadow_highlight))
		return;

	if (tile->pri)
		line_has_highpri = 1;

	if (!line_shadow_highlight && tile->pri)
	{
		UINT8 *dst = &highpri_renderline[pos];

		if (n == 8)
		{
			const UINT32 r = tile->xflip ? row : tile_row_reverse(row);
			TILE_8(TILE_HI)
			return;
		}
		step = tile->xflip ? 4 : -4;
		s = tile->xflip ? start * 4 : 28 - start * 4;
		for (; n > 0; n--, dst++, s += step)
		{
			const int dat = (row >> s) & 0x0f;
			if (dat) *dst = dat | col | 0x80;
		}
		return;
	}

	if (n == 8)
	{
		const UINT32 r = tile->xflip ? row : tile_row_reverse(row);

		if (!tile->pri)
		{
			UINT32 *dst = &video_renderline[pos];
			TILE_8(TILE_LOW)
		}
		else if (is_fg)
		{
			UINT8 *dst = &highpri_renderline[pos];
			TILE_8(TILE_FG)
		}
		else
		{
			UINT8 *dst = &highpri_renderline[pos];
			TILE_8(TILE_BG)
		}
		return;
	}

	step = tile->xflip ? 4 : -4;
	s = tile->xflip ? start * 4 : 28 - start * 4;

	if (!tile->pri)
	{
		for (; n > 0; n--, pos++, s += step)
		{
			const int dat = (row >> s) & 0x0f;
			if (dat) video_renderline[pos] = dat | col;
		}
	}
	else if (is_fg)
	{
		for (; n > 0; n--, pos++, s += step)
		{
			const int dat = (row >> s) & 0x0f;
			if (dat) highpri_renderline[pos] = dat | col | 0x80;
			else highpri_renderline[pos] |= 0x80;
		}
	}
	else
	{
		for (; n > 0; n--, pos++, s += step)
			highpri_renderline[pos] = ((row >> s) & 0x0f) | col | 0x80;
	}
}

#undef TILE_8
#undef TILE_HI
#undef TILE_BG
#undef TILE_FG
#undef TILE_LOW
#undef TILE_PIX

/* Clean up this function (!) */
static void render_videoline_to_videobuffer(int scanline)
{
	UINT16 base_w = 0;

	UINT16 hsize = 64;
	UINT16 vsize = 64;
	int window_firstline;
	int window_lastline;
	int window_firstcol;
	int window_lastcol;
	int numcolumns = 0;
	int hscroll_a = 0;
	int hscroll_b = 0;
	int window_hsize = 0;
	int window_vsize = 0;
	int non_window_firstcol;
	int non_window_lastcol;
	const int screenheight = MEGADRIVE_REG01_240_LINE ? 240 : 224;
	struct nametable_t tile;
	const unsigned horz = 320;
	UINT16 base_a, base_b, size, window_right, window_down, hscroll_base;
	int screenwidth, window_is_bugged, vscroll, column, x;
	unsigned u;

	/* Clear our Render Buffer */
	for (u = 0; u < horz; u++)
		video_renderline[u] = MEGADRIVE_REG07_BGCOLOUR | 0x20000; /* mark as BG */

	memset(highpri_renderline, 0, horz);
	line_has_layers = 0;
	line_has_highpri = 0;
	line_shadow_highlight = MEGADRIVE_REG0C_SHADOW_HIGLIGHT;

	/* is this line enabled? */
	if (!MEGADRIVE_REG01_DISP_ENABLE)
		return;

	/* looks different? */
	if (MEGADRIVE_REG0_DISPLAY_DISABLE)
		return;

	base_a = MEGADRIVE_REG02_PATTERN_ADDR_A << 13;
	base_b = MEGADRIVE_REG04_PATTERN_ADDR_B << 13;
	size   = MEGADRIVE_REG10_HSCROLL_SIZE | (MEGADRIVE_REG10_VSCROLL_SIZE << 4);
	window_right = MEGADRIVE_REG11_WINDOW_RIGHT;
	window_down = MEGADRIVE_REG12_WINDOW_DOWN;

	screenwidth = get_hres();

	switch (screenwidth)
	{
		case 0: numcolumns = 32; window_hsize = 32; window_vsize = 32; base_w = (MEGADRIVE_REG03_PATTERN_ADDR_W & 0x1f) << 11; break;
		case 1: numcolumns = 32; window_hsize = 32; window_vsize = 32; base_w = (MEGADRIVE_REG03_PATTERN_ADDR_W & 0x1f) << 11; break;
		case 2: numcolumns = 40; window_hsize = 64; window_vsize = 32; base_w = (MEGADRIVE_REG03_PATTERN_ADDR_W & 0x1e) << 11; break;
		case 3: numcolumns = 40; window_hsize = 64; window_vsize = 32; base_w = (MEGADRIVE_REG03_PATTERN_ADDR_W & 0x1e) << 11; break; /* talespin cares about base mask, used for status bar */
	}

	/* Calculate Exactly where we're going to draw the Window, and if the Window Bug applies */
	window_is_bugged = 0;
	if (window_right)
	{
		window_firstcol = MEGADRIVE_REG11_WINDOW_HPOS * 16;
		window_lastcol = numcolumns * 8;
		if (window_firstcol > window_lastcol) window_firstcol = window_lastcol;

		non_window_firstcol = 0;
		non_window_lastcol = window_firstcol;
	}
	else
	{
		window_firstcol = 0;
		window_lastcol = MEGADRIVE_REG11_WINDOW_HPOS * 16;
		if (window_lastcol > numcolumns * 8) window_lastcol = numcolumns * 8;

		non_window_firstcol = window_lastcol;
		non_window_lastcol = numcolumns * 8;

		if (window_lastcol != 0) window_is_bugged = 1;
	}

	if (window_down)
	{
		window_firstline = MEGADRIVE_REG12_WINDOW_VPOS * 8;
		window_lastline = screenheight; /* 240 in PAL? */
		if (window_firstline > screenheight) window_firstline = screenheight;
	}
	else
	{
		window_firstline = 0;
		window_lastline = MEGADRIVE_REG12_WINDOW_VPOS * 8;
		if (window_lastline > screenheight) window_lastline = screenheight;
	}

	/* if we're on a window scanline between window_firstline and window_lastline the window is the full width of the screen */
	if (scanline >= window_firstline && scanline < window_lastline)
	{
		window_firstcol = 0; window_lastcol = numcolumns * 8; /* window is full-width of the screen */
		non_window_firstcol = 0; non_window_lastcol = 0; /* disable non-window */
	}

	hscroll_base = MEGADRIVE_REG0D_HSCROLL_ADDR << 10;

	switch (size)
	{
		case 0x00: hsize = 32;  vsize = 32; break;
		case 0x01: hsize = 64;  vsize = 32; break;
		case 0x02: hsize = 64;  vsize = 1; break;
		case 0x03: hsize = 128; vsize = 32; break;

		case 0x10: hsize = 32;  vsize = 64; break;
		case 0x11: hsize = 64;  vsize = 64; break;
		case 0x12: hsize = 64;  vsize = 1; break;
		case 0x13: hsize = 128; vsize = 32; break;

		case 0x20: hsize = 32;  vsize = 64; break;
		case 0x21: hsize = 64;  vsize = 64; break;
		case 0x22: hsize = 64;  vsize = 1; break;
		case 0x23: hsize = 128; vsize = 64; break;

		case 0x30: hsize = 32;  vsize = 128; break;
		case 0x31: hsize = 64;  vsize = 64; break; /* super skidmarks attempts this.. */
		case 0x32: hsize = 64;  vsize = 1; break;
		case 0x33: hsize = 128; vsize = 128; break;
	}

	switch (MEGADRIVE_REG0B_HSCROLL_MODE)
	{
		case 0x00: /* Full Screen Scroll */
			hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0);
			hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1);
			break;

		case 0x01: /* 'Broken' Line Scroll */
			if (imode == 3)
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + ((scanline >> 1) & 7) * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + ((scanline >> 1) & 7) * 2);
			}
			else
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + (scanline & 7) * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + (scanline & 7) * 2);
			}
			break;

		case 0x02: /* Cell Scroll */
			if (imode == 3)
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + ((scanline >> 1) & ~7) * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + ((scanline >> 1) & ~7) * 2);
			}
			else
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + (scanline & ~7) * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + (scanline & ~7) * 2);
			}
			break;

		case 0x03: /* Full Line Scroll */
			if (imode == 3)
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + (scanline >> 1) * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + (scanline >> 1) * 2);
			}
			else
			{
				hscroll_a = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 0 + scanline * 2);
				hscroll_b = MEGADRIV_VDP_VRAM((hscroll_base >> 1) + 1 + scanline * 2);
			}
			break;
	}

	/* Low Priority B Tiles */
	for (column = 0; column < numcolumns / 2; column++)
	{   /* 20x 16x1 blocks */
		int vcolumn;

		/* Get V Scroll Value for this block */

		int dpos = column * 16;

		/* hscroll is not divisible by 8, this segment will contain 3 tiles, 1 partial, 1 whole, 1 partial */
		const int hscroll_part = 8 - (hscroll_b & 7);
		int tile_base;
		int hcolumn;

		if (hscroll_part != 8)
		{
			if (column == 0)
			{
				if (MEGADRIVE_REG0B_VSCROLL_MODE)
				{
					if (hscroll_b & 0xf) vscroll = vsram[((column - 1) * 2 + 1) & 0x3f];
					else vscroll = vsram[(column * 2 + 1) & 0x3f];
				}
				else
				{
					vscroll = vsram[1];
				}

				hcolumn = ((column * 2 - 1) - (hscroll_b >> 3)) & (hsize - 1);

				get_vcolumn_tilebase(&vcolumn, &tile_base, base_b, vscroll, scanline, vsize, hsize, hcolumn);
				get_nametable(tile_base, &tile, vcolumn);
				draw_tile(&tile, hscroll_part, 8, &dpos, 0);
			}
			else
				dpos += 8 - hscroll_part;
		}

		if (MEGADRIVE_REG0B_VSCROLL_MODE)
		{
			if (hscroll_b & 0xf) vscroll = vsram[((column - 1) * 2 + 1) & 0x3f];
			else vscroll = vsram[(column * 2 + 1) & 0x3f];
		}
		else
		{
			vscroll = vsram[1];
		}

		hcolumn = ((column * 2) - (hscroll_b >> 3)) & (hsize - 1);

		get_vcolumn_tilebase(&vcolumn, &tile_base, base_b, vscroll, scanline, vsize, hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, 8, &dpos, 0);

		if (MEGADRIVE_REG0B_VSCROLL_MODE)
		{
			vscroll = vsram[(column * 2 + 1) & 0x3f];
		}
		else
		{
			vscroll = vsram[1];
		}

		hcolumn = ((column * 2 + 1) - (hscroll_b >> 3)) & (hsize - 1);

		get_vcolumn_tilebase(&vcolumn, &tile_base, base_b, vscroll, scanline, vsize, hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, (column + 1 < numcolumns / 2) ? 8 : hscroll_part, &dpos, 0);
	}
	/* END */

	/* Low Priority A Tiles + Window(!) */

	for (column = window_firstcol / 16; column < window_lastcol / 16; column++)
	{
		int tile_base;

		const int vcolumn = scanline & ((window_vsize * 8) - 1);
		int dpos = column * 16;
		int hcolumn = (column * 2) & (window_hsize - 1);

		get_window_tilebase(&tile_base, base_w, vcolumn, window_hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, 8, &dpos, 1);

		hcolumn = (column * 2 + 1) & (window_hsize - 1);

		get_window_tilebase(&tile_base, base_w, vcolumn, window_hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, 8, &dpos, 1);
	}

	/* Non Window Part */

	for (column = non_window_firstcol / 16; column < non_window_lastcol / 16; column++)
	{   /* 20x 16x1 blocks */
		int vcolumn;

		int dpos = column * 16;

		/* hscroll is not divisible by 8, this segment will contain 3 tiles, 1 partial, 1 whole, 1 partial */
		const int hscroll_part = 8 - (hscroll_a & 7);
		int hcolumn;
		int tile_base;

		if (hscroll_part != 8)
		{
			if (column == non_window_firstcol / 16)
			{
				if (MEGADRIVE_REG0B_VSCROLL_MODE)
				{
					if (hscroll_a & 0xf) vscroll = vsram[((column - 1) * 2 + 0) & 0x3f];
					else vscroll = vsram[(column * 2 + 0) & 0x3f];
				}
				else
				{
					vscroll = vsram[0];
				}

				if ((!window_is_bugged) || ((hscroll_a & 0xf) == 0) || (column > non_window_firstcol / 16)) hcolumn = ((column * 2 - 1) - (hscroll_a >> 3)) & (hsize - 1);
				else hcolumn = ((column * 2 + 1) - (hscroll_a >> 3)) & (hsize - 1);

				get_vcolumn_tilebase(&vcolumn, &tile_base, base_a, vscroll, scanline, vsize, hsize, hcolumn);
				get_nametable(tile_base, &tile, vcolumn);
				draw_tile(&tile, hscroll_part, 8, &dpos, 1);
			}
			else
				dpos += 8 - hscroll_part;
		}

		if (MEGADRIVE_REG0B_VSCROLL_MODE)
		{
			if (hscroll_a & 0xf) vscroll = vsram[((column - 1) * 2 + 0) & 0x3f];
			else vscroll = vsram[(column * 2 + 0) & 0x3f];
		}
		else
		{
			vscroll = vsram[0];
		}

		if ((!window_is_bugged) || ((hscroll_a & 0xf) == 0) || (column > non_window_firstcol / 16)) hcolumn = ((column * 2) - (hscroll_a >> 3)) & (hsize - 1); /* not affected by bug? */
		else
		{
			if ((hscroll_a & 0xf) < 8) hcolumn = ((column * 2) - (hscroll_a >> 3)) & (hsize - 1);
			else hcolumn = ((column * 2 + 2) - (hscroll_a >> 3)) & (hsize - 1);
		}

		get_vcolumn_tilebase(&vcolumn, &tile_base, base_a, vscroll, scanline, vsize, hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, 8, &dpos, 1);

		if (MEGADRIVE_REG0B_VSCROLL_MODE)
		{
			vscroll = vsram[(column * 2 + 0) & 0x3f];
		}
		else
		{
			vscroll = vsram[0];
		}

		if ((!window_is_bugged) || ((hscroll_a & 0xf) == 0) || (column > non_window_firstcol / 16)) hcolumn = ((column * 2 + 1) - (hscroll_a >> 3)) & (hsize - 1);
		else hcolumn = ((column * 2 + 1) - (hscroll_a >> 3)) & (hsize - 1);

		get_vcolumn_tilebase(&vcolumn, &tile_base, base_a, vscroll, scanline, vsize, hsize, hcolumn);
		get_nametable(tile_base, &tile, vcolumn);
		draw_tile(&tile, 0, (column + 1 < non_window_lastcol / 16) ? 8 : hscroll_part, &dpos, 1);
	}
	/* END */

/* MEGADRIVE_REG0C_SHADOW_HIGLIGHT */
	line_has_layers = 1;
	if (MEGADRIVE_REG0C_SHADOW_HIGLIGHT)
	{
		for (x = 0; x < horz; x++)
		{
			const UINT8 spr = sprite_renderline[x + 128];
			const int dat = highpri_renderline[x];
			const UINT8 spritedata = spr & 0x3f;

			/* Low Priority Sprites */
			/* Special Shadow / Highlight processing */
			if (spr & 0x40)
			{
				if ((spritedata == 0x0e) || (spritedata == 0x1e) || (spritedata == 0x2e))
				{
					/* BUG in sprite chip, these colours are always normal intensity */
					video_renderline[x] = spritedata | 0x4000;
					video_renderline[x] |= 0x10000; /* mark as sprite pixel */
				}
				else if (spritedata == 0x3e)
				{
					/* Everything below this is half colour, mark with 0x8000 to mark highlight' */
					video_renderline[x] = video_renderline[x] | 0x8000; /* spiderwebs.. */
				}
				else if (spritedata == 0x3f)
				{
					/* This is a Shadow operator, but everything below is already low pri, no effect */
					video_renderline[x] = video_renderline[x] | 0x2000;
				}
				else
				{
					video_renderline[x] = spritedata;
					video_renderline[x] |= 0x10000; /* mark as sprite pixel */
				}
			}

			/* High Priority A+B Tiles */
			/* Shadow / Highlight Mode */
			if (dat & 0x80)
			{
				if (dat & 0x0f) video_renderline[x] = (dat & 0x3f) | 0x4000;
				else video_renderline[x] = video_renderline[x] | 0x4000; /* set 'normal' */
			}

			/* High Priority Sprites */
			if (spr & 0x80)
			{
				if (spritedata == 0x3e)
				{
					/* set flag 0x8000 to indicate highlight */
					video_renderline[x] = video_renderline[x] | 0x8000;
				}
				else if (spritedata == 0x3f)
				{
					/* This is a Shadow operator set shadow bit */
					video_renderline[x] = video_renderline[x] | 0x2000;
				}
				else
				{
					video_renderline[x] = spritedata | 0x4000;
					video_renderline[x] |= 0x10000; /* mark as sprite pixel */
				}
			}
		}
	}
}

/* This converts our render buffer to real screen colours */
static void render_videobuffer_to_screenbuffer(int scanline)
{
	const pen_t *pens = &Machine->pens[intf.pen_base];
	const pen_t *normal = pen_normal, *shadow = pen_shadow, *hilight = pen_hilight;
	UINT16 *lineptr;
	const int special_pal = MEGADRIVE_REG0_SPECIAL_PAL;
	const int shadow_highlight = MEGADRIVE_REG0C_SHADOW_HIGLIGHT;
	int p, x;

	if (scanline >= RENDER_HEIGHT)
		return;

	lineptr = &render_bitmap[scanline * RENDER_WIDTH];

	if (special_pal != pen_special_pal)
	{
		for (p = 0; p < 64; p++)
		{
			UINT16 clut = palette_lookup[p];
			if (!special_pal) /* 3 bit color mode, correct? */
				clut &= 0x49; /* (1 << 6) | (1 << 3) | (1 << 0); */

			pen_normal[p] = pens[clut];
			pen_shadow[p] = pens[0x200 | clut];
			pen_hilight[p] = pens[0x400 | clut];
		}
		pen_special_pal = special_pal;
	}

	if (!shadow_highlight && (!line_has_layers || !(line_has_sprites | line_has_highpri)))
	{
		for (x = 0; x < RENDER_WIDTH; x++)
			lineptr[x] = normal[video_renderline[x] & 0x3f];
		return;
	}

	if (!shadow_highlight && !line_has_sprites)
	{
		for (x = 0; x < RENDER_WIDTH; x++)
		{
			const UINT8 dat = highpri_renderline[x];
			lineptr[x] = normal[(dat ? dat : video_renderline[x]) & 0x3f];
		}
		return;
	}

	if (!shadow_highlight)
	{
		for (x = 0; x < RENDER_WIDTH; x++)
		{
			const UINT8 spr = sprite_renderline[x + 128];
			const UINT8 dat = highpri_renderline[x];
			UINT32 clut = video_renderline[x];

			if (spr | dat)
			{
				if (spr & 0x80)
					clut = spr;
				else if (dat)
					clut = dat;
				else if (spr & 0x40)
					clut = spr;
			}
			lineptr[x] = normal[clut & 0x3f];
		}
		return;
	}

	for (x = 0; x < RENDER_WIDTH; x++)
	{
		const UINT32 dat = video_renderline[x];
		const int clut = dat & 0x3f;

		/* Verify my handling.. I'm not sure all cases are correct */
		switch (dat & 0x1e000)
		{
			case 0x00000: /* low priority, no shadow sprite, no highlight = shadow */
			case 0x02000: /* low priority, shadow sprite, no highlight = shadow */
			case 0x06000: /* normal pri,   shadow sprite, no highlight = shadow? */
			case 0x10000: /* (sprite) low priority, no shadow sprite, no highlight = shadow */
			case 0x12000: /* (sprite) low priority, shadow sprite, no highlight = shadow */
			case 0x16000: /* (sprite) normal pri,   shadow sprite, no highlight = shadow? */
				lineptr[x] = shadow[clut];
				break;

			case 0x4000: /* normal pri, no shadow sprite, no highlight = normal; */
			case 0x8000: /* low pri, highlight sprite = normal; */
			case 0x14000: /* (sprite) normal pri, no shadow sprite, no highlight = normal; */
			case 0x18000: /* (sprite) low pri, highlight sprite = normal; */
				lineptr[x] = normal[clut];
				break;

			case 0x0c000: /* normal pri, highlight set = highlight? */
			case 0x1c000: /* (sprite) normal pri, highlight set = highlight? */
				lineptr[x] = hilight[clut];
				break;

			case 0x0a000: /* shadow set, highlight set - not possible */
			case 0x0e000: /* shadow set, highlight set, normal set, not possible */
			case 0x1a000: /* (sprite)shadow set, highlight set - not possible */
			case 0x1e000: /* (sprite)shadow set, highlight set, normal set, not possible */
			default:
				lineptr[x] = normal[mame_rand() & 0x3f];
				break;
		}
	}
}

static void render_scanline(int param)
{
	const int scanline = scanline_counter;

	if (scanline >= 0 && scanline < visible_scanlines)
	{
		render_spriteline_to_spritebuffer(scanline);
		render_videoline_to_videobuffer(scanline);
		render_videobuffer_to_screenbuffer(scanline);
	}
}


/******************************************************************************
	Line timing
******************************************************************************/

static void vdp_handle_scanline_callback(void)
{
/* Compensate for some rounding errors

       When the counter reaches 261 we should have reached the end of the frame, however due
       to rounding errors in the timer calculation we're not quite there.  Let's assume we are
       still in the previous scanline for now.
    */

	if (scanline_counter != (total_scanlines - 1))
	{
		scanline_counter++;
		/* TODO: arbitrary timing */
		timer_adjust(render_timer, TIME_IN_USEC(1), 0, 0);

		if (scanline_counter == irq6_scanline)
		{
			timer_adjust(irq6_on_timer, 32.0 * 4.0 / (double)MD_CLOCK, 0, 0);
			irq6_pending = 1;
			vblank_flag = 1;
		}

		/* TODO: V30 mode (PAL) runs the V counter up to 240 */
		if (scanline_counter <= 224)
		{
			irq4counter--;

			if (irq4counter == -1)
			{
				if (imode == 3) irq4counter = MEGADRIVE_REG0A_HINT_VALUE * 2;
				else irq4counter = MEGADRIVE_REG0A_HINT_VALUE;

				irq4_pending = 1;

				if (MEGADRIVE_REG0_IRQ4_ENABLE)
					timer_adjust(irq4_on_timer, 32.0 * 4.0 / (double)MD_CLOCK, 0, 0);
				else
					timer_adjust(irq4_on_timer, TIME_NEVER, 0, 0);
			}
		}
		else
		{
			if (imode == 3) irq4counter = MEGADRIVE_REG0A_HINT_VALUE * 2;
			else irq4counter = MEGADRIVE_REG0A_HINT_VALUE;
		}

		if (scanline_counter == z80irq_scanline)
			snd_irq(1);
		if (scanline_counter == z80irq_scanline + 1)
			snd_irq(0);
	}
	else /* pretend we're still on the same scanline to compensate for rounding errors */
	{
		scanline_counter = total_scanlines - 1;
	}
}

/* called at the start of each scanline */
static void megadriv_scanline_timer_callback(int param)
{
	vdp_handle_scanline_callback();

	timer_adjust(scanline_timer, scanline_period(), 0, 0);
}

static void configure_screen(void)
{
	struct rectangle visarea;

	visarea.min_x = 0;
	visarea.max_x = hres[get_hres()] - 1;
	visarea.min_y = 0;
	visarea.max_y = visible_scanlines - 1;

	screen_configure(342, total_scanlines, &visarea, screen_frame_period());
}

void sega315_5313_eof(void)
{
	vblank_flag = 0;
	/* Not here, breaks warlock */

	/* Set it to -1 here, so it becomes 0 when the first timer kicks in */
	scanline_counter = -1;
	sprite_collision = 0; /* ? when to reset this .. */
	imode = MEGADRIVE_REG0C_INTERLEAVE; /* can't change mid-frame.. */
	imode_odd_frame ^= 1;

	if (MEGADRIVE_REG01_240_LINE)
	{
		/* this is invalid in NTSC! */
		total_scanlines = base_total_scanlines;
		visible_scanlines = 240;
		irq6_scanline = 240;
		z80irq_scanline = 240;
	}
	else
	{
		total_scanlines = base_total_scanlines;
		visible_scanlines = 224;
		irq6_scanline = 224;
		z80irq_scanline = 224;
	}

	if (imode == 3)
	{
		total_scanlines <<= 1;
		visible_scanlines <<= 1;
		irq6_scanline <<= 1;
		z80irq_scanline <<= 1;
	}

	if (intf.set_visible_area)
		configure_screen();

	timer_adjust(scanline_timer, 0, 0, 0);
}

void sega315_5313_stop_scanline_timer(void)
{
	timer_adjust(scanline_timer, TIME_NEVER, 0, 0);
}


/******************************************************************************
	Start and reset
******************************************************************************/

int sega315_5313_start(const struct sega315_5313_interface *interface)
{
	/* non-linear (reference: http://gendev.spritesmind.net/forum/viewtopic.php?f=22&t=2188) */
	static const UINT8 level[15] = {0,29,52,70,87,101,116,130,144,158,172,187,206,228,255};
	int i;

	intf = *interface;

	for (i = 0; i < 512; i++)
	{
		const UINT8 r = (i & 0x0007) >> 0;
		const UINT8 g = (i & 0x0038) >> 3;
		const UINT8 b = (i & 0x01c0) >> 6;
		palette_set_color(intf.pen_base + i + (512 * 0), level[r << 1], level[g << 1], level[b << 1]); /* normal */
		palette_set_color(intf.pen_base + i + (512 * 1), level[r], level[g], level[b]); /* shadow */
		palette_set_color(intf.pen_base + i + (512 * 2), level[7 + r], level[7 + g], level[7 + b]); /* hilight */
	}

	render_bitmap = auto_malloc(RENDER_WIDTH * RENDER_HEIGHT * sizeof(UINT16));
	if (!render_bitmap)
		return 1;
	for (i = 0; i < RENDER_WIDTH * RENDER_HEIGHT; i++)
		render_bitmap[i] = Machine->pens[intf.pen_base];

	memset(vram, 0, sizeof(vram));
	memset(cram, 0, sizeof(cram));
	memset(vsram, 0, sizeof(vsram));
	memset(regs, 0, sizeof(regs));
	memset(internal_sprite_attribute_table, 0, sizeof(internal_sprite_attribute_table));
	memset(palette_lookup, 0, sizeof(palette_lookup));
	pen_special_pal = -1;

	base_total_scanlines = 262;
	vdp_pal = 0;
	total_scanlines = 262;
	visible_scanlines = 224;
	irq6_scanline = 224;
	z80irq_scanline = 226;

	scanline_timer = timer_alloc(megadriv_scanline_timer_callback);
	irq6_on_timer = timer_alloc(irq6_on_timer_callback);
	irq4_on_timer = timer_alloc(irq4_on_timer_callback);
	render_timer = timer_alloc(render_scanline);

	state_save_register_UINT16("sega315_5313", 0, "vram", vram, 0x8000);
	state_save_register_UINT16("sega315_5313", 0, "cram", cram, 0x40);
	state_save_register_UINT16("sega315_5313", 0, "vsram", vsram, 0x40);
	state_save_register_UINT16("sega315_5313", 0, "regs", regs, 0x20);
	state_save_register_UINT16("sega315_5313", 0, "sat", internal_sprite_attribute_table, 0x200);
	state_save_register_UINT16("sega315_5313", 0, "palette_lookup", palette_lookup, 0x40);
	state_save_register_func_postload(pens_postload);
	state_save_register_int("sega315_5313", 0, "command_pending", &command_pending);
	state_save_register_int("sega315_5313", 0, "command_part1", &command_part1);
	state_save_register_int("sega315_5313", 0, "command_part2", &command_part2);
	state_save_register_int("sega315_5313", 0, "vdp_code", &vdp_code);
	state_save_register_int("sega315_5313", 0, "vdp_address", &vdp_address);
	state_save_register_int("sega315_5313", 0, "vram_fill_pending", &vram_fill_pending);
	state_save_register_int("sega315_5313", 0, "vram_fill_length", &vram_fill_length);
	state_save_register_int("sega315_5313", 0, "irq4counter", &irq4counter);
	state_save_register_int("sega315_5313", 0, "imode_odd_frame", &imode_odd_frame);
	state_save_register_int("sega315_5313", 0, "sprite_collision", &sprite_collision);
	state_save_register_int("sega315_5313", 0, "imode", &imode);
	state_save_register_int("sega315_5313", 0, "irq6_pending", &irq6_pending);
	state_save_register_int("sega315_5313", 0, "irq4_pending", &irq4_pending);
	state_save_register_int("sega315_5313", 0, "visible_scanlines", &visible_scanlines);
	state_save_register_int("sega315_5313", 0, "irq6_scanline", &irq6_scanline);
	state_save_register_int("sega315_5313", 0, "z80irq_scanline", &z80irq_scanline);
	state_save_register_int("sega315_5313", 0, "scanline_counter", &scanline_counter);
	state_save_register_int("sega315_5313", 0, "vblank_flag", &vblank_flag);
	state_save_register_int("sega315_5313", 0, "total_scanlines", &total_scanlines);

	return 0;
}

void sega315_5313_reset(void)
{
	command_pending = 0;
	command_part1 = 0;
	command_part2 = 0;
	vdp_code = 0;
	vdp_address = 0;
	vram_fill_pending = 0;
	vram_fill_length = 0;
	irq4counter = -1;
	imode_odd_frame = 0;
	sprite_collision = 0;
	imode = 0;
	irq6_pending = 0;
	irq4_pending = 0;
	vblank_flag = 0;

	/* other stuff, are we sure we want to set some of these every reset?
	   it's called from machine_reset */
	total_scanlines = 262;
	visible_scanlines = 224;
	irq6_scanline = 224;
	z80irq_scanline = 226;

	timer_adjust(irq6_on_timer, TIME_NEVER, 0, 0);
	timer_adjust(irq4_on_timer, TIME_NEVER, 0, 0);
	timer_adjust(render_timer, TIME_NEVER, 0, 0);

	if (intf.set_visible_area)
		configure_screen();

	scanline_counter = -1;
	timer_adjust(scanline_timer, 0, 0, 0);
}


/******************************************************************************
	Access for the screen update
******************************************************************************/

int sega315_5313_get_reg(int regnum)
{
	return regs[regnum & 0x1f];
}

int sega315_5313_width(void)
{
	return hres[get_hres()];
}

int sega315_5313_visible_lines(void)
{
	return visible_scanlines;
}

const UINT16 *sega315_5313_line(int line)
{
	if (line < 0)
		line = 0;
	if (line >= RENDER_HEIGHT)
		line = RENDER_HEIGHT - 1;
	return &render_bitmap[line * RENDER_WIDTH];
}
