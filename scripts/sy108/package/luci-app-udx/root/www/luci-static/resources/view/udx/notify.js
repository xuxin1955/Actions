'use strict';
'require view';
'require form';
'require ui';
'require udx';

/* Shared editor state lives in sessionStorage so an "Edit" click on a row can
 * re-render the page with the form prefilled. */
function editKey(kind) {
	return 'udx-notify-edit-' + kind;
}

function popEdit(kind) {
	try {
		var raw = sessionStorage.getItem(editKey(kind));
		sessionStorage.removeItem(editKey(kind));
		return raw ? JSON.parse(raw) : null;
	} catch (e) {
		return null;
	}
}

function asString(v) {
	if (v === null || v === undefined)
		return '';
	if (Array.isArray(v))
		return v.join(' ');
	return String(v);
}

return view.extend({
	load : function() {
		return Promise.all([
			L.resolveDefault(udx.notifyCall('status', {}), {}),
			L.resolveDefault(udx.notifyCall('logs', {limit : 200}), [])
		]);
	},
	render : function(initial) {
		var status = initial[0], logs = Array.isArray(initial[1]) ? initial[1] : [];
		var channels = status.channel || [], rules = status.rule || [];
		var editingChannel = popEdit('channel') || {};
		var editingRule = popEdit('rule') || {};

		function channelLabel(type) {
			var names = {
				sms : _('SMS relay'),
				webhook : 'Webhook',
				bark : 'Bark',
				pushplus : 'PushPlus',
				wecom_robot : _('WeCom group bot'),
				wecom_app : _('WeCom app'),
				dingtalk_robot : _('DingTalk group bot'),
				dingtalk_app : _('DingTalk app'),
				feishu_robot : _('Feishu bot'),
				telegram : _('Telegram bot'),
				serverchan3 : 'ServerChan 3'
			};
			return names[type] || type;
		}
		function stamp(t) {
			return typeof t === 'number' ? new Date(t * 1000).toLocaleString() : '—';
		}
		function reloadPage() {
			location.reload();
		}
		function editButton(kind, row) {
			return E('button', {
				'class' : 'btn cbi-button',
				'click' : ui.createHandlerFn(function() {
					sessionStorage.setItem(editKey(kind), JSON.stringify(row));
					reloadPage();
				})
			}, _('Edit'));
		}

		var channelTable = udx.list(
			[
				[ _('Name'), function(r) {
					return r.name || r.id;
				} ],
				[ _('Type'), function(r) {
					return channelLabel(r.type);
				} ],
				[ _('State'), function(r) {
					return asString(r.enabled) === '0' ? _('Disabled') : _('Enabled');
				} ]
			],
			function(r) {
				return r.id;
			},
			false,
			function(getRow) {
				return editButton('channel', getRow());
			});
		channelTable.update(channels);
		var ruleTable = udx.list(
			[
				[ _('Name'), function(r) {
					return r.name || r.id;
				} ],
				[ _('Event type'), function(r) {
					return {
						sms : _('SMS'),
						system : _('System event'),
						automation : _('Automation')
					}[r.type] || r.type;
				} ],
				[ _('State'), function(r) {
					return asString(r.enabled) === '0' ? _('Disabled') : _('Enabled');
				} ],
				[ _('Channels'), function(r) {
					return asString(r.channels).split(/\s+/).filter(Boolean).length;
				} ]
			],
			function(r) {
				return r.id;
			},
			false,
			function(getRow) {
				return editButton('rule', getRow());
			});
		ruleTable.update(rules);
		var logStatus = {
			success : _('Success'),
			failed : _('Failed'),
			no_available_channel : _('No channel'),
			quiet_hours : _('Quiet hours'),
			unmatched : _('Unmatched')
		};
		var logType = {
			sms : _('SMS'),
			system : _('System'),
			automation : _('Automation')
		};
		var logTable = udx.list(
			[
				[ _('Time'), function(r) {
					return stamp(r.ts);
				} ],
				[ _('Type'), function(r) {
					return logType[r.type] || r.type;
				} ],
				[ _('State'), function(r) {
					return logStatus[r.status] || r.status;
				} ],
				[ _('Summary'), function(r) {
					return r.summary || '';
				} ],
				[ _('Rule'), function(r) {
					return r.rule || '';
				} ],
				[ _('Channel'), function(r) {
					return r.channel || '';
				} ],
				[ _('Message'), function(r) {
					return r.message || '';
				} ]
			],
			function(r) {
				return String(r.ts) + '|' + (r.channel || '') + '|' + (r.summary || '');
			},
			false,
			null);
		logTable.update(logs);

		var m = new form.JSONMap(
			{
				main : {},
				channel_form : {
					channel_id : editingChannel.id || 'new',
					name : editingChannel.name || '',
					type : editingChannel.type || 'sms',
					enabled : editingChannel.enabled === '0' ? '0' : '1',
					number : editingChannel.number || '',
					url : editingChannel.url || '',
					http_method : editingChannel.http_method || 'POST',
					headers : editingChannel.headers || '',
					server_url : editingChannel.server_url || '',
					device_key : editingChannel.device_key || '',
					group : editingChannel.group || '',
					sound : editingChannel.sound || '',
					level : editingChannel.level || '',
					token : editingChannel.token || '',
					webhook_url : editingChannel.webhook_url || '',
					key : editingChannel.key || '',
					corp_id : editingChannel.corp_id || '',
					agent_id : editingChannel.agent_id || '',
					wecom_secret : editingChannel.wecom_secret || '',
					to_user : editingChannel.to_user || '',
					access_token : editingChannel.access_token || '',
					dingtalk_secret : editingChannel.dingtalk_secret || '',
					at_mobiles : editingChannel.at_mobiles || '',
					at_all : editingChannel.at_all === '1' ? '1' : '0',
					app_key : editingChannel.app_key || '',
					app_secret : editingChannel.app_secret || '',
					open_conversation_id : editingChannel.open_conversation_id || '',
					feishu_token : editingChannel.feishu_token || '',
					feishu_secret : editingChannel.feishu_secret || '',
					bot_token : editingChannel.bot_token || '',
					chat_id : editingChannel.chat_id || '',
					parse_mode : editingChannel.parse_mode || '',
					send_key : editingChannel.send_key || '',
					uid : editingChannel.uid || ''
				},
				rule_form : {
					rule_id : editingRule.id || 'new',
					name : editingRule.name || '',
					type : editingRule.type || 'sms',
					enabled : editingRule.enabled === '0' ? '0' : '1',
					channels : asString(editingRule.channels).split(/\s+/)[0] || '',
					match_field : editingRule.match_field || 'phone_number',
					match_op : editingRule.match_op || 'always',
					match_value : asString(editingRule.match_value),
					match2_field : editingRule.match2_field || '',
					match2_op : editingRule.match2_op || 'always',
					match2_value : asString(editingRule.match2_value),
					system_codes : asString(editingRule.system_codes),
					title_template : editingRule.title_template || '',
					body_template : editingRule.body_template || '',
					custom_body : editingRule.custom_body || '',
					quiet_enabled : editingRule.quiet_enabled === '1' ? '1' : '0',
					quiet_weekdays : editingRule.quiet_weekdays || '1,2,3,4,5,6,7',
					quiet_start : editingRule.quiet_start || '22:00',
					quiet_end : editingRule.quiet_end || '08:00'
				}
			},
			_('Notification center'));
		var s = m.section(form.NamedSection, 'main', 'main');
		s.anonymous = true;
		s.tab('channels', _('Channels'));
		s.tab('rules', _('Rules'));
		s.tab('logs', _('Delivery log'));

		function embed(tab, key, node) {
			var o = s.taboption(tab, form.DummyValue, key, '');
			o.renderWidget = function() {
				return node;
			};
		}
		function action(tab, key, label, fn) {
			var o = s.taboption(tab, form.Button, key, label);
			o.inputtitle = label;
			o.inputstyle = 'action';
			o.onclick = function() {
				return udx.notify(fn);
			};
			return o;
		}
		/* Buttons on plain form sections (no tabs) must use option(), not
		 * taboption(); taboption throws for undeclared tabs. */
		function sectionButton(sec, key, label, fn) {
			var o = sec.option(form.Button, key, label);
			o.inputtitle = label;
			o.inputstyle = 'action';
			o.onclick = fn;
			return o;
		}
		embed('channels', '_channels', channelTable.node);
		embed('rules', '_rules', ruleTable.node);
		embed('logs', '_logs', logTable.node);

		/* ---------- channel editor ---------- */
		var cf = m.section(form.NamedSection, 'channel_form', 'channel_form');
		cf.anonymous = true;
		cf.tab('c_basic', _('Channel'));
		cf.tab('c_fields', _('Parameters'));
		var channelId = cf.taboption('c_basic', form.ListValue, 'channel_id', _('Channel'));
		channelId.value('new', _('New channel'));
		channels.forEach(function(c) {
			channelId.value(c.id, c.name || c.id);
		});
		var newId = cf.taboption('c_basic', form.Value, 'new_id', _('Section id (new only)'));
		newId.depends('channel_id', 'new');
		newId.placeholder = 'c_' + udx.randomId().slice(0, 6);
		var cName = cf.taboption('c_basic', form.Value, 'name', _('Display name'));
		var cType = cf.taboption('c_basic', form.ListValue, 'type', _('Type'));
		[ 'sms', 'webhook', 'bark', 'pushplus', 'wecom_robot', 'wecom_app', 'dingtalk_robot',
		  'dingtalk_app', 'feishu_robot', 'telegram', 'serverchan3' ].forEach(function(t) {
			cType.value(t, channelLabel(t));
		});
		var cEnabled = cf.taboption('c_basic', form.Flag, 'enabled', _('Enabled'));
		var fields = function(key, label, optional) {
			var o = cf.taboption('c_fields', form.Value, key, label);
			o.placeholder = optional ? _('Optional') : '';
			o.rmempty = true;
			return o;
		};
		var secretField = function(key, label) {
			var o = cf.taboption('c_fields', form.Value, key, label);
			o.password = true;
			o.rmempty = true;
			return o;
		};
		var cNumber = fields('number', _('Target number'));
		cNumber.depends('type', 'sms');
		var cUrl = fields('url', _('Webhook URL'));
		cUrl.depends('type', 'webhook');
		var cMethod = cf.taboption('c_fields', form.ListValue, 'http_method', _('HTTP method'));
		cMethod.value('POST', 'POST');
		cMethod.value('PUT', 'PUT');
		cMethod.value('GET', 'GET');
		cMethod.depends('type', 'webhook');
		var cSecret = secretField('secret', _('HMAC secret'));
		cSecret.depends('type', 'webhook');
		var cHeaders = fields('headers', _('Extra headers (JSON)'));
		cHeaders.placeholder = '{"Authorization":"Bearer x"}';
		cHeaders.depends('type', 'webhook');
		var cServer = fields('server_url', _('Server URL'));
		cServer.depends('type', 'bark');
		var cDeviceKey = secretField('device_key', _('Device key'));
		cDeviceKey.depends('type', 'bark');
		var cGroup = fields('group', _('Group'));
		cGroup.depends('type', 'bark');
		var cSound = fields('sound', _('Sound'));
		cSound.depends('type', 'bark');
		var cLevel = fields('level', _('Level'));
		cLevel.depends('type', 'bark');
		var cToken = secretField('token', _('Token'));
		[ 'pushplus', 'wecom_app', 'dingtalk_app', 'telegram' ].forEach(function(t) {
			cToken.depends('type', t);
		});
		var cWebhookUrl = fields('webhook_url', _('Webhook URL'));
		[ 'wecom_robot', 'dingtalk_robot', 'feishu_robot' ].forEach(function(t) {
			cWebhookUrl.depends('type', t);
		});
		var cKey = secretField('key', _('Robot key'));
		cKey.depends('type', 'wecom_robot');
		var cCorp = fields('corp_id', _('Corp id'));
		cCorp.depends('type', 'wecom_app');
		var cAgent = fields('agent_id', _('Agent id'));
		cAgent.depends('type', 'wecom_app');
		var cWecomSecret = secretField('wecom_secret', _('Secret'));
		cWecomSecret.depends('type', 'wecom_app');
		var cToUser = fields('to_user', _('Recipients'));
		cToUser.depends('type', 'wecom_app');
		var cAccessToken = secretField('access_token', _('Access token'));
		cAccessToken.depends('type', 'dingtalk_robot');
		var cDingSecret = secretField('dingtalk_secret', _('Sign secret'));
		cDingSecret.depends('type', 'dingtalk_robot');
		var cAtMobiles = fields('at_mobiles', _('@ mobiles'));
		cAtMobiles.depends('type', 'dingtalk_robot');
		var cAtAll = cf.taboption('c_fields', form.Flag, 'at_all', _('Mention everyone'));
		cAtAll.rmempty = true;
		cAtAll.depends('type', 'dingtalk_robot');
		var cAppKey = fields('app_key', _('App key'));
		cAppKey.depends('type', 'dingtalk_app');
		var cAppSecret = secretField('app_secret', _('App secret'));
		cAppSecret.depends('type', 'dingtalk_app');
		var cConversation =
			fields('open_conversation_id', _('Conversation id'));
		cConversation.depends('type', 'dingtalk_app');
		var cFeishuToken = secretField('feishu_token', _('Hook token or URL'));
		cFeishuToken.depends('type', 'feishu_robot');
		var cFeishuSecret = secretField('feishu_secret', _('Sign secret'));
		cFeishuSecret.depends('type', 'feishu_robot');
		var cBotToken = secretField('bot_token', _('Bot token'));
		cBotToken.depends('type', 'telegram');
		var cChat = fields('chat_id', _('Chat id'));
		cChat.depends('type', 'telegram');
		var cParse = fields('parse_mode', _('Parse mode'));
		cParse.placeholder = 'HTML / Markdown';
		cParse.depends('type', 'telegram');
		var cSendKey = secretField('send_key', _('SendKey'));
		cSendKey.depends('type', 'serverchan3');
		var cUid = fields('uid', _('Account uid'));
		cUid.depends('type', 'serverchan3');
		/* The editor widgets map onto flat UCI options; secret widgets keep
		 * distinct option names so one page can serve every channel type. */
		function channelArgs() {
			var id = channelId.formvalue('channel_form');
			var args = {
				id : id === 'new' ? (newId.formvalue('channel_form') ||
						    'c_' + udx.randomId().slice(0, 6)) : id,
				name : cName.formvalue('channel_form') || '',
				type : cType.formvalue('channel_form'),
				enabled : cEnabled.formvalue('channel_form') === '1' ? '1' : '0',
				number : cNumber.formvalue('channel_form') || '',
				url : cUrl.formvalue('channel_form') || '',
				http_method : cMethod.formvalue('channel_form') || 'POST',
				secret : cSecret.formvalue('channel_form') || '',
				headers : cHeaders.formvalue('channel_form') || '',
				server_url : cServer.formvalue('channel_form') || '',
				device_key : cDeviceKey.formvalue('channel_form') || '',
				group : cGroup.formvalue('channel_form') || '',
				sound : cSound.formvalue('channel_form') || '',
				level : cLevel.formvalue('channel_form') || '',
				token : cToken.formvalue('channel_form') || '',
				webhook_url : cWebhookUrl.formvalue('channel_form') || '',
				corp_id : cCorp.formvalue('channel_form') || '',
				agent_id : cAgent.formvalue('channel_form') || '',
				to_user : cToUser.formvalue('channel_form') || '',
				access_token : cAccessToken.formvalue('channel_form') || '',
				dingtalk_secret : cDingSecret.formvalue('channel_form') || '',
				at_mobiles : cAtMobiles.formvalue('channel_form') || '',
				at_all : cAtAll.formvalue('channel_form') === '1' ? '1' : '0',
				app_key : cAppKey.formvalue('channel_form') || '',
				app_secret : cAppSecret.formvalue('channel_form') || '',
				open_conversation_id : cConversation.formvalue('channel_form') || '',
				feishu_token : cFeishuToken.formvalue('channel_form') || '',
				feishu_secret : cFeishuSecret.formvalue('channel_form') || '',
				bot_token : cBotToken.formvalue('channel_form') || '',
				chat_id : cChat.formvalue('channel_form') || '',
				parse_mode : cParse.formvalue('channel_form') || '',
				send_key : cSendKey.formvalue('channel_form') || '',
				uid : cUid.formvalue('channel_form') || ''
			};
			/* Per-type option aliases resolved on save. */
			var type = args.type;
			if (type === 'wecom_robot')
				args.key = cKey.formvalue('channel_form') || '';
			if (type === 'wecom_app')
				args.secret = args.wecom_secret;
			if (type === 'dingtalk_robot')
				args.secret = args.dingtalk_secret;
			if (type === 'feishu_robot') {
				args.token = args.feishu_token;
				args.secret = args.feishu_secret;
			}
			delete args.wecom_secret;
			delete args.dingtalk_secret;
			delete args.feishu_token;
			delete args.feishu_secret;
			Object.keys(args).forEach(function(k) {
				if (args[k] === '')
					delete args[k];
			});
			return args;
		}
		sectionButton(cf, '_save_channel', _('Save channel'), function() {
			return udx.notifyCall('channel_save', channelArgs()).then(reloadPage);
		});
		sectionButton(cf, '_test_channel', _('Send test'), function() {
			return udx.notifyCall('channel_test', channelArgs()).then(function(r) {
				if (r && r.ok === '0')
					throw new Error(r.error || _('Test failed'));
				return r;
			});
		});
		sectionButton(cf, '_delete_channel', _('Delete channel'), function() {
			var id = channelId.formvalue('channel_form');
			if (id === 'new')
				throw new Error(_('Select an existing channel first'));
			return udx.notifyCall('channel_delete', {id : id}).then(reloadPage);
		});

		/* ---------- rule editor ---------- */
		var rf = m.section(form.NamedSection, 'rule_form', 'rule_form');
		rf.anonymous = true;
		var ruleId = rf.option(form.ListValue, 'rule_id', _('Rule'));
		ruleId.value('new', _('New rule'));
		rules.forEach(function(r) {
			ruleId.value(r.id, r.name || r.id);
		});
		var newRuleId = rf.option(form.Value, 'new_id', _('Section id (new only)'));
		newRuleId.depends('rule_id', 'new');
		newRuleId.placeholder = 'r_' + udx.randomId().slice(0, 6);
		var rName = rf.option(form.Value, 'name', _('Rule name'));
		var rType = rf.option(form.ListValue, 'type', _('Event type'));
		rType.value('sms', _('SMS'));
		rType.value('system', _('System event'));
		rType.value('automation', _('Automation'));
		var rEnabled = rf.option(form.Flag, 'enabled', _('Enabled'));
		var rChannels = rf.option(form.ListValue, 'channels', _('Bound channel'));
		rChannels.value('', _('(none)'));
		channels.forEach(function(c) {
			rChannels.value(c.id, c.name || c.id);
		});
		var rField = rf.option(form.ListValue, 'match_field', _('Match field'));
		[ 'phone_number', 'content', 'verification_code', 'direction', 'status', 'own_number',
		  'carrier', 'event_code', 'message', 'task_name', 'task_type' ].forEach(function(f) {
			rField.value(f, f);
		});
		var rOp = rf.option(form.ListValue, 'match_op', _('Match mode'));
		rOp.value('always', _('Always'));
		rOp.value('contains', _('Contains'));
		rOp.value('not_contains', _('Does not contain'));
		rOp.value('equals', _('Equals'));
		var rValue = rf.option(form.Value, 'match_value', _('Match value'));
		rValue.placeholder = _('Comma separated; empty matches everything');
		var rField2 = rf.option(form.ListValue, 'match2_field', _('Second match field'));
		rField2.value('', _('(none)'));
		[ 'phone_number', 'content', 'verification_code', 'event_code', 'message' ].forEach(
			function(f) {
				rField2.value(f, f);
			});
		var rOp2 = rf.option(form.ListValue, 'match2_op', _('Second match mode'));
		rOp2.value('always', _('Always'));
		rOp2.value('contains', _('Contains'));
		rOp2.value('not_contains', _('Does not contain'));
		rOp2.value('equals', _('Equals'));
		var rValue2 = rf.option(form.Value, 'match2_value', _('Second match value'));
		var rCodes = rf.option(form.Value, 'system_codes',
				       _('Event codes (system/automation)'));
		rCodes.placeholder = 'boot baseband.up baseband.down | success failed';
		var rTitle = rf.option(form.Value, 'title_template', _('Title template'));
		rTitle.placeholder = '{{发送方号码}}';
		var rBody = rf.option(form.TextValue, 'body_template', _('Body template'));
		rBody.rows = 4;
		rBody.placeholder =
			'📱 短信通知\n号码: {{发送方号码}}\n内容: {{短信内容}}\n验证码: {{验证码}}';
		var rCustom = rf.option(form.TextValue, 'custom_body', _('Custom JSON body'));
		rCustom.rows = 3;
		rCustom.placeholder = '{"title":"{{发送方号码}}","text":"{{短信内容}}"}';
		var rQuiet = rf.option(form.Flag, 'quiet_enabled', _('Quiet hours'));
		var rQWeek = rf.option(form.Value, 'quiet_weekdays', _('Quiet weekdays'));
		rQWeek.placeholder = '1,2,3,4,5,6,7';
		rQWeek.depends('quiet_enabled', '1');
		var rQStart = rf.option(form.Value, 'quiet_start', _('Quiet start'));
		rQStart.placeholder = '22:00';
		rQStart.depends('quiet_enabled', '1');
		var rQEnd = rf.option(form.Value, 'quiet_end', _('Quiet end'));
		rQEnd.placeholder = '08:00';
		rQEnd.depends('quiet_enabled', '1');
		sectionButton(rf, '_save_rule', _('Save rule'), function() {
			var id = ruleId.formvalue('rule_form');
			var args = {
				id : id === 'new' ? (newRuleId.formvalue('rule_form') ||
						    'r_' + udx.randomId().slice(0, 6)) : id,
				name : rName.formvalue('rule_form') || '',
				type : rType.formvalue('rule_form'),
				enabled : rEnabled.formvalue('rule_form') === '1' ? '1' : '0',
				channels : rChannels.formvalue('rule_form') || '',
				match_field : rField.formvalue('rule_form') || '',
				match_op : rOp.formvalue('rule_form') || 'always',
				match_value : rValue.formvalue('rule_form') || '',
				match2_field : rField2.formvalue('rule_form') || '',
				match2_op : rOp2.formvalue('rule_form') || 'always',
				match2_value : rValue2.formvalue('rule_form') || '',
				system_codes : rCodes.formvalue('rule_form') || '',
				title_template : rTitle.formvalue('rule_form') || '',
				body_template : rBody.formvalue('rule_form') || '',
				custom_body : rCustom.formvalue('rule_form') || '',
				quiet_enabled : rQuiet.formvalue('rule_form') === '1' ? '1' : '0',
				quiet_weekdays : rQWeek.formvalue('rule_form') || '',
				quiet_start : rQStart.formvalue('rule_form') || '',
				quiet_end : rQEnd.formvalue('rule_form') || ''
			};
			return udx.notifyCall('rule_save', args).then(reloadPage);
		});
		sectionButton(rf, '_delete_rule', _('Delete rule'), function() {
			var id = ruleId.formvalue('rule_form');
			if (id === 'new')
				throw new Error(_('Select an existing rule first'));
			return udx.notifyCall('rule_delete', {id : id}).then(reloadPage);
		});
		action('logs', '_refresh_logs', _('Refresh'), function() {
			return reloadPage();
		});
		action('logs', '_clear_logs', _('Clear log'), function() {
			return udx.notifyCall('logs_clear', {}).then(reloadPage);
		});
		action('logs', '_flush_queue', _('Retry queued now'), function() {
			return udx.notifyCall('queue_flush', {});
		});

		return m.render();
	}
});
