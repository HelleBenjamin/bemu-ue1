/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (c) 2026 Benjamin Helle
*/

#include "bemu-ue1.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>

struct timespec cycles_time;
int target_speed = 100; /* default to 100 hz*/
long frame_ns;

void ue1_reset(ue1_t *ue1, tape_t *tape) {
  memset(ue1, 0, sizeof(ue1_t));
  tape->pos = 0;
}

/* used for disassembler*/
char *ins[] = {
  "NOP0", "LD", "ADD", "SUB", "ONE", "NAND", "OR", "XOR", "STO", "STOC", "IEN", "OEN", "IOC", "RTN", "SKZ", "NOPF"
};

char *addrs[] = {
  "SR0", "SR1", "SR2", "SR3", "SR4", "SR5", "SR6", "SR7",
  "RR/OR0", "IR1/OR1", "IR2/OR2", "IR3/OR3", "IR4/OR4", "IR5/OR5", "IR6/OR6", "IR7/OR7"
};

/* bit helper functions */
static inline uint8_t get_bit(uint8_t byte, int pos) { return (byte >> pos) & 1U; }
static inline void set_bit(uint8_t *byte, int pos) { *byte |= 1U << pos; }
static inline void toggle_bit(uint8_t *byte, int pos) { *byte ^= 1U << pos; }

void ue1_tick(ue1_t *ue1, int phase, tape_t *tape) { /* tick a clock phase */
  /* address layout
   * 0x00-0x07: scratch reg
   * 0x08-0x0F: input/output reg
   * 0x08: Read is RR, not inp0!
  */

  /* read address decoding*/

  /* debug function below*/
  /*printf("Target bit: %02x, Target wreg: %02x, Target rreg: %02x\n", target_bit, target_wreg, target_rreg);*/
  switch (phase) {
    case CL1_FE: {
      /* Fetch and latch the instruction */
      ue1->flags = 0; /* Clear all flags */
      ue1->ins = (tape->data[tape->pos] >> 4) & 0x0F;
      ue1->addr = tape->data[tape->pos] & 0x0F;
      tape->pos++;
      if (tape->pos >= tape->len) tape->pos = 0; /* loop tape, like a real ue1 */
      break;
    }
    case CL2_RE: {
      /* Execute or store into memory */
      if (ue1->skip) break;
      uint8_t read_val;
      if (ue1->addr == 0x08) read_val = ue1->rr; /* special case: RR, not IR0 */
      else if (ue1->addr >= 0x09) read_val = (ue1->ir >> (ue1->addr & 0x07)) & 1; /* IR1-IR7 */
      else read_val = (ue1->sr >> (ue1->addr & 0x07)) & 1; /* SR0-SR7 */

      /* write address decoding */
      uint8_t wrt_bit = (ue1->addr & 0x07);
      uint8_t wrt_target = (ue1->addr & 0x08) ? 1 : 0; /* 1: OR, 0: SR*/

      switch (ue1->ins) {
        case 0x00: {
          /* NOP0*/
          set_bit(&ue1->flags, FLAGB_Z);
          ue1->update_mask = 0; /* no change */
          break;
        }
        case 0x01: {
          /* LD */
          ue1->alu_out = (read_val & (ue1->ien ? 1 : 0));
          ue1->update_mask = 1; /* update only RR*/
          break;
        }
        case 0x02: {
          /* ADD */
          ue1->alu_out = ue1->rr + (read_val & (ue1->ien ? 1 : 0)&1) + (ue1->cr ? 1 : 0);
          ue1->update_mask = 3; /* update RR and CR */
          break;
        }
        case 0x03: {
          /* SUB */
          ue1->alu_out = ue1->rr + (~(read_val & (ue1->ien ? 1 : 0))&1) + (ue1->cr ? 1 : 0);
          ue1->update_mask = 3;
          break;
        }
        case 0x04: {
          /* ONE */
          ue1->alu_out = 1;
          ue1->update_mask = 3;
          break;
        }
        case 0x05: {
          /* NAND */
          ue1->alu_out = ~(ue1->rr & (read_val & (ue1->ien ? 1 : 0))) & 1;
          ue1->update_mask = 1;
          break;
        }
        case 0x06: {
          /* OR */
          ue1->alu_out = (ue1->rr | (read_val & (ue1->ien ? 1 : 0))) & 1;
          ue1->update_mask = 1;
          break;
        }
        case 0x07: {
          /* XOR */
          ue1->alu_out = (ue1->rr ^ (read_val & (ue1->ien ? 1 : 0))) & 1;
          ue1->update_mask = 1;
          break;
        }
        case 0x08: {
          /* STO */
          if (ue1->oen == 1) {
            if (wrt_target) { /* output reg*/
              ue1->or = (ue1->or & ~(1 << wrt_bit)) | (ue1->rr << wrt_bit);
            } else { /* scratch reg */
              ue1->sr = (ue1->sr & ~(1 << wrt_bit)) | (ue1->rr << wrt_bit);
            }
          }
          ue1->update_mask = 0;
          break;
        }
        case 0x09: {
          /* STOC */
          if (ue1->oen == 1) {
            if (wrt_target) { /* output reg*/
              ue1->or = (ue1->or & ~(1 << wrt_bit)) | ((~ue1->rr&1) << wrt_bit);
            } else { /* scratch reg */
              ue1->sr = (ue1->sr & ~(1 << wrt_bit)) | ((~ue1->rr&1) << wrt_bit);
            }
          }
          ue1->update_mask = 0;
          break;
        }
        case 0x0A: {
          /* IEN */
          ue1->ien = read_val;
          ue1->update_mask = 0;
          break;
        }
        case 0x0B: {
          /* OEN */
          ue1->oen = read_val;
          ue1->update_mask = 0;
          break;
        }
        case 0x0C: {
          /* IOC */
          set_bit(&ue1->flags, FLAGB_JMP);
          printf("\a"); /* ring the bell*/
          fflush(stdout);
          ue1->update_mask = 0;
          break;
        }
        case 0x0D: {
          /* RTN */
          set_bit(&ue1->flags, FLAGB_RTN);
          ue1->update_mask = 0;
          break;
        }
        case 0x0E: {
          /* SKZ */
          ue1->update_mask = 0;
          break;
        }
        case 0x0F: {
          /* NOPF */
          set_bit(&ue1->flags, FLAGB_F);
          ue1->update_mask = 0;
          break;
        }
      }
      break;
    }
    case CL2_FE: {
      /* latch RR and CR*/
      if (ue1->skip) { /* skip the instruction */
        ue1->skip = 0;
        break;
      }
      if (ue1->update_mask & 1) { /* RR */
        ue1->rr = ue1->alu_out & 1;
      }
      if ((ue1->update_mask >> 1) & 1) { /* carry */
        ue1->cr = (ue1->alu_out >> 1) & 1;
      }
      ue1->skip = (ue1->ins == 0x0D) || (ue1->ins == 0x0E && ue1->rr == 0);
      if (ue1->ins == 0x0F) ue1->halt = 1; /* NOPF is halt*/
      break;
    }
  }
}

void ue1_cycle(ue1_t *ue1, tape_t *tape) {
  /* run a full clock cycle */
  ue1_tick(ue1, CL1_FE, tape);
  ue1_tick(ue1, CL2_RE, tape);
  ue1_tick(ue1, CL2_FE, tape);
}

void num_to_bin(uint8_t num, char *buf) { /* convert 8-bit number into 8-bit binary string */
  for (int i = 0; i < 8; ++i) buf[i] = ((num >> (7 - i)) & 1) ? '1' : '0';
  buf[8] = '\0';
}

void update_ui(ue1_t *ue1, tape_t *tape) {
  char buf[1024]; /* buffer to hold output*/
  char irbin[9], orbin[9], srbin[9]; /* binary strings*/
  int pos = 0;

  /* convert to binary strings*/
  num_to_bin(ue1->ir, irbin); num_to_bin(ue1->or, orbin); num_to_bin(ue1->sr, srbin); 

  pos += snprintf(buf + pos, sizeof(buf) - pos, "\033[H"); /* cursor home, works on ansi terminals*/
  pos += snprintf(buf + pos, sizeof(buf) - pos, "=====UE1 Emulator=====\nTape Position:\t%08x\nInstruction:\t%s\t%s\nHalted:%s\n",
    tape->pos, ins[(tape->data[tape->pos] >> 4) & 0xF], addrs[tape->data[tape->pos] & 0xF], (ue1->halt ? "YES" : "NO")
  );
  /* print registers*/
  pos += snprintf(buf + pos, sizeof(buf) - pos, 
    "==========\nINS:\t%02x\tADDR:\t%02x\nRR:\t%02x\tCR:\t%02x\nIEN:\t%02x\tOEN:\t%02x\nFLAGS(RJFZ):\t%02x\nIR: %s\tOR: %s\tSR: %s\n",
    ue1->ins, ue1->addr, ue1->rr, ue1->cr, ue1->ien, ue1->oen, ue1->flags, irbin, orbin, srbin
  );
  /* print control help message*/
  pos += snprintf(buf + pos, sizeof(buf) - pos, 
  "==========\nPress 'q' to quit, 'r' to reset, 'h' to halt, 'g' to resume\nkeys 1-7 to set inputs\n"
  );

  write(STDOUT_FILENO, buf, pos); /*direct write, faster than printf */
}


int main(int argc, char *argv[]) {
  write(STDOUT_FILENO, "\033[H\033[J", 6); /* clear screen*/

  if (argc < 2) { /* check if valid arg count*/
    printf("Too few arguments\n");
    return 1;
  }

  /* local variables*/
  tape_t tape = {0};
  ue1_t ue1 = {0};

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--pos") == 0) {
      tape.pos = strtol(argv[i+1], NULL, 16);
    } else if (strcmp(argv[i], "--tape") == 0) {
      tape.file = fopen(argv[i+1], "rb");
      if (tape.file == NULL) {
        perror("fopen");
        exit(1);
      }
    } else if (strcmp(argv[i], "--speed") == 0) { /* set target clockspeed*/
      target_speed = strtol(argv[i+1], NULL, 10);
    }
  }

  if (!tape.file) { /* check if tape loaded */
    printf("No tape specified\n");
    return 1;
  }

  /* target clockspeed */
  frame_ns = 1000000000L / target_speed;
  clock_gettime(CLOCK_MONOTONIC, &cycles_time); 

  struct termios oldt, newt; /* Terminal settings*/

  tcgetattr(STDIN_FILENO, &oldt); /* Save old settings */

  /* set nonblocking and disable echo mode*/
  newt = oldt;
  newt.c_lflag &= ~(ICANON | ECHO); /* Disable buffering and echo*/
  tcsetattr(STDIN_FILENO, TCSANOW, &newt); 
  int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
  fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);  /* Apply the new settings*/

  fseek(tape.file, 0, SEEK_END); /* Get file size */
  tape.len = ftell(tape.file);
  fseek(tape.file, 0, SEEK_SET);

  tape.data = (uint8_t *)malloc(sizeof(uint8_t) * tape.len); /* Alloc temp buffer where to read the rom*/

  int i = 0;
  while (fread(&tape.data[i], 1, 1, tape.file)) { /* Copy it*/
    i++;
  }

  fclose(tape.file);

  while (!ue1.quit) {
    /*debug(&ue1, &tape);*/

    char input;
    if (read(STDIN_FILENO, &input, 1) > 0) {
      switch (input) {
        case 'q':
          /* quit*/
          ue1.quit = 1;
          break;
        case 'h': /* halt */
          ue1.halt = 1;
          break;
        case 'g': /* go,resume */
          ue1.halt = 0;
          break;
        case 'r': /* reset */
          ue1_reset(&ue1, &tape);
          break;
        default:
          break;
      }
      if (input >= '1' && input <= '7') { /* input switches */
        ue1.ir ^= (1 << (input-'0'));
      }
    }
    if (!ue1.halt) ue1_cycle(&ue1, &tape); /* if halted, don't execute*/
    update_ui(&ue1, &tape);

    /* sleep to emulate clock*/
    cycles_time.tv_nsec += frame_ns;
    if (cycles_time.tv_nsec >= 1000000000L) {
        cycles_time.tv_nsec -= 1000000000L;
        cycles_time.tv_sec++;
    }

    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &cycles_time, NULL);
  }


  tcsetattr(STDIN_FILENO, TCSANOW, &oldt);  // Restore old settings
  fcntl(STDIN_FILENO, F_SETFL, flags);

  free(tape.data);
  return 0;
}