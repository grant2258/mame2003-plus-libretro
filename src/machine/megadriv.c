/***************************************************************************

	Sega Mega Drive (Genesis) based boards

	The Mega Drive part shared by the Mega-Tech, Mega Play, bootleg, Genie /
	Y-BOX and Sun Mixing boards, as megadriv.cpp in MAME 0.289: the 68000
	interrupts from the VDP, the sound Z80 and its bus, the Mega Drive I/O
	and the machine drivers. The VDP is in vidhrdw/315_5313.c.

***************************************************************************/

#include "driver.h"
#include "cpu/m68000/m68000.h"
#include "state.h"
#include "megadriv.h"

/* the interrupt lines of the VDP: V-INT (level 6) and H-INT (level 4) */
static int md_vint_line;
static int md_hint_line;
static int md_nmi_line;
static int md_in_irq_ack;

/* the sound Z80 */
static int z80_is_reset;
static int z80_has_bus;
static UINT32 z80_bank_addr;
data16_t *genesis_68k_ram;
unsigned char *genesis_z80_ram;

/******************************************************************************
	Interrupt handling
******************************************************************************/

static int md_irq_level(void)
{
	if (md_nmi_line) return 7;
	if (md_vint_line) return 6;
	if (md_hint_line) return 4;
	return 0;
}

static void md_update_irq(void)
{
	int level = md_irq_level();

	if (level)
		cpunum_set_input_line(0, level, ASSERT_LINE);
	else
		cpunum_set_input_line(0, 7, CLEAR_LINE);
}

/* this comes from the vdp, and is connected to 68k irq level 6 (IPL2, main vbl interrupt) */
static void md_vdp_vint(int state)
{
	md_vint_line = state;
	if (!md_in_irq_ack)
		md_update_irq();
}

/* this comes from the vdp, and is connected to 68k irq level 4 (IPL1, raster interrupt) */
static void md_vdp_hint(int state)
{
	md_hint_line = state;
	if (!md_in_irq_ack)
		md_update_irq();
}

void megadriv_set_nmi(int state)
{
	md_nmi_line = state;
	if (!md_in_irq_ack)
		md_update_irq();
}

/* this comes from the VDP on lines 224 (on) 225 (off) and is connected to the z80 irq 0 */
static void md_vdp_snd_irq(int state)
{
	cpunum_set_input_line(1, 0, state ? ASSERT_LINE : CLEAR_LINE);
}

static int md_irq_ack_callback(int irqline)
{
	int level;

	if (irqline == 7)
		return MC68000_INT_ACK_AUTOVECTOR;

	if (irqline == 4 || irqline == 6)
	{
		md_in_irq_ack = 1;
		sega315_5313_irq_ack();
		md_in_irq_ack = 0;
	}

	/* drop the line now (an immediate clear cannot re-enter the CPU core),
	   then re-assert whatever is still pending */
	level = md_irq_level();
	activecpu_set_input_line(7, INTERNAL_CLEAR_LINE);
	if (level)
		cpunum_set_input_line(0, level, ASSERT_LINE);

	return MC68000_INT_ACK_AUTOVECTOR;
}


/******************************************************************************
	The sound Z80 and its bus
******************************************************************************/

static void megadriv_z80_bank_w(UINT16 data)
{
	z80_bank_addr = ((z80_bank_addr >> 1) | (data << 23)) & 0xff8000;
}

static void megadriv_z80_run_state(int param)
{
	/* Is the z80 RESET line pulled? */
	if (z80_is_reset)
	{
		cpunum_set_input_line(1, INPUT_LINE_RESET, ASSERT_LINE);
		YM2612_sh_reset();
	}
	else
	{
		cpunum_set_input_line(1, INPUT_LINE_RESET, CLEAR_LINE);

		/* Check if z80 has the bus */
		cpunum_set_input_line(1, INPUT_LINE_HALT, z80_has_bus ? CLEAR_LINE : ASSERT_LINE);
	}
}

/*
 * ddragon, beast, superoff, and timekill have buggy sound programs.
 * They request the bus, then have a loop which waits for the bus
 * to be unavailable, checking for a 0 value due to bad coding.  The real hardware
 * appears to return bits of the next instruction in the unused bits, thus meaning
 * the value is never zero.  Time Killers is the most fussy, and doesn't like the
 * read_next_instruction function from system16, so I just return a random value
 * in the unused bits
 */
READ16_HANDLER( genesis_ctrl_r )
{
	UINT16 nextvalue = mame_rand();

	if (offset != 0x80)
		return 0;

	/* Check if the 68k has the z80 bus */
	if (!ACCESSING_LSB) /* byte (MSB) access */
	{
		if (z80_has_bus || z80_is_reset) return nextvalue | 0x0100;
		return nextvalue & 0xfeff;
	}
	else if (!ACCESSING_MSB) /* is this valid? */
	{
		if (z80_has_bus || z80_is_reset) return 0x0001;
		return 0x0000;
	}
	else
	{
		if (z80_has_bus || z80_is_reset) return nextvalue | 0x0100;
		return nextvalue & 0xfeff;
	}
}

WRITE16_HANDLER( genesis_ctrl_w )
{
	int bit;

	if (offset != 0x80 && offset != 0x100)
		return;

	if (!ACCESSING_MSB) /* LSB access */
		bit = data & 0x0001;
	else
		bit = data & 0x0100;

	if (offset == 0x80)
	{
		/* Request the Z80 bus, allows 68k to read/write Z80 address space */
		z80_has_bus = bit ? 0 : 1;

		/* If the z80 is running, sync the z80 execution state */
		if (!z80_is_reset)
			timer_set(TIME_NOW, 0, megadriv_z80_run_state);
	}
	else
	{
		z80_is_reset = bit ? 0 : 1;
		timer_set(TIME_NOW, 0, megadriv_z80_run_state);
	}
}

int genesis_68k_has_z80_bus(void)
{
	return (z80_has_bus == 0) && (z80_is_reset == 0);
}

READ16_HANDLER( genesis_68k_to_z80_r )
{
	offset &= 0x7fff;

	/* Shared Ram */
	if (offset < 0x1000)
	{
		if (genesis_68k_has_z80_bus())
			return genesis_z80_ram[(offset << 1) + 1] | (genesis_z80_ram[offset << 1] << 8);
		return mame_rand();
	}

	/* YM2612 */
	if (offset == 0x2000 || offset == 0x2001)
	{
		if (!genesis_68k_has_z80_bus())
			return 0;
		if (offset == 0x2000)
			return (YM2612_status_port_0_A_r(0) << 8) | YM2612_read_port_0_r(0);
		return YM2612_status_port_0_B_r(0) << 8;
	}

	return 0x0000;
}

WRITE16_HANDLER( genesis_68k_to_z80_w )
{
	offset &= 0x7fff;

	/* Shared Ram */
	if (offset < 0x2000)
	{
		if (genesis_68k_has_z80_bus())
		{
			offset &= 0x0fff;
			if (!ACCESSING_LSB) /* byte (MSB) access */
				genesis_z80_ram[(offset << 1)] = (data & 0xff00) >> 8;
			else if (!ACCESSING_MSB)
				genesis_z80_ram[(offset << 1) + 1] = (data & 0x00ff);
			else
				/* for WORD access only the MSB is used, LSB is ignored */
				genesis_z80_ram[(offset << 1)] = (data & 0xff00) >> 8;
		}
		return;
	}

	/* YM2612 */
	if (offset == 0x2000 || offset == 0x2001)
	{
		if (!genesis_68k_has_z80_bus())
			return;
		if (offset == 0x2000)
		{
			if (ACCESSING_MSB) YM2612_control_port_0_A_w(0, (data >> 8) & 0xff);
			if (ACCESSING_LSB) YM2612_data_port_0_A_w(0, data & 0xff);
		}
		else
		{
			if (ACCESSING_MSB) YM2612_control_port_0_B_w(0, (data >> 8) & 0xff);
			if (ACCESSING_LSB) YM2612_data_port_0_B_w(0, data & 0xff);
		}
		return;
	}

	/* Bank Register */
	if (offset == 0x3000)
		megadriv_z80_bank_w(data & 0x01);
}

/* handle writes to the SN764896 */
WRITE16_HANDLER( sn76489_w )
{
	/* only works if we're accessing the low byte */
	if (ACCESSING_LSB)
		SN76496_0_w(0, data & 0xff);
}

/* Gen I/O */

/*
cgfm info

$A10001 Version
$A10003 Port A data
$A10005 Port B data
$A10007 Port C data
$A10009 Port A control
$A1000B Port B control
$A1000D Port C control
$A1000F Port A TxData
$A10011 Port A RxData
$A10013 Port A serial control
$A10015 Port B TxData
$A10017 Port B RxData
$A10019 Port B serial control
$A1001B Port C TxData
$A1001D Port C RxData
$A1001F Port C serial control

*/

data16_t *genesis_io_ram;

WRITE16_HANDLER ( genesis_io_w )
{
/*	log_cb(RETRO_LOG_DEBUG, LOGPRE "write io offset :%02x data %04x PC: 0x%06x\n",offset,data,activecpu_get_previouspc()); */

	switch (offset)
	{
		case 0x00:
		/*??*/
		break;

		case 0x01:/* port A data */
		genesis_io_ram[offset] = (data & (genesis_io_ram[0x04])) | (genesis_io_ram[offset] & ~(genesis_io_ram[0x04]));
		break;

		case 0x02: /* port B data */
		genesis_io_ram[offset] = (data & (genesis_io_ram[0x05])) | (genesis_io_ram[offset] & ~(genesis_io_ram[0x05]));
		break;

		case 0x03: /* port C data */
		genesis_io_ram[offset] = (data & (genesis_io_ram[0x06])) | (genesis_io_ram[offset] & ~(genesis_io_ram[0x06]));
		break;

		case 0x04: /* port A control */
		genesis_io_ram[offset] = data;
		break;

		case 0x05: /* port B control */
		genesis_io_ram[offset] = data;
		break;

		case 0x06: /* port C control */
		genesis_io_ram[offset] = data;
		break;

		case 0x07: /* port A TxData */
		genesis_io_ram[offset] = data;
		break;

		default:
		genesis_io_ram[offset] = data;
	}

}

READ16_HANDLER ( genesis_68000_io_r )
{
	int paddata,p;
	int inlines, outlines;

/*printf("I/O read .. offset %02x data %02x\n",offset,genesis_io_ram[offset]); */

	switch (offset)
	{
		case 0x00: /* version register */
			return genesis_io_ram[offset];
		case 0x01:
/*			printf("I/O Data A read \n"); */

/*
                When TH=0          When TH=1
    D6 : (TH)   0                  1
    D5 : (TR)   Start button       Button C
    D4 : (TL)   Button A           Button B
    D3 : (D3)   0                  D-pad Right
    D2 : (D2)   0                  D-pad Left
    D1 : (D1)   D-pad Down         D-pad Down
    D0 : (D0)   D-pad Up           D-pad Up

*/

			/* process pad input for std 3 button pad */


			p = readinputport(0);
			if (genesis_io_ram[offset]&0x40)
			{
				paddata = ((p&0x0f)>>0) | ((p&0xc0)>>2) | 0x40;
			}
			else
			{
				paddata = ((p&0x03)>>0) | ((p&0x30)>>0) | 0x00;
			}

			inlines = (genesis_io_ram[0x04]^0xff)&0x7f;
			outlines = (genesis_io_ram[0x04] | 0x80);

/*			printf ("ioram %02x inlines %02x paddata %02x outlines %02x othdata %02x\n",genesis_io_ram[0x04], inlines, paddata, outlines, genesis_io_ram[0x01]); */



			p = (paddata & inlines) | (genesis_io_ram[0x01] & outlines);

			return p | p << 8;


			return genesis_io_ram[offset];
		case 0x02:
/*			printf("I/O Data B read \n"); */

			p = readinputport(1);
			if (genesis_io_ram[offset]&0x40)
			{
				paddata = ((p&0x0f)>>0) | ((p&0xc0)>>2) | 0x40;
			}
			else
			{
				paddata = ((p&0x03)>>0) | ((p&0x30)>>0) | 0x00;
			}

			inlines = (genesis_io_ram[0x05]^0xff)&0x7f;
			outlines = (genesis_io_ram[0x05] | 0x80);


			p = (paddata & inlines) | (genesis_io_ram[0x02] & outlines);

			return p | p <<8;

		case 0x03:
/*			printf("I/O Data C read \n"); */
			return genesis_io_ram[offset];

		case 0x04:
		case 0x05:
		case 0x06:
		case 0x07:
		case 0x08:
		case 0x09:
		case 0x0a:
		case 0x0b:
		case 0x0c:
		case 0x0d:
		case 0x0e:
		case 0x0f:
		default:
			printf("Unhandled I/O read \n");
			return genesis_io_ram[offset];

	}

	return genesis_io_ram[offset];

/*
   D7 : Console is 1= Export (USA, Europe, etc.) 0= Domestic (Japan)
    D6 : Video type is 1= PAL, 0= NTSC
    D5 : Sega CD unit is 1= not present, 0= connected.
    D4 : Unused (always returns zero)
    D3 : Bit 3 of version number
    D2 : Bit 2 of version number
    D1 : Bit 1 of version number
    D0 : Bit 0 of version number
    */


/*	return 0x30; */
/*	return mame_rand(); */
/*	return 0xff; */
}

/*

 The I/O chip is mapped to $A10000-$A1001F in the 68000/VDP/Z80 banked address space.
 It is normally read and written in byte units at odd addresses. The chip gets /LWR only,
 so writing to even addresses has no effect. Reading even addresses returns the same data
 ou'd get from an odd address. If a word-sized write is done, the LSB is sent to the I/O chip
 and the MSB is ignored.

 */

/*

$A10001  	Version
$A10003 	Port A data
$A10005 	Port B data
$A10007 	Port C data
$A10009 	Port A control
$A1000B 	Port B control
$A1000D 	Port C control
$A1000F 	Port A TxData
$A10011 	Port A RxData
$A10013 	Port A serial control
$A10015 	Port B TxData
$A10017 	Port B RxData
$A10019 	Port B serial control
$A1001B 	Port C TxData
$A1001D 	Port C RxData
$A1001F 	Port C serial contro

*/

WRITE16_HANDLER ( genesis_68000_io_w )
{

/*	printf("I/O write offset %02x data %04x\n",offset,data); */

	switch (offset)
	{
		case 0x00:  /* Version (read only?) */
			printf("attempted write to version register?!\n");
			break;
		case 0x01: /* Port A data */
/*			printf("write to data port A with control register A %02x step1 %02x step2 %02x\n", genesis_io_ram[0x04], (genesis_io_ram[0x01] & !((genesis_io_ram[0x04]&0x7f)|0x80)),  (data & ((genesis_io_ram[0x04]&0x7f)|0x80))   ); */
			genesis_io_ram[0x01] = (genesis_io_ram[0x01] & ((genesis_io_ram[0x04]^0xff)|0x80)) | (data & ((genesis_io_ram[0x04]&0x7f)|0x80));
			break;
		case 0x02: /* Port B data */
/*			printf("write to data port B with control register B %02x\n", genesis_io_ram[0x05]); */
			genesis_io_ram[0x02] = (genesis_io_ram[0x02] & ((genesis_io_ram[0x05]^0xff)|0x80)) | (data & ((genesis_io_ram[0x05]&0x7f)|0x80));
			break;
		case 0x03: /* Port C data */
/*			printf("write to data port C with control register C %02x\n", genesis_io_ram[0x06]); */
			genesis_io_ram[0x03] = (genesis_io_ram[0x03] & ((genesis_io_ram[0x06]^0xff)|0x80)) | (data & ((genesis_io_ram[0x06]&0x7f)|0x80));
			break;
		case 0x04: /* Port A control */
			genesis_io_ram[offset]=data;
			break;
		case 0x05: /* Port B control */
			genesis_io_ram[offset]=data;
			break;
		case 0x06: /* Port C control */
			genesis_io_ram[offset]=data;
			break;

		/* unhandled */
		case 0x07:
		case 0x08:
		case 0x09:
		case 0x0a:
		case 0x0b:
		case 0x0c:
		case 0x0d:
		case 0x0e:
		case 0x0f:
		default:
			genesis_io_ram[offset]=data;
			printf("unhandled IO write (offset %02x data %02x)\n",offset,data);
			break;
	}
}

/* Z80 Sound Hardware */

READ8_HANDLER ( genesis_z80_r )
{
	offset += 0x4000;

	/* YM2612 */
	if ((offset >= 0x4000) && (offset <= 0x5fff))
	{
		switch (offset & 3)
		{
		case 0: return YM2612_status_port_0_A_r(0);
		case 1: return YM2612_read_port_0_r(0);
		case 2: return YM2612_status_port_0_B_r(0);
		case 3: return 0;
		}
	}

	/* Unused / Illegal */
	if ((offset >= 0x6100) && (offset <= 0x7eff))
		return 0xff;

	/* VDP */
	if ((offset >= 0x7f00) && (offset <= 0x7fff))
	{
		int shift = ((~offset & 1) << 3);

		offset &= 0xff;
		switch (offset & ~1)
		{
			case 0x04: /* ctrl_port_r */
			case 0x06:
			case 0x08: /* H/V counter */
			case 0x0a:
			case 0x0c:
			case 0x0e:
				return (sega315_5313_r(offset >> 1, 0) >> shift) & 0xff;
		}
		return mame_rand();
	}

	return 0x00;
}

WRITE8_HANDLER ( genesis_z80_w )
{
	offset += 0x4000;

	/* YM2612 */
	if ((offset >= 0x4000) && (offset <= 0x5fff))
	{
		switch (offset & 3)
		{
		case 0: YM2612_control_port_0_A_w	(0,	data);
			break;
		case 1: YM2612_data_port_0_A_w		(0, data);
			break;
		case 2: YM2612_control_port_0_B_w	(0,	data);
			break;
		case 3: YM2612_data_port_0_B_w		(0,	data);
			break;
		}
	}

	/* Bank Register */
	if ((offset >= 0x6000) && (offset <= 0x60ff))
		megadriv_z80_bank_w(data & 0x01);

	/* VDP */
	if ((offset >= 0x7f00) && (offset <= 0x7fff))
	{
		offset &= 0xff;

		switch (offset)
		{
			case 0x11:
			case 0x13:
			case 0x15:
			case 0x17:
				SN76496_0_w(0, data & 0xff);
				break;
		}
	}
}

/* just directly access the 68k space, this makes it easier to deal with
   add-on hardware which changes the cpu mapping like the 32x and SegaCD.
   - we might need to add exceptions for example, z80 reading / writing the
     z80 area of the 68k if games misbehave */
READ8_HANDLER ( genesis_z80_bank_r )
{
	data8_t ret;

	cpuintrf_push_context(0);
	ret = program_read_byte_16be(z80_bank_addr + offset);
	cpuintrf_pop_context();
	return ret;
}

WRITE8_HANDLER ( genesis_z80_bank_w )
{
	cpuintrf_push_context(0);
	program_write_byte_16be(z80_bank_addr + offset, data);
	cpuintrf_pop_context();
}


static ADDRESS_MAP_START( genesis_z80_map, ADDRESS_SPACE_PROGRAM, 8 )
	AM_RANGE(0x0000, 0x1fff) AM_MIRROR(0x2000) AM_RAM AM_BASE(&genesis_z80_ram)	/* RAM can be accessed by the 68k */
 	AM_RANGE(0x4000, 0x7fff) AM_READWRITE(genesis_z80_r, genesis_z80_w)
	AM_RANGE(0x8000, 0xffff) AM_READWRITE(genesis_z80_bank_r, genesis_z80_bank_w)
ADDRESS_MAP_END


/******************************************************************************
	Sound interfaces
******************************************************************************/

struct YM2612interface gen_ym3438_intf =
{
	1,								/* One chip */
	MD_MASTER_CLOCK/7,				/* Clock: 7.67 MHz */
	{ YM3012_VOL(50,MIXER_PAN_CENTER,50,MIXER_PAN_CENTER) },	/* Volume */
	{ 0 },							/* port I/O */
	{ 0 },							/* port I/O */
	{ 0 },							/* port I/O */
	{ 0 },							/* port I/O */
	/* no IRQ: the YM3438 interrupt line isn't connected on the Mega Drive */
};

static struct SN76496interface sn76489_intf =
{
	1,								/* One chip */
	{ MD_MASTER_CLOCK/15 },			/* Clock: 3.58 MHz */
	{ 50 }							/* Volume */
};


/******************************************************************************
	Video
******************************************************************************/

int megadriv_vdp_start(int pen_base, int set_visible_area)
{
	struct sega315_5313_interface intf;

	intf.pen_base = pen_base;
	intf.set_visible_area = set_visible_area;
	intf.lv6_irq = md_vdp_vint;
	intf.lv4_irq = md_vdp_hint;
	intf.snd_irq = md_vdp_snd_irq;
	return sega315_5313_start(&intf);
}

VIDEO_START( megadriv )
{
	return megadriv_vdp_start(0, 1);
}

/* the VDP starts its frame at the VBLANK of the screen */
VIDEO_EOF( megadriv )
{
	sega315_5313_eof();
}

/* Copy our screen buffer here */
VIDEO_UPDATE( megadriv )
{
	const int max_x = (cliprect->max_x < 320) ? cliprect->max_x : 319;
	int y;

	if (max_x < cliprect->min_x)
		return;

	for (y = cliprect->min_y; y <= cliprect->max_y; y++)
	{
		const UINT16 *src = sega315_5313_line(y);
		UINT16 *dest = (UINT16 *)bitmap->line[y];

		memcpy(&dest[cliprect->min_x], &src[cliprect->min_x], (max_x - cliprect->min_x + 1) * sizeof(UINT16));
	}
}


/******************************************************************************
	Machine init
******************************************************************************/

static void genesis_state_register(void);

MACHINE_INIT( genesis )
{
	/* the Mega Drive, Mega-Tech and Mega Play state (repeated registrations are ignored) */
	genesis_state_register();

	md_vint_line = md_hint_line = md_nmi_line = 0;
	md_in_irq_ack = 0;
	cpu_set_irq_callback(0, md_irq_ack_callback);

	/* default state of z80 = reset, with bus */
	z80_is_reset = 1;
	z80_has_bus = 1;
	z80_bank_addr = 0;
	megadriv_z80_run_state(0);

	sega315_5313_reset();

	if (genesis_68k_ram)
		memset(genesis_68k_ram, 0x00, 0x10000);
}


/******************************************************************************
	Machine drivers
******************************************************************************/

MACHINE_DRIVER_START( genesis_base )
	/*basic machine hardware */
	MDRV_CPU_ADD_TAG("main", M68000, MD_MASTER_CLOCK / 7)
	/* each board sets its own memory map */
	/* IRQs are handled via the timers */

	MDRV_CPU_ADD_TAG("sound", Z80, MD_MASTER_CLOCK / 15)
	MDRV_CPU_PROGRAM_MAP(genesis_z80_map, 0)
	/* IRQ handled via the timers */

	MDRV_SCREEN_RAW_PARAMS(MD_MASTER_CLOCK / 5, 342, 0, 320, 524, 0, 224)

	MDRV_MACHINE_INIT(genesis)

	/* video hardware */
	MDRV_VIDEO_ATTRIBUTES(VIDEO_TYPE_RASTER)
	MDRV_PALETTE_LENGTH(SEGA315_5313_PENS)

	MDRV_VIDEO_START(megadriv)
	MDRV_VIDEO_EOF(megadriv)
	MDRV_VIDEO_UPDATE(megadriv)

	/* sound hardware */
	MDRV_SOUND_ADD(YM2612, gen_ym3438_intf )
MACHINE_DRIVER_END


MACHINE_DRIVER_START( genesis )

	MDRV_IMPORT_FROM( genesis_base )
	MDRV_SOUND_ADD(SN76496, sn76489_intf)

MACHINE_DRIVER_END


/******************************************************************************
	Save states of the Mega Drive based boards: the interrupts, the Z80 RAM
	and bus state, so that a state loaded in a new instance (netplay,
	RunAhead with a second instance) continues exactly as the one that
	saved it
******************************************************************************/

static void genesis_state_register(void)
{
	state_save_register_int   ("genesis", 0, "vint_line", &md_vint_line);
	state_save_register_int   ("genesis", 0, "hint_line", &md_hint_line);
	state_save_register_int   ("genesis", 0, "z80_is_reset", &z80_is_reset);
	state_save_register_int   ("genesis", 0, "z80_has_bus", &z80_has_bus);
	state_save_register_UINT32("genesis", 0, "z80_bank_addr", &z80_bank_addr, 1);
	if (genesis_z80_ram)
		state_save_register_UINT8("genesis", 0, "z80_ram", genesis_z80_ram, 0x2000);
}
