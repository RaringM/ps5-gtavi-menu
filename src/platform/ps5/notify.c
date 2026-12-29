// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The console's own notification popup (platform.h). The system call is declared here rather than
// by the SDK's header so that the host compiles this file over its fake console.

#include "platform/platform.h"

#include <stddef.h>
#include <string.h>

// The kernel reads the text at a fixed offset behind a 45-byte header, which stays zero. The
// request and the call are adapted from the hello_world sample of the PS5 payload SDK, Copyright
// (C) 2023 John Törnblom, GPL-3.0-or-later.
typedef struct gtavi_notify_request {
  char header[45];
  char message[3075];
} gtavi_notify_request;
int sceKernelSendNotificationRequest(int, gtavi_notify_request*, size_t, int);

int gtavi_plat_notify(const char* text) {
  static gtavi_notify_request req;
  memset(&req, 0, sizeof(req));
  strncpy(req.message, text, sizeof(req.message) - 1);
  return sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}
