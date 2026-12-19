/*************************************************************************

	Sega 315-5313 VDP of the Mega Drive based boards (mode 5), as
	315_5313.cpp in MAME 0.289

**************************************************************************/

#ifndef SEGA315_5313_H
#define SEGA315_5313_H

#define SEGA315_5313_PENS		(512 * 3)

struct sega315_5313_interface
{
	int		pen_base;
	int		set_visible_area;
	void	(*lv6_irq)(int state);
	void	(*lv4_irq)(int state);
	void	(*snd_irq)(int state);
};

int sega315_5313_start(const struct sega315_5313_interface *intf);
void sega315_5313_reset(void);
void sega315_5313_eof(void);
void sega315_5313_stop_scanline_timer(void);
void sega315_5313_irq_ack(void);

READ16_HANDLER( sega315_5313_r );
WRITE16_HANDLER( sega315_5313_w );

int sega315_5313_get_reg(int regnum);
int sega315_5313_width(void);
int sega315_5313_visible_lines(void);
const UINT16 *sega315_5313_line(int line);

#endif
