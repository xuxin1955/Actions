'use strict';
'require view';
'require form';
'require ui';
'require udx';

return view.extend({
	load : function() {
		return Promise.all([
			L.resolveDefault(udx.notifyCall('status', {}), {}),
			L.resolveDefault(udx.notifyCall('automation_logs', {}), [])
		]);
	},
	render : function(initial) {
		var status = initial[0], logs = Array.isArray(initial[1]) ? initial[1] : [];
		var tasks = status.task || [];
		var editing = null;
		try {
			var raw = sessionStorage.getItem('udx-notify-edit-task');
			sessionStorage.removeItem('udx-notify-edit-task');
			editing = raw ? JSON.parse(raw) : null;
		} catch (e) {
		}
		editing = editing || {};
		var m = new form.JSONMap(
			{
				main : {},
				task_form : {
					task_id : editing.id || 'new',
					name : editing.name || '',
					enabled : editing.enabled === '0' ? '0' : '1',
					trigger : editing.trigger || 'fixed',
					weekdays : editing.weekdays || '1,2,3,4,5,6,7',
					times : editing.times || '',
					interval_value : editing.interval_value || '7',
					interval_unit : editing.interval_unit || 'days',
					action : editing.action || 'restart_baseband',
					phone_number : editing.phone_number || '',
					content : editing.content || '',
					random_delay : editing.random_delay || '0',
					retry_limit : editing.retry_limit || '0',
					reboot_delay : editing.reboot_delay || '0'
				}
			},
			_('Automation center'));
		var s = m.section(form.NamedSection, 'main', 'main');
		s.anonymous = true;
		s.tab('console', _('Tasks'));
		s.tab('runlog', _('Run log'));

		function stamp(t) {
			return typeof t === 'number' ? new Date(t * 1000).toLocaleString() : '—';
		}
		function actionLabel(a) {
			return {
				restart_baseband : _('Restart baseband'),
				reboot_device : _('Reboot device'),
				send_sms : _('Send SMS')
			}[a] || a;
		}
		function reloadPage() {
			location.reload();
		}
		function editButton(row) {
			return E('button', {
				'class' : 'btn cbi-button',
				'click' : ui.createHandlerFn(function() {
					sessionStorage.setItem('udx-notify-edit-task',
							       JSON.stringify(row));
					reloadPage();
				})
			}, _('Edit'));
		}
		function runButton(row) {
			return E('button', {
				'class' : 'btn cbi-button',
				'click' : ui.createHandlerFn(function() {
					return udx.notifyCall('task_run', {id : row.id}).then(
						function(r) {
							if (r && r.ok === '0')
								throw new Error(
									r.error || _('Task failed'));
							reloadPage();
						});
				})
			}, _('Run now'));
		}
		var taskTable = udx.list(
			[
				[ _('Name'), function(r) {
					return r.name || r.id;
				} ],
				[ _('Action'), function(r) {
					return actionLabel(r.action);
				} ],
				[ _('Trigger'), function(r) {
					return r.trigger === 'interval'
					       ? _('Every %s %s').format(r.interval_value || '?',
									 r.interval_unit || 'days')
					       : '%s %s'.format(asString(r.weekdays) || '—',
								asString(r.times) || '—');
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
				var row = getRow();
				return E('span', {class : 'nowrap'}, [ runButton(row), ' ',
								     editButton(row) ]);
			});
		taskTable.update(tasks);
		var logState = {
			success : _('Success'),
			failed : _('Failed'),
			retry : _('Retrying')
		};
		var logTable = udx.list(
			[
				[ _('Time'), function(r) {
					return stamp(r.ts);
				} ],
				[ _('Task'), function(r) {
					return r.task || '';
				} ],
				[ _('Action'), function(r) {
					return actionLabel(r.action);
				} ],
				[ _('State'), function(r) {
					return logState[r.status] || r.status;
				} ],
				[ _('Message'), function(r) {
					return r.message || '';
				} ]
			],
			function(r) {
				return String(r.ts) + '|' + (r.task || '');
			},
			false,
			null);
		logTable.update(logs);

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
		embed('console', '_tasks', taskTable.node);
		embed('runlog', '_runlog', logTable.node);
		action('runlog', '_refresh', _('Refresh'), function() {
			return reloadPage();
		});

		var tf = m.section(form.NamedSection, 'task_form', 'task_form');
		tf.anonymous = true;
		var taskId = tf.option(form.ListValue, 'task_id', _('Task'));
		taskId.value('new', _('New task'));
		tasks.forEach(function(t) {
			taskId.value(t.id, t.name || t.id);
		});
		var newTaskId = tf.option(form.Value, 'new_id', _('Section id (new only)'));
		newTaskId.depends('task_id', 'new');
		newTaskId.placeholder = 't_' + udx.randomId().slice(0, 6);
		var tName = tf.option(form.Value, 'name', _('Task name'));
		var tEnabled = tf.option(form.Flag, 'enabled', _('Enabled'));
		var tTrigger = tf.option(form.ListValue, 'trigger', _('Trigger'));
		tTrigger.value('fixed', _('Fixed schedule'));
		tTrigger.value('interval', _('Interval'));
		var tWeekdays = tf.option(form.Value, 'weekdays', _('Weekdays'));
		tWeekdays.placeholder = '1,2,3,4,5,6,7 (Mon..Sun)';
		tWeekdays.depends('trigger', 'fixed');
		var tTimes = tf.option(form.Value, 'times', _('Times'));
		tTimes.placeholder = 'HH:MM,HH:MM';
		tTimes.depends('trigger', 'fixed');
		var tInterval = tf.option(form.Value, 'interval_value', _('Every'));
		tInterval.datatype = 'range(1,365)';
		tInterval.depends('trigger', 'interval');
		var tUnit = tf.option(form.ListValue, 'interval_unit', _('Unit'));
		tUnit.value('mins', _('Minutes'));
		tUnit.value('hours', _('Hours'));
		tUnit.value('days', _('Days'));
		tUnit.depends('trigger', 'interval');
		var tAction = tf.option(form.ListValue, 'action', _('Action'));
		tAction.value('restart_baseband', _('Restart baseband'));
		tAction.value('reboot_device', _('Reboot device'));
		tAction.value('send_sms', _('Send SMS'));
		var tNumber = tf.option(form.Value, 'phone_number', _('Recipient number'));
		tNumber.depends('action', 'send_sms');
		var tContent = tf.option(form.TextValue, 'content', _('Message template'));
		tContent.rows = 3;
		tContent.placeholder = '{{时间}} {{随机字符串}}';
		tContent.depends('action', 'send_sms');
		var tRandom = tf.option(form.Value, 'random_delay', _('Random delay up to (s)'));
		tRandom.datatype = 'range(0,3600)';
		tRandom.depends('action', 'send_sms');
		var tRetry = tf.option(form.Value, 'retry_limit', _('Send retries'));
		tRetry.datatype = 'range(0,10)';
		tRetry.depends('action', 'send_sms');
		var tRebootDelay =
			tf.option(form.Value, 'reboot_delay', _('Reboot delay (s)'));
		tRebootDelay.datatype = 'range(0,60)';
		tRebootDelay.depends('action', 'reboot_device');
		sectionButton(tf, '_save_task', _('Save task'), function() {
			var id = taskId.formvalue('task_form');
			var args = {
				id : id === 'new' ? (newTaskId.formvalue('task_form') ||
						    't_' + udx.randomId().slice(0, 6)) : id,
				name : tName.formvalue('task_form') || '',
				enabled : tEnabled.formvalue('task_form') === '1' ? '1' : '0',
				trigger : tTrigger.formvalue('task_form'),
				weekdays : tWeekdays.formvalue('task_form') || '',
				times : tTimes.formvalue('task_form') || '',
				interval_value : tInterval.formvalue('task_form') || '0',
				interval_unit : tUnit.formvalue('task_form') || 'days',
				action : tAction.formvalue('task_form'),
				phone_number : tNumber.formvalue('task_form') || '',
				content : tContent.formvalue('task_form') || '',
				random_delay : tRandom.formvalue('task_form') || '0',
				retry_limit : tRetry.formvalue('task_form') || '0',
				reboot_delay : tRebootDelay.formvalue('task_form') || '0'
			};
			return udx.notifyCall('task_save', args).then(reloadPage);
		});
		sectionButton(tf, '_delete_task', _('Delete task'), function() {
			var id = taskId.formvalue('task_form');
			if (id === 'new')
				throw new Error(_('Select an existing task first'));
			return udx.notifyCall('task_delete', {id : id}).then(reloadPage);
		});

		return m.render();
	}
});
