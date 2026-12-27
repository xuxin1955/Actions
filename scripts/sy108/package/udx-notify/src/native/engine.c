/* SPDX-License-Identifier: GPL-2.0-only
 * Notification routing engine: rules, templates, quiet hours, delivery,
 * persistent retry queue and the notification log ring.
 */
#include "engine.h"
#include "channel.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char *trim_space(char *s)
{
	while (*s == ' ' || *s == '\t')
		s++;
	size_t n = strlen(s);
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = 0;
	return s;
}

/* UCI options may arrive as strings or list arrays; both collapse to text. */
static void text_option(J *row, const char *key, char *out, size_t size)
{
	J *value = get(row, key);
	if (!value) {
		out[0] = 0;
		return;
	}
	if (json_object_is_type(value, json_type_array)) {
		out[0] = 0;
		size_t count = json_object_array_length(value);
		for (size_t i = 0; i < count && strlen(out) + 2 < size; i++)
			snprintf(out + strlen(out), size - strlen(out), "%s%s", i ? " " : "",
				 json_object_get_string(json_object_array_get_idx(value, i)));
		return;
	}
	snprintf(out, size, "%s", json_object_get_string(value));
}

/* ---------- configuration ---------- */

J *engine_channels(void)
{
	J *sections = notify_config_sections();
	if (!sections)
		return NULL;
	J *rows = get(sections, "channel");
	J *out = rows ? json_object_get(rows) : json_object_new_array();
	if (rows)
		json_object_object_del(sections, "channel");
	json_object_put(sections);
	return out;
}

J *engine_rules(void)
{
	J *sections = notify_config_sections();
	if (!sections)
		return NULL;
	J *rows = get(sections, "rule");
	J *out = rows ? json_object_get(rows) : json_object_new_array();
	if (rows)
		json_object_object_del(sections, "rule");
	json_object_put(sections);
	return out;
}

static bool rule_from_row(J *row, struct notify_rule *rule)
{
	memset(rule, 0, sizeof(*rule));
	const char *id = str(row, "id");
	snprintf(rule->id, sizeof(rule->id), "%s", id);
	snprintf(rule->name, sizeof(rule->name), "%s",
		 *str(row, "name") ? str(row, "name") : id);
	snprintf(rule->type, sizeof(rule->type), "%s",
		 *str(row, "type") ? str(row, "type") : "sms");
	rule->enabled = !text_equal(str(row, "enabled"), "0");
	snprintf(rule->match_field, sizeof(rule->match_field), "%s", str(row, "match_field"));
	snprintf(rule->match_op, sizeof(rule->match_op), "%s",
		 *str(row, "match_op") ? str(row, "match_op") : "always");
	snprintf(rule->match_value, sizeof(rule->match_value), "%s", str(row, "match_value"));
	snprintf(rule->match2_field, sizeof(rule->match2_field), "%s", str(row, "match2_field"));
	snprintf(rule->match2_op, sizeof(rule->match2_op), "%s", str(row, "match2_op"));
	snprintf(rule->match2_value, sizeof(rule->match2_value), "%s", str(row, "match2_value"));
	snprintf(rule->codes, sizeof(rule->codes), "%s", str(row, "system_codes"));
	text_option(row, "channels", rule->channels, sizeof(rule->channels));
	snprintf(rule->title_template, sizeof(rule->title_template), "%s",
		 str(row, "title_template"));
	snprintf(rule->body_template, sizeof(rule->body_template), "%s", str(row, "body_template"));
	snprintf(rule->custom_body, sizeof(rule->custom_body), "%s", str(row, "custom_body"));
	rule->quiet_enabled = text_equal(str(row, "quiet_enabled"), "1");
	text_option(row, "quiet_weekdays", rule->quiet_weekdays, sizeof(rule->quiet_weekdays));
	snprintf(rule->quiet_start, sizeof(rule->quiet_start), "%s", str(row, "quiet_start"));
	snprintf(rule->quiet_end, sizeof(rule->quiet_end), "%s", str(row, "quiet_end"));
	trim_space(rule->channels);
	trim_space(rule->codes);
	return rule->id[0] != 0;
}

/* ---------- template rendering ---------- */

static void json_escape(const char *text, char *out, size_t size)
{
	size_t used = 0;
	for (const char *p = text; *p && used + 8 < size; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == '"' || c == '\\') {
			out[used++] = '\\';
			out[used++] = (char)c;
		} else if (c == '\n') {
			out[used++] = '\\';
			out[used++] = 'n';
		} else if (c == '\r') {
			out[used++] = '\\';
			out[used++] = 'r';
		} else if (c == '\t') {
			out[used++] = '\\';
			out[used++] = 't';
		} else if (c < 0x20) {
			used += (size_t)snprintf(out + used, size - used, "\\u%04x", c);
		} else {
			out[used++] = (char)c;
		}
	}
	out[used] = 0;
}

char *engine_render(const char *template, J *vars, bool json_mode)
{
	size_t size = strlen(template) * 2 + 1024;
	char *out = malloc(size);
	if (!out) {
		errorf("Out of memory");
		return NULL;
	}
	size_t used = 0;
	for (const char *p = template; *p;) {
		if (p[0] == '{' && p[1] == '{') {
			const char *end = strstr(p + 2, "}}");
			if (end) {
				char key[64];
				size_t n = (size_t)(end - (p + 2));
				if (n >= sizeof(key))
					n = sizeof(key) - 1;
				memcpy(key, p + 2, n);
				key[n] = 0;
				const char *value = str(vars, trim_space(key));
				if (json_mode) {
					char escaped[1024];
					json_escape(value, escaped, sizeof(escaped));
					size_t left = strlen(escaped);
					if (used + left >= size) {
						errorf("Template output too long");
						free(out);
						return NULL;
					}
					memcpy(out + used, escaped, left);
					used += left;
				} else {
					size_t left = strlen(value);
					if (used + left >= size)
						left = size - used - 1;
					memcpy(out + used, value, left);
					used += left;
				}
				p = end + 2;
				continue;
			}
		}
		if (used + 1 >= size) {
			errorf("Template output too long");
			free(out);
			return NULL;
		}
		out[used++] = *p++;
	}
	out[used] = 0;
	return out;
}

bool engine_quiet_hours(const struct notify_rule *rule, int64_t now)
{
	if (!rule->quiet_enabled)
		return false;
	time_t seconds = (time_t)now;
	struct tm parts;
	localtime_r(&seconds, &parts);
	/* Weekdays: Monday=1 .. Sunday=7, matching the automation scheduler. */
	int weekday = parts.tm_wday == 0 ? 7 : parts.tm_wday;
	bool day_matches = false;
	char weekdays[24];
	memcpy(weekdays, rule->quiet_weekdays, sizeof(weekdays));
	char *save = NULL;
	for (char *item = strtok_r(weekdays, ",", &save); item;
	     item = strtok_r(NULL, ",", &save)) {
		if (atoi(trim_space(item)) == weekday)
			day_matches = true;
	}
	if (!day_matches)
		return false;
	int start_min = 0, end_min = 0;
	sscanf(rule->quiet_start, "%d:%*d", &start_min);
	sscanf(rule->quiet_end, "%d:%*d", &end_min);
	start_min += atoi(strchr(rule->quiet_start, ':') + 1);
	end_min += atoi(strchr(rule->quiet_end, ':') + 1);
	int now_min = parts.tm_hour * 60 + parts.tm_min;
	if (start_min <= end_min)
		return now_min >= start_min && now_min < end_min;
	return now_min >= start_min || now_min < end_min;
}

/* ---------- matching ---------- */

const char *engine_field(const char *type, J *vars, const char *field, const char *summary)
{
	(void)type;
	if (!*field)
		return summary;
	const char *value = str(vars, field);
	return *value ? value : summary;
}

static bool contains_ignore_case(const char *value, const char *expected)
{
	char lower[512], want[256];
	size_t i = 0;
	for (; value[i] && i < sizeof(lower) - 1; i++)
		lower[i] = (char)tolower((unsigned char)value[i]);
	lower[i] = 0;
	/* Comma separated expectations match when ANY token hits; this keeps
	 * sender-prefix and keyword lists natural to write. */
	char copy[256];
	snprintf(copy, sizeof(copy), "%s", expected);
	char *save = NULL;
	for (char *item = strtok_r(copy, ",", &save); item; item = strtok_r(NULL, ",", &save)) {
		char *token = trim_space(item);
		if (!*token)
			continue;
		for (i = 0; token[i] && i < sizeof(want) - 1; i++)
			want[i] = (char)tolower((unsigned char)token[i]);
		want[i] = 0;
		if (strstr(lower, want))
			return true;
	}
	return false;
}

static bool single_match(const char *field, const char *op, const char *expected,
			 const char *type, J *vars, const char *summary)
{
	if (!strcmp(op, "contains"))
		return !*expected || contains_ignore_case(engine_field(type, vars, field, summary),
							  expected);
	if (!strcmp(op, "not_contains"))
		return !*expected ||
		       !contains_ignore_case(engine_field(type, vars, field, summary), expected);
	if (!strcmp(op, "equals"))
		return !strcmp(engine_field(type, vars, field, summary), expected);
	return true; /* always */
}

bool engine_matches(const struct notify_rule *rule, const char *type, J *vars,
		    const char *summary, const char *event_code)
{
	if (strcmp(rule->type, type))
		return false;
	if (*rule->codes) {
		bool found = false;
		char codes[256];
		memcpy(codes, rule->codes, sizeof(codes));
		char *save = NULL;
		for (char *item = strtok_r(codes, " ", &save); item;
		     item = strtok_r(NULL, " ", &save))
			if (!strcmp(trim_space(item), event_code))
				found = true;
		if (!found)
			return false;
	}
	if (!single_match(rule->match_field, rule->match_op, rule->match_value, type, vars,
			  summary))
		return false;
	if (*rule->match2_field &&
	    !single_match(rule->match2_field, *rule->match2_op ? rule->match2_op : "always",
			  rule->match2_value, type, vars, summary))
		return false;
	return true;
}

/* ---------- log ring ---------- */

static J *load_ring(const char *path, size_t max_bytes)
{
	return ring_load(path, max_bytes);
}

static int save_ring(const char *path, J *rows, size_t cap)
{
	return ring_save(path, rows, cap);
}

J *ring_load(const char *path, size_t max_bytes)
{
	J *value = read_json(path, max_bytes);
	if (value && json_object_is_type(value, json_type_object)) {
		J *events = get(value, "events");
		if (events && json_object_is_type(events, json_type_array)) {
			J *out = json_object_get(events);
			json_object_put(value);
			return out;
		}
	}
	if (!value || !json_object_is_type(value, json_type_array)) {
		json_object_put(value);
		return json_object_new_array();
	}
	return value;
}

int ring_save(const char *path, J *rows, size_t cap)
{
	while (json_object_array_length(rows) > cap)
		json_object_array_del_idx(rows, json_object_array_length(rows) - 1, 1);
	return atomic_json(path, rows, true);
}

int engine_log(const char *type, const char *status, const char *summary, const char *rule,
	       const char *channel, const char *message)
{
	J *rows = load_ring(NOTIFY_LOGS, 512 * 1024);
	J *row = json_object_new_object();
	integer(row, "ts", unix_now());
	string(row, "type", type);
	string(row, "status", status);
	string(row, "summary", summary);
	string(row, "rule", rule);
	string(row, "channel", channel);
	string(row, "message", message);
	json_object_array_add(rows, row);
	/* Newest first keeps the UI simple; trimming drops the oldest tail. */
	size_t count = json_object_array_length(rows);
	J *flipped = json_object_new_array();
	for (size_t i = 0; i < count; i++)
		json_object_array_add(flipped, json_object_get(json_object_array_get_idx(rows, count - 1 - i)));
	json_object_put(rows);
	int rc = save_ring(NOTIFY_LOGS, flipped, LOGS_MAX_DEFAULT);
	json_object_put(flipped);
	return rc;
}

J *engine_logs(size_t limit)
{
	J *rows = load_ring(NOTIFY_LOGS, 512 * 1024);
	size_t count = json_object_array_length(rows);
	if (limit && count > limit) {
		J *trimmed = json_object_new_array();
		for (size_t i = 0; i < limit; i++)
			json_object_array_add(trimmed,
					      json_object_get(json_object_array_get_idx(rows, i)));
		json_object_put(rows);
		rows = trimmed;
	}
	return rows;
}

int engine_logs_clear(void)
{
	J *empty = json_object_new_array();
	int rc = atomic_json(NOTIFY_LOGS, empty, true);
	json_object_put(empty);
	return rc;
}

/* ---------- delivery queue ---------- */

static int enqueue(const char *type, const char *summary, const char *rule_name,
		   const char *channel_name, const char *channel_id, const char *title,
		   const char *body, const char *custom, const char *channel_type,
		   const char *channel_config_json)
{
	J *rows = load_ring(NOTIFY_QUEUE, 512 * 1024);
	if (json_object_array_length(rows) >= 128) {
		json_object_put(rows);
		return engine_log(type, "failed", summary, rule_name, channel_name,
				  "Queue is full; delivery dropped");
	}
	J *row = json_object_new_object();
	string(row, "id", rule_name);
	integer(row, "ts", unix_now());
	string(row, "type", type);
	string(row, "summary", summary);
	string(row, "rule", rule_name);
	string(row, "channel_id", channel_id);
	string(row, "channel", channel_name);
	string(row, "channel_type", channel_type);
	string(row, "title", title);
	string(row, "body", body);
	string(row, "custom", custom);
	integer(row, "attempts", 0);
	integer(row, "next_attempt", unix_now() + QUEUE_RETRY_SECONDS);
	J *config = parse_json(channel_config_json, strlen(channel_config_json));
	if (!config) {
		json_object_put(row);
		json_object_put(rows);
		return engine_log(type, "failed", summary, rule_name, channel_name,
				  "Channel snapshot lost");
	}
	json_object_object_add(row, "channel_config", config);
	json_object_array_add(rows, row);
	int rc = atomic_json(NOTIFY_QUEUE, rows, true);
	json_object_put(rows);
	return rc;
}

int engine_queue_process(void)
{
	J *rows = load_ring(NOTIFY_QUEUE, 512 * 1024);
	int64_t now = unix_now();
	bool dirty = false;
	for (size_t i = 0; i < json_object_array_length(rows);) {
		J *row = json_object_array_get_idx(rows, i);
		if (json_object_get_int64(get(row, "next_attempt")) > now) {
			i++;
			continue;
		}
		int attempts = (int)json_object_get_int64(get(row, "attempts")) + 1;
		integer(row, "attempts", attempts);
		int rc = channel_send(str(row, "channel_type"), get(row, "channel_config"),
				      str(row, "title"), str(row, "body"), str(row, "custom"));
		dirty = true;
		if (!rc) {
			engine_log(str(row, "type"), "success", str(row, "summary"),
				   str(row, "rule"), str(row, "channel"), "Queued retry delivered");
			json_object_array_del_idx(rows, i, 1);
			continue;
		}
		char message[600];
		snprintf(message, sizeof(message), "Retry %d/%d failed: %s", attempts,
			 QUEUE_MAX_ATTEMPTS, notify_error);
		if (attempts >= QUEUE_MAX_ATTEMPTS) {
			engine_log(str(row, "type"), "failed", str(row, "summary"),
				   str(row, "rule"), str(row, "channel"), message);
			json_object_array_del_idx(rows, i, 1);
		} else {
			integer(row, "next_attempt", unix_now() + QUEUE_RETRY_SECONDS * attempts);
			i++;
		}
	}
	int rc = dirty ? atomic_json(NOTIFY_QUEUE, rows, true) : 0;
	json_object_put(rows);
	return rc;
}

/* ---------- dispatch ---------- */

static const char *default_body_template(const char *type)
{
	if (!strcmp(type, "sms"))
		return "📱 短信通知\n号码: {{发送方号码}}\n内容: {{短信内容}}\n时间: {{时间}}\n来源: {{本机号码}}";
	if (!strcmp(type, "automation"))
		return "⚙️ 自动化任务 {{任务名}} 执行{{结果}}: {{消息}}";
	return "🔔 系统事件 [{{事件代码}}]\n{{消息}}";
}

static const char *default_title_template(const char *type)
{
	if (!strcmp(type, "sms"))
		return "{{发送方号码}}";
	return "SY108 通知";
}

int engine_dispatch(const char *type, const char *summary, J *vars, const char *event_code,
		    const char *forced_rule_id)
{
	J *rules = engine_rules();
	if (!rules)
		return -1;
	J *channels = engine_channels();
	bool matched = false, attempted = false, delivered = false;
	int rc = 0;

	for (size_t i = 0; i < json_object_array_length(rules); i++) {
		struct notify_rule rule;
		if (!rule_from_row(json_object_array_get_idx(rules, i), &rule))
			continue;
		if (forced_rule_id && *forced_rule_id && strcmp(rule.id, forced_rule_id))
			continue;
		if (!engine_matches(&rule, type, vars, summary, event_code))
			continue;
		matched = true;
		char *body = engine_render(*rule.body_template ? rule.body_template :
								 default_body_template(type),
					   vars, false);
		char *title = engine_render(*rule.title_template ? rule.title_template :
								   default_title_template(type),
					    vars, false);
		char *custom = *rule.custom_body ? engine_render(rule.custom_body, vars, true)
						 : NULL;
		if (!body || !title || (*rule.custom_body && !custom)) {
			free(body);
			free(title);
			free(custom);
			json_object_put(channels);
			json_object_put(rules);
			return -1;
		}
		if (!strcmp(type, "sms") && !*rule.title_template) {
			/* SMS titles fall back to the sender when no code was found. */
			char code[16];
			if (!extract_verification_code(str(vars, "content"), code, sizeof(code)))
				snprintf(title, 128, "%s", str(vars, "phone_number"));
		}
		if (!*rule.channels) {
			engine_log(type, "no_available_channel", summary, rule.name, NULL,
				   "规则未选择通知通道");
			free(body);
			free(title);
			free(custom);
			continue;
		}
		bool quiet = engine_quiet_hours(&rule, unix_now());
		char *save = NULL;
		char ids[256];
		memcpy(ids, rule.channels, sizeof(ids));
		for (char *item = strtok_r(ids, " ", &save); item;
		     item = strtok_r(NULL, " ", &save)) {
			J *channel = NULL;
			for (size_t k = 0; k < json_object_array_length(channels); k++) {
				J *candidate = json_object_array_get_idx(channels, k);
				if (!strcmp(str(candidate, "id"), trim_space(item)))
					channel = candidate;
			}
			if (!channel) {
				engine_log(type, "no_available_channel", summary, rule.name,
					   item, "通知通道不存在");
				continue;
			}
			const char *channel_name = *str(channel, "name") ?
							   str(channel, "name") :
							   str(channel, "id");
			if (quiet) {
				engine_log(type, "quiet_hours", summary, rule.name, channel_name,
					   "免打扰时间段内，已跳过发送");
				continue;
			}
			if (text_equal(str(channel, "enabled"), "0")) {
				engine_log(type, "no_available_channel", summary, rule.name,
					   channel_name, "通知通道已停用");
				continue;
			}
			attempted = true;
			int send_rc = channel_send(str(channel, "type"), channel, title, body,
						   custom);
			if (!send_rc) {
				delivered = true;
				engine_log(type, "success", summary, rule.name, channel_name,
					   "已投递");
			} else {
				char message[600];
				snprintf(message, sizeof(message), "%.300s", notify_error);
				engine_log(type, "failed", summary, rule.name, channel_name,
					   message);
				char *config_text = strdup(json_object_to_json_string_ext(
					channel, JSON_C_TO_STRING_PLAIN));
				if (config_text) {
					enqueue(type, summary, rule.name, channel_name,
						str(channel, "id"), title, body, custom ? custom : "",
						str(channel, "type"), config_text);
					free(config_text);
				}
			}
		}
		free(body);
		free(title);
		free(custom);
	}
	if (!matched && !forced_rule_id)
		engine_log(type, "unmatched", summary, NULL, NULL, "没有匹配的启用转发规则");
	json_object_put(channels);
	json_object_put(rules);
	(void)attempted;
	(void)delivered;
	return rc;
}
