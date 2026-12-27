/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UDX_NOTIFY_ENGINE_H
#define UDX_NOTIFY_ENGINE_H
#include "common.h"

#define NOTIFY_STATE_DIR "/etc/udx-notify"
#define NOTIFY_LOGS NOTIFY_STATE_DIR "/logs.json"
#define NOTIFY_QUEUE NOTIFY_STATE_DIR "/queue.json"
#define NOTIFY_AUTOMATION_LOGS NOTIFY_STATE_DIR "/automation-logs.json"
#define NOTIFY_STATE NOTIFY_STATE_DIR "/state.json"
#define SMS_EVENT_RING "/etc/udx-cellular/sms-events.json"
#define QUEUE_MAX_ATTEMPTS 5
#define QUEUE_RETRY_SECONDS 300
#define LOGS_MAX_DEFAULT 400
#define AUTOMATION_LOGS_MAX 200

struct notify_channel {
	char id[40];
	char name[64];
	char type[24];
	bool enabled;
	J *config;
};

struct notify_rule {
	char id[40];
	char name[64];
	char type[16]; /* sms | system | automation */
	bool enabled;
	char match_field[40];
	char match_op[16];
	char match_value[256];
	char match2_field[40]; /* optional secondary matcher, ANDed */
	char match2_op[16];
	char match2_value[256];
	char codes[256]; /* system/automation event codes, space separated */
	char channels[256]; /* channel ids, space separated */
	char title_template[256];
	char body_template[2048];
	char custom_body[2048];
	bool quiet_enabled;
	char quiet_weekdays[24];
	char quiet_start[8];
	char quiet_end[8];
};

/* Loads channels and rules fresh from UCI. Caller frees the array. */
J *engine_channels(void);
J *engine_rules(void);
int engine_config_changed(void);

/* Renders {{key}} placeholders from vars; JSON-escapes when json_mode. */
char *engine_render(const char *template, J *vars, bool json_mode);
bool engine_quiet_hours(const struct notify_rule *rule, int64_t now);
/* Field accessor for matching; returns the summary for unknown fields. */
const char *engine_field(const char *type, J *vars, const char *field, const char *summary);
bool engine_matches(const struct notify_rule *rule, const char *type, J *vars,
		    const char *summary, const char *event_code);

/* Dispatch: renders templates, loops bound channels, logs and queues. */
int engine_dispatch(const char *type, const char *summary, J *vars, const char *event_code,
		    const char *forced_rule_id);
/* Queue worker: retries failed deliveries. */
int engine_queue_process(void);
/* Notification log helpers. */
J *engine_logs(size_t limit);
int engine_logs_clear(void);
int engine_log(const char *type, const char *status, const char *summary, const char *rule,
	       const char *channel, const char *message);
/* Generic JSON ring helpers shared with the automation scheduler. */
J *ring_load(const char *path, size_t max_bytes);
int ring_save(const char *path, J *rows, size_t cap);

/* Automation center (automation.c). */
J *automation_logs(size_t limit);
int automation_tick(bool enabled);
int automation_run_task(const char *id);
#endif
