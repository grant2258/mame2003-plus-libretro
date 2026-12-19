/*************************************************************************

	Sega Mega Drive (Genesis) based boards

	Shared by Mega-Tech, Mega Play, the Mega Drive bootlegs, Genie / Y-BOX
	and Sun Mixing.

**************************************************************************/

#ifndef MEGADRIV_H
#define MEGADRIV_H

#include "vidhrdw/315_5313.h"

#define MD_MASTER_CLOCK		53693175

/*----------- defined in machine/megadriv.c -----------*/

extern data16_t *genesis_68k_ram;
extern unsigned char *genesis_z80_ram;
extern data16_t *genesis_io_ram;

MACHINE_DRIVER_EXTERN( genesis_base );
MACHINE_DRIVER_EXTERN( genesis );		/* genesis_base and the PSG */
MACHINE_INIT( genesis );

int megadriv_vdp_start(int pen_base, int set_visible_area);
VIDEO_START( megadriv );
VIDEO_EOF( megadriv );
VIDEO_UPDATE( megadriv );

int genesis_68k_has_z80_bus(void);
void megadriv_set_nmi(int state);
READ16_HANDLER( genesis_68k_to_z80_r );
WRITE16_HANDLER( genesis_68k_to_z80_w );
READ16_HANDLER( genesis_68000_io_r );
WRITE16_HANDLER( genesis_68000_io_w );
READ16_HANDLER( genesis_ctrl_r );
WRITE16_HANDLER( genesis_ctrl_w );
WRITE16_HANDLER( genesis_io_w );
WRITE16_HANDLER( sn76489_w );
READ8_HANDLER( genesis_z80_r );
WRITE8_HANDLER( genesis_z80_w );
READ8_HANDLER( genesis_z80_bank_r );
WRITE8_HANDLER( genesis_z80_bank_w );

extern struct YM2612interface gen_ym3438_intf;

/*----------- defined in drivers/megatech.c -----------*/

/* the Master System VDP of the Mega-Tech and Mega Play BIOS */
READ8_HANDLER( megatech_bios_port_be_bf_r );
WRITE8_HANDLER( megatech_bios_port_be_bf_w );
extern struct SN76496interface megatech_sn76489_intf;

/* the two Mega Drive pads */
#define GENESIS_PORTS \
	PORT_START \
 \
	PORT_START	/* Player 1 Controls - part 1 */ \
	PORT_BIT(  0x01, IP_ACTIVE_LOW, IPT_JOYSTICK_UP ) \
	PORT_BIT(  0x02, IP_ACTIVE_LOW, IPT_JOYSTICK_DOWN ) \
	PORT_BIT(  0x04, IP_ACTIVE_LOW, IPT_JOYSTICK_LEFT ) \
	PORT_BIT(  0x08, IP_ACTIVE_LOW, IPT_JOYSTICK_RIGHT ) \
	PORT_BIT(  0x10, IP_ACTIVE_LOW, IPT_BUTTON2 ) \
	PORT_BIT(  0x20, IP_ACTIVE_LOW, IPT_BUTTON3 ) \
	PORT_BIT(  0x40, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x80, IP_ACTIVE_LOW, IPT_UNUSED ) \
 \
	PORT_START	/* Player 1 Controls - part 2 */ \
	PORT_BIT(  0x01, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x02, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x04, IP_ACTIVE_HIGH, IPT_UNUSED ) \
	PORT_BIT(  0x08, IP_ACTIVE_HIGH, IPT_UNUSED ) \
	PORT_BIT(  0x10, IP_ACTIVE_LOW, IPT_BUTTON1 ) \
	PORT_BIT(  0x20, IP_ACTIVE_LOW, IPT_START1 ) \
	PORT_BIT(  0x40, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x80, IP_ACTIVE_LOW, IPT_UNUSED ) \
 \
	PORT_START	/* Player 2 Controls - part 1 */ \
	PORT_BIT(  0x01, IP_ACTIVE_LOW, IPT_JOYSTICK_UP | IPF_PLAYER2 ) \
	PORT_BIT(  0x02, IP_ACTIVE_LOW, IPT_JOYSTICK_DOWN  | IPF_PLAYER2 ) \
	PORT_BIT(  0x04, IP_ACTIVE_LOW, IPT_JOYSTICK_LEFT | IPF_PLAYER2 ) \
	PORT_BIT(  0x08, IP_ACTIVE_LOW, IPT_JOYSTICK_RIGHT | IPF_PLAYER2  ) \
	PORT_BIT(  0x10, IP_ACTIVE_LOW, IPT_BUTTON2 | IPF_PLAYER2 ) \
	PORT_BIT(  0x20, IP_ACTIVE_LOW, IPT_BUTTON3 | IPF_PLAYER2 ) \
	PORT_BIT(  0x40, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x80, IP_ACTIVE_LOW, IPT_UNUSED ) \
 \
	PORT_START	/* Player 2 Controls - part 2 */ \
	PORT_BIT(  0x01, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x02, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x04, IP_ACTIVE_HIGH, IPT_UNUSED ) \
	PORT_BIT(  0x08, IP_ACTIVE_HIGH, IPT_UNUSED ) \
	PORT_BIT(  0x10, IP_ACTIVE_LOW, IPT_BUTTON1 | IPF_PLAYER2 ) \
	PORT_BIT(  0x20, IP_ACTIVE_LOW, IPT_START2 ) \
	PORT_BIT(  0x40, IP_ACTIVE_LOW, IPT_UNUSED ) \
	PORT_BIT(  0x80, IP_ACTIVE_LOW, IPT_UNUSED ) \

#endif
