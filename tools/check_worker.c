// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Would the loader take this worker? Asks the loader's own layout code, on the computer that builds
// it: another compiler can make a worker that is too large or has unresolved symbols.
#include "loader/arm/cave_worker_reloc.c"
#include "menu/core/worker_home.h"

#include <stdio.h>

// Larger than the loader's room, to say by how much a worker is too large.
static uint8_t object[16u << 20], code[4 * MMAP_SIZE], data[4 * MMAP_SIZE];

static size_t over(size_t length, size_t room) {
  return length > room ? length - room : 0;
}

int main(int argc, char** argv) {
  FILE* file = argc == 2 ? fopen(argv[1], "rb") : NULL;
  const size_t length = file ? fread(object, 1, sizeof object, file) : 0;
  gtavi_cave_worker_image image = {0};
  const int refused =
      gtavi_cave_worker_relocate(object, length, 0x200000000u, 0x200000000u + sizeof code, code,
                                 sizeof code, data, sizeof data, NULL, NULL, 0, &image);
  if (refused == GTAVI_CWR_EUNDEF) {
    puts("The loader cannot resolve a symbol in the worker.");
    return 1;
  }
  if (refused) {
    printf("This build cannot run: the loader cannot place its worker (%d).\n", refused);
    return 1;
  }
  const size_t code_over = over(image.code_len, MMAP_CODE_SIZE);
  const size_t data_over = over(image.data_len, GTAVI_MEM_HOME_OFF(MMAP_SIZE) - MMAP_CODE_SIZE);
  if (code_over || data_over) {
    printf(
        "This build cannot run: its worker is too large for the game (code by %zu bytes, data by "
        "%zu).\nTry a newer clang or the container.\n",
        code_over, data_over);
    return 1;
  }
  return 0;
}
