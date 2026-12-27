/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UDX_NOTIFY_CHANNEL_H
#define UDX_NOTIFY_CHANNEL_H
#include "common.h"

/* Adds the key when the value is non-empty; keeps payloads clean. */
static inline void put_text(J *o, const char *key, const char *value)
{
	if (value && *value)
		string(o, key, value);
}

/* Parses the provider reply and reports errcode/code != 0 as an error. */
int check_provider_reply(J *reply, const char *label);

int channel_send(const char *type, J *config, const char *title, const char *body,
		 const char *custom);
int channel_send_test(const char *type, J *config);
#endif
