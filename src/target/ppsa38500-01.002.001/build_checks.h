// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#define GTAVI_EXPECTED_GAME_BASE 0x400000ull

// Select the code check together with the address table. The checked title must pass even
// when it is the target title itself.
#define GTAVI_TARGET_TITLE "PPSA38500"
#define GTAVI_TARGET_VERSION "01.002.001"
#define GTAVI_CODE_CHECK_TITLE "PPSA01547"

// BLAKE2s-256, little-endian words. File-backed executable PT_LOAD from linked zero.
// The release first, then the four known copies of it changed to run on older system software. All
// five share the first 4 KiB.
#define GTAVI_CODE_BASE 0x400000ull
#define GTAVI_CODE_SIZE 150377180u
#define GTAVI_CODE_FIRST                               \
  {0x75c8350eu, 0x9a89aef2u, 0xccfdba35u, 0x889e3e6du, \
   0x8d085210u, 0xb51dfcb9u, 0x63cc9c61u, 0x53a695a8u}
#define GTAVI_CODE_DIGESTS                                                                     \
  {{0x724f9451u, 0x03929b6du, 0xf7974b14u, 0x33345b47u, 0x9c46145fu, 0xb38ecf55u, 0xc0151f1eu, \
    0xbea30308u},                                                                              \
   {0xcc335137u, 0x2a50827au, 0xe71b2edau, 0x44192cd7u, 0x8bd892e6u, 0x52820e15u, 0x44193c73u, \
    0xa725613bu},                                                                              \
   {0x92e6ba65u, 0x7a9e8b49u, 0xd58faee6u, 0x63ceff31u, 0x9036cd23u, 0xc9a3bd50u, 0xc562d326u, \
    0x7c02920au},                                                                              \
   {0x7bf071e3u, 0xa8257befu, 0x58bde88du, 0x3c0899e6u, 0xd3265dceu, 0xdc8c9cd9u, 0x7e1c82ceu, \
    0xef194687u},                                                                              \
   {0x51eccc00u, 0xd9e6b7a4u, 0x34e4524cu, 0xb68512e3u, 0x3da5154bu, 0x5745e705u, 0xb1c8a4f3u, \
    0x88ba3525u}}
