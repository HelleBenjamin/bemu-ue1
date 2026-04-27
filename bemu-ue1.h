/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (c) 2026 Benjamin Helle
*/
#ifndef BEMU_UE1_H
#define BEMU_UE1_H

#include <stdint.h>
#include <stdio.h>

/* Flag bits */
#define FLAGB_Z    1
#define FLAGB_F    2
#define FLAGB_JMP  3
#define FLAGB_RTN  4

typedef enum {
  CL1_RE, CL1_FE,
  CL2_RE, CL2_FE,
} clock_phase_t;

typedef struct {
  uint8_t ins, addr; /* instruction register, address*/
  uint8_t rr, cr, oen, ien; /* result reg, carry reg, output enable, input enable*/
  uint8_t flags;
  uint8_t ir, or, sr; /* input reg(RO), output reg(WO), scratch reg(RW)*/
  uint8_t wrt_pin; /* write pin */
  uint8_t alu_out; /* temporal alu output*/
  int skip; /* skip next instruction*/
  int clk_phase;
  int halt, quit; /* halt and quit flags*/
  int update_mask; /* update bitmask at the phase CL2_FE, bits: 0:RR, 1:CR*/
} ue1_t; /* The whole UE1 system, not only the cpu*/

typedef struct {
  uint8_t* data;
  FILE* file;
  uint32_t pos;
  long len;
} tape_t;

void ue1_reset(ue1_t *ue1, tape_t *tape);
void ue1_tick(ue1_t *ue1, int phase, tape_t *tape);
void ue1_cycle(ue1_t *ue1, tape_t *tape);
void update_ui(ue1_t *ue1, tape_t *tape);

#endif