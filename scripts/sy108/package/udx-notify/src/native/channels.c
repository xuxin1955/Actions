/* SPDX-License-Identifier: GPL-2.0-only
 * Notification channel senders. Payload shapes mirror SimAdmin's
 * simadmin-notify crate; deliveries run through the packaged curl.
 */
#include "channel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HTTP_TIMEOUT_MS 15000

static const char *const robot_prefixes[] = {
	"https://qyapi.weixin.qq.com/cgi-bin/webhook/send?key=",
	"https://oapi.dingtalk.com/robot/send?access_token=",
	"https://open.feishu.cn/open-apis/bot/v2/hook/",
};

static bool json_body(const char *body)
{
	while (*body == ' ' || *body == '\t' || *body == '\n' || *body == '\r')
		body++;
	return *body == '{' || *body == '[';
}

int check_provider_reply(J *reply, const char *label)
{
	if (!reply)
		return -1;
	J *code = get(reply, "errcode");
	if (!code)
		code = get(reply, "code");
	int64_t value = code ? json_object_get_int64(code) : 0;
	if (value != 0)
		return errorf("%s rejected the delivery: %s", label,
			      get(reply, "errmsg") ? str(reply, "errmsg")
						   : get(reply, "msg") ? str(reply, "msg")
								     : "unknown error");
	return 0;
}

static int check_provider_json(char *text, const char *label)
{
	if (!text)
		return 0;
	J *reply = parse_json(text, strlen(text));
	if (!reply)
		return 0;
	int rc = check_provider_reply(reply, label);
	json_object_put(reply);
	return rc;
}

int channel_send_sms_relay(J *config, const char *title, const char *body)
{
	(void)title;
	const char *number = str(config, "number");
	if (!*number)
		return errorf("SMS relay channel has no target number");
	J *args = json_object_new_object();
	string(args, "number", number);
	string(args, "text", body);
	char request[33];
	if (!random_hex(request, 16))
		string(args, "request_id", request);
	J *reply = bus_call("udx.cellular", "sms_send", args, 60000);
	json_object_put(args);
	if (!reply)
		return -1;
	json_object_put(reply);
	return 0;
}

int channel_send_webhook(J *config, const char *title, const char *body, const char *custom)
{
	(void)title;
	const char *url = str(config, "url");
	if (!*url)
		return errorf("Webhook channel has no URL");
	const char *method = *str(config, "http_method") ? str(config, "http_method") : "POST";
	const char *secret = str(config, "secret");
	const char *payload = custom && *custom ? custom : body;
	const char *headers[8];
	char storage[6][512];
	size_t count = 0;
	J *extra = get(config, "headers");
	bool has_content_type = false;
	/* UCI stores headers as a JSON string; both shapes are accepted. */
	if (extra && json_object_is_type(extra, json_type_string)) {
		extra = parse_json(json_object_get_string(extra),
				   strlen(json_object_get_string(extra)));
		if (extra) {
			json_object_object_foreach(extra, hname, hvalue) {
				if (count >= 4)
					break;
				if (!strcasecmp(hname, "content-type")) {
					has_content_type = true;
				} else {
					snprintf(storage[count], sizeof(storage[count]),
						 "%s: %s", hname, json_object_get_string(hvalue));
					headers[count] = storage[count];
					count++;
				}
			}
			json_object_put(extra);
		}
	} else if (json_object_is_type(extra, json_type_object)) {
		json_object_object_foreach(extra, hname, hvalue) {
			if (count >= 4)
				break;
			if (!strcasecmp(hname, "content-type")) {
				has_content_type = true;
			} else {
				snprintf(storage[count], sizeof(storage[count]), "%s: %s",
					 hname, json_object_get_string(hvalue));
				headers[count] = storage[count];
				count++;
			}
		}
	}
	if (*secret) {
		char signature[65];
		if (hmac_sha256_hex(secret, payload, strlen(payload), signature))
			return -1;
		if (count < 5) {
			snprintf(storage[count], sizeof(storage[count]),
				 "X-Webhook-Signature: %s", signature);
			headers[count] = storage[count];
			count++;
		}
	}
	if (!has_content_type) {
		if (count < 6) {
			snprintf(storage[count], sizeof(storage[count]), "Content-Type: %s",
				 json_body(payload) ? "application/json; charset=utf-8"
						    : "text/plain; charset=utf-8");
			headers[count] = storage[count];
			count++;
		}
	}
	bool sending_body = !strcmp(method, "POST") || !strcmp(method, "PUT");
	char *reply = NULL;
	int rc = http_json(method, url, sending_body ? payload : NULL, headers, count, &reply,
			   HTTP_TIMEOUT_MS);
	free(reply);
	return rc;
}

int channel_send_bark(J *config, const char *title, const char *body)
{
	char server[192];
	snprintf(server, sizeof(server), "%s", *str(config, "server_url") ?
							str(config, "server_url") :
							"https://api.day.app");
	size_t end = strlen(server);
	while (end && server[end - 1] == '/')
		server[--end] = 0;
	char url[512];
	snprintf(url, sizeof(url), "%s/push", server);
	J *payload = json_object_new_object();
	string(payload, "title", title);
	string(payload, "body", body);
	put_text(payload, "group", str(config, "group"));
	put_text(payload, "sound", str(config, "sound"));
	put_text(payload, "level", str(config, "level"));
	put_text(payload, "icon", str(config, "icon"));
	put_text(payload, "url", str(config, "click_url"));
	if (text_equal(str(config, "auto_copy"), "1")) {
		integer(payload, "automaticallyCopy", 1);
		string(payload, "copy", *str(config, "copy") ? str(config, "copy") : body);
	}
	integer(payload, "isArchive", text_equal(str(config, "save_history"), "0") ? 0 : 1);
	char *text = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!text)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, text, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "Bark");
	free(text);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_pushplus(J *config, const char *title, const char *body)
{
	J *payload = json_object_new_object();
	string(payload, "token", str(config, "token"));
	string(payload, "title", title);
	string(payload, "content", body);
	put_text(payload, "topic", str(config, "topic"));
	put_text(payload, "template", str(config, "template"));
	put_text(payload, "channel", str(config, "channel"));
	const char *url = *str(config, "api_url") ? str(config, "api_url")
						  : "https://www.pushplus.plus/send";
	char *text = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!text)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, text, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "PushPlus");
	free(text);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

static void robot_url(J *config, const char *url_field, const char *token_field, size_t index,
		      char *out, size_t size)
{
	const char *base = str(config, url_field);
	const char *token = str(config, token_field);
	if (*base)
		snprintf(out, size, "%s", base);
	else
		snprintf(out, size, "%s%.160s", robot_prefixes[index], token);
}

int channel_send_wecom_robot(J *config, const char *title, const char *body)
{
	(void)title;
	char url[512];
	robot_url(config, "webhook_url", "key", 0, url, sizeof(url));
	J *payload = json_object_new_object();
	J *text = json_object_new_object();
	string(text, "content", body);
	string(payload, "msgtype", "text");
	json_object_object_add(payload, "text", text);
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, data, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "WeCom robot");
	free(data);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_wecom_app(J *config, const char *title, const char *body)
{
	(void)title;
	const char *base = *str(config, "api_base_url") ? str(config, "api_base_url")
							: "https://qyapi.weixin.qq.com";
	char url[512];
	snprintf(url, sizeof(url), "%s/cgi-bin/gettoken?corpid=%.128s&corpsecret=%.128s", base,
		 str(config, "corp_id"), str(config, "secret"));
	char *reply = NULL;
	if (http_json("GET", url, NULL, NULL, 0, &reply, HTTP_TIMEOUT_MS) < 0)
		return -1;
	J *token_reply = reply ? parse_json(reply, strlen(reply)) : NULL;
	free(reply);
	if (!token_reply)
		return errorf("WeCom token reply is not JSON");
	int provider = check_provider_reply(token_reply, "WeCom token");
	const char *token = str(token_reply, "access_token");
	if (!provider && !*token)
		provider = errorf("WeCom token reply lacks access_token");
	json_object_put(token_reply);
	if (provider)
		return -1;
	J *payload = json_object_new_object();
	string(payload, "touser", *str(config, "to_user") ? str(config, "to_user") : "@all");
	string(payload, "toparty", str(config, "to_party"));
	string(payload, "totag", str(config, "to_tag"));
	string(payload, "msgtype", "text");
	integer(payload, "agentid", json_object_get_int64(get(config, "agent_id")));
	J *text = json_object_new_object();
	string(text, "content", body);
	json_object_object_add(payload, "text", text);
	integer(payload, "safe", text_equal(str(config, "safe"), "1") ? 1 : 0);
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	snprintf(url, sizeof(url), "%s/cgi-bin/message/send?access_token=%.256s", base, token);
	int rc = http_json("POST", url, data, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	provider = check_provider_json(reply, "WeCom app");
	free(data);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_dingtalk_robot(J *config, const char *title, const char *body)
{
	(void)title;
	char url[768];
	robot_url(config, "webhook_url", "access_token", 1, url, sizeof(url));
	const char *secret = str(config, "secret");
	if (*secret) {
		char stamp[24], to_sign[160], sign[64], encoded[128];
		snprintf(stamp, sizeof(stamp), "%lld", (long long)unix_now() * 1000);
		snprintf(to_sign, sizeof(to_sign), "%s\n%s", stamp, secret);
		if (hmac_sha256_base64(secret, to_sign, strlen(to_sign), sign, sizeof(sign)))
			return -1;
		url_encode(sign, encoded, sizeof(encoded));
		size_t end = strlen(url);
		snprintf(url + end, sizeof(url) - end, "&timestamp=%s&sign=%s", stamp, encoded);
	}
	J *payload = json_object_new_object();
	J *text = json_object_new_object();
	string(text, "content", body);
	string(payload, "msgtype", "text");
	json_object_object_add(payload, "text", text);
	J *at = json_object_new_object();
	J *mobiles = json_object_new_array();
	const char *at_field = str(config, "at_mobiles");
	while (*at_field) {
		const char *end = strchr(at_field, ',');
		size_t n = end ? (size_t)(end - at_field) : strlen(at_field);
		if (n && at_field[0] == ' ') {
			at_field++;
			n--;
		}
		while (n && at_field[n - 1] == ' ')
			n--;
		if (n)
			json_object_array_add(mobiles,
					      json_object_new_string_len(at_field, (int)n));
		at_field = end ? end + 1 : at_field + n;
	}
	json_object_object_add(at, "atMobiles", mobiles);
	boolean(at, "isAtAll", text_equal(str(config, "at_all"), "1"));
	json_object_object_add(payload, "at", at);
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, data, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "DingTalk robot");
	free(data);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_dingtalk_app(J *config, const char *title, const char *body)
{
	(void)title;
	const char *base = *str(config, "api_base_url") ? str(config, "api_base_url")
							: "https://api.dingtalk.com";
	J *auth = json_object_new_object();
	string(auth, "appKey", str(config, "app_key"));
	string(auth, "appSecret", str(config, "app_secret"));
	char *auth_text = strdup(json_object_to_json_string_ext(auth, JSON_C_TO_STRING_PLAIN));
	json_object_put(auth);
	if (!auth_text)
		return errorf("Out of memory");
	char url[256], *reply = NULL;
	snprintf(url, sizeof(url), "%s/v1.0/oauth2/accessToken", base);
	if (http_json("POST", url, auth_text, NULL, 0, &reply, HTTP_TIMEOUT_MS) < 0) {
		free(auth_text);
		return -1;
	}
	free(auth_text);
	J *token_reply = reply ? parse_json(reply, strlen(reply)) : NULL;
	free(reply);
	const char *token = token_reply ? str(token_reply, "accessToken") : "";
	if (!*token) {
		json_object_put(token_reply);
		return errorf("DingTalk token reply lacks accessToken");
	}
	json_object_put(token_reply);
	J *payload = json_object_new_object();
	string(payload, "robotCode",
	       *str(config, "robot_code") ? str(config, "robot_code") : str(config, "app_key"));
	string(payload, "openConversationId", str(config, "open_conversation_id"));
	string(payload, "msgKey", *str(config, "msg_key") ? str(config, "msg_key") : "sampleText");
	J *param = json_object_new_object();
	string(param, "content", body);
	string(payload, "msgParam",
	       json_object_to_json_string_ext(param, JSON_C_TO_STRING_PLAIN));
	json_object_put(param);
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	char authorization[384];
	snprintf(authorization, sizeof(authorization), "x-acs-dingtalk-access-token: %.256s",
		 token);
	const char *headers[1] = {authorization};
	snprintf(url, sizeof(url), "%s/v1.0/robot/groupMessages/send", base);
	int rc = http_json("POST", url, data, headers, 1, &reply, HTTP_TIMEOUT_MS);
	free(data);
	free(reply);
	return rc < 0 ? -1 : 0;
}

int channel_send_feishu(J *config, const char *title, const char *body)
{
	(void)title;
	char url[512];
	robot_url(config, "webhook_url", "token", 2, url, sizeof(url));
	J *payload = json_object_new_object();
	J *content = json_object_new_object();
	string(content, "text", body);
	string(payload, "msg_type", "text");
	json_object_object_add(payload, "content", content);
	const char *secret = str(config, "secret");
	if (*secret) {
		char stamp[24], key[160], sign[64];
		snprintf(stamp, sizeof(stamp), "%lld", (long long)unix_now());
		snprintf(key, sizeof(key), "%s\n%s", stamp, secret);
		if (hmac_sha256_base64(key, "", 0, sign, sizeof(sign)))
			return -1;
		string(payload, "timestamp", stamp);
		string(payload, "sign", sign);
	}
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, data, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "Feishu robot");
	free(data);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_telegram(J *config, const char *title, const char *body)
{
	(void)title;
	const char *base = *str(config, "api_base_url") ? str(config, "api_base_url")
							: "https://api.telegram.org";
	char url[512];
	snprintf(url, sizeof(url), "%s/bot%.128s/sendMessage", base, str(config, "bot_token"));
	J *payload = json_object_new_object();
	string(payload, "chat_id", str(config, "chat_id"));
	string(payload, "text", body);
	boolean(payload, "disable_web_page_preview",
		!text_equal(str(config, "disable_preview"), "0"));
	put_text(payload, "parse_mode", str(config, "parse_mode"));
	char *data = strdup(json_object_to_json_string_ext(payload, JSON_C_TO_STRING_PLAIN));
	json_object_put(payload);
	if (!data)
		return errorf("Out of memory");
	char *reply = NULL;
	int rc = http_json("POST", url, data, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "Telegram");
	free(data);
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send_serverchan(J *config, const char *title, const char *body)
{
	const char *key = str(config, "send_key");
	const char *uid = str(config, "uid");
	char url[384], encoded[256];
	url_encode(key, encoded, sizeof(encoded));
	if (*str(config, "api_url"))
		snprintf(url, sizeof(url), "%.256s", str(config, "api_url"));
	else if (*uid)
		snprintf(url, sizeof(url), "https://%.32s.push.ft07.com/send/%s.send", uid,
			 encoded);
	else
		/* ServerChan3 requires the uid subdomain; the key alone is not enough. */
		return errorf("ServerChan3 needs the account uid or a full api_url");
	char form[6144], et[2048], ed[2048];
	url_encode(title, et, sizeof(et));
	url_encode(body, ed, sizeof(ed));
	snprintf(form, sizeof(form), "title=%s&desp=%s", et, ed);
	if (*str(config, "channel")) {
		char ec[64];
		url_encode(str(config, "channel"), ec, sizeof(ec));
		size_t end = strlen(form);
		snprintf(form + end, sizeof(form) - end, "&channel=%s", ec);
	}
	if (*str(config, "openid")) {
		char eo[64];
		url_encode(str(config, "openid"), eo, sizeof(eo));
		size_t end = strlen(form);
		snprintf(form + end, sizeof(form) - end, "&group=%s", eo);
	}
	char *reply = NULL;
	int rc = http_json("POST", url, form, NULL, 0, &reply, HTTP_TIMEOUT_MS);
	int provider = check_provider_json(reply, "ServerChan");
	free(reply);
	return rc < 0 || provider < 0 ? -1 : 0;
}

int channel_send(const char *type, J *config, const char *title, const char *body,
		 const char *custom)
{
	if (!strcmp(type, "sms"))
		return channel_send_sms_relay(config, title, body);
	if (!strcmp(type, "webhook"))
		return channel_send_webhook(config, title, body, custom);
	if (!strcmp(type, "bark"))
		return channel_send_bark(config, title, body);
	if (!strcmp(type, "pushplus"))
		return channel_send_pushplus(config, title, body);
	if (!strcmp(type, "wecom_robot"))
		return channel_send_wecom_robot(config, title, body);
	if (!strcmp(type, "wecom_app"))
		return channel_send_wecom_app(config, title, body);
	if (!strcmp(type, "dingtalk_robot"))
		return channel_send_dingtalk_robot(config, title, body);
	if (!strcmp(type, "dingtalk_app"))
		return channel_send_dingtalk_app(config, title, body);
	if (!strcmp(type, "feishu_robot"))
		return channel_send_feishu(config, title, body);
	if (!strcmp(type, "telegram"))
		return channel_send_telegram(config, title, body);
	if (!strcmp(type, "serverchan3"))
		return channel_send_serverchan(config, title, body);
	return errorf("Unknown channel type: %s", type);
}

int channel_send_test(const char *type, J *config)
{
	return channel_send(type, config, "SY108 通知测试",
			    "这是一条来自 SY108 通知中心的测试消息。", NULL);
}
