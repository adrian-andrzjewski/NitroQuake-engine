/* SPDX-License-Identifier: GPL-2.0-or-later; host test declarations only. */
unsigned long _farpeekl(unsigned short selector, unsigned long offset);
void _farpokel(unsigned short selector, unsigned long offset, unsigned long value);
void _farsetsel(unsigned short selector);
void _farnspokel(unsigned long offset, unsigned long value);
