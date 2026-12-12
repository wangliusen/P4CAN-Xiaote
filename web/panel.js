(() => {
  'use strict';

  const el = name => document.getElementById('xt' + name);
  const errors = {
    'auth-required': '请先登录设备设置页。',
    'stale-page': '设备已重启，请刷新页面后重试。',
    'bluetooth-disabled': '请先开启蓝牙。',
    'scan-again': '扫描结果已过期，请重新扫描。',
    'busy': '设备正忙，请稍后重试。',
    'module-unavailable': '小特模块尚未就绪。',
    'invalid-timezone': '请选择有效的 GMT 设置。',
    'park-required': '请停车并挂 P 挡，等待车辆状态更新后再自检。',
    'not-bound': '请先扫描并绑定表盘。',
    'invalid-brightness': '请选择 5%～100% 的亮度。'
  };
  const failures = {
    201: '蓝牙暂时繁忙，请稍后重新扫描。',
    202: errors['scan-again'],
    203: '绑定或时间设置保存失败。',
    204: errors['not-bound'],
    205: errors['park-required'],
    206: '连接表盘超时，自检未开始。',
    207: '亮度保存失败，请重试。'
  };
  const success = {
    scan: '扫描完成。',
    bind: '已保存绑定，正在测试蓝牙连接。',
    unbind: '已解除绑定，自动重连已停止。',
    test: '已开启两分钟的连接测试，请查看上方连接状态。',
    selftest: '自检已结束。',
    speedtest: '超速自检已结束。',
    timezone: '时间设置已保存，收到车辆时间后同步。',
    brightness: '亮度设置已保存，连接表盘后自动应用。'
  };
  let state = null;
  let selection = null;
  let listKey = '';
  let zoneDirty = false;
  let brightnessDirty = false;
  let waiting = '';
  let sending = false;
  let reading = false;
  let revision = 0;

  for (let n = -12; n <= 12; ++n) {
    el('Zone').add(new Option('GMT' + (n >= 0 ? '+' : '') + n, String(n)));
  }
  el('Zone').value = '8';

  function message(text, error = false) {
    el('Message').textContent = text;
    el('Message').dataset.error = String(error);
  }

  async function request(command = '', fields) {
    const controller = new AbortController();
    const timeout = setTimeout(() => controller.abort(), 6000);
    const options = {credentials: 'same-origin', cache: 'no-store', signal: controller.signal};
    if (fields) {
      options.method = 'POST';
      options.headers = {'Content-Type': 'application/x-www-form-urlencoded'};
      options.body = new URLSearchParams(fields);
    }
    try {
      const response = await fetch('/api/xiaote' + (command ? '/' + command : ''), options);
      const data = await response.json();
      if (!response.ok || !data.ok) {
        throw new Error(errors[data.error] || '请求失败（' + response.status + '）');
      }
      return data;
    } finally {
      clearTimeout(timeout);
    }
  }

  function buttons() {
    const busy = !!(sending || waiting || !state || state.pending || state.scanning ||
                    state.selfTest || state.selfTestPending);
    el('Scan').disabled = busy || !state.bluetooth;
    el('Unbind').disabled = busy || !(state.bound || state.storageError);
    el('Test').disabled = busy || !state.bound || !state.bluetooth;
    el('SelfTestBox').hidden = !state?.bound;
    el('SelfTest').disabled = busy || !state.bound || !state.bluetooth || !state.selfTestAllowed;
    const hasSpeedTest = state?.version >= 9;
    el('SpeedTest').hidden = el('SpeedHint').hidden = !hasSpeedTest;
    el('SpeedTest').disabled = !hasSpeedTest || el('SelfTest').disabled;
    el('Bind').disabled = busy || !state.resultsValid || !selection;
    el('Zone').disabled = busy;
    el('SaveZone').disabled = busy || !zoneDirty;
    el('AutoBrightness').disabled = el('Brightness').disabled = busy;
    el('SaveBrightness').disabled = busy || !brightnessDirty;
  }

  function status(s) {
    if (!s.bluetooth) return '蓝牙未开启';
    if (s.scanning) return '正在扫描附近的小特表盘…';
    if (!s.bound) return '尚未绑定表盘';
    if (s.selfTest) return s.speedTest ? '超速自检中 · 正在显示模拟数据' : '仪表自检中 · 正在显示模拟数据';
    if (s.selfTestPending) return '正在连接表盘，准备自检…';
    if (s.phase === 6) return s.vehicle ? '已连接 · 正在同步车辆状态' : '蓝牙已连接 · 等待车辆数据';
    if (s.phase >= 1) return '正在连接已绑定表盘…';
    if (s.testing) return '正在测试连接…';
    return s.vehicle ? '已绑定 · 等待自动重连' : '已绑定 · 等待车辆数据后自动连接';
  }

  function showDevices(s) {
    const key = JSON.stringify([s.token, s.generation, s.scanning, s.resultsValid, s.devices]);
    if (key === listKey) return;
    listKey = key;
    const list = el('List');
    list.replaceChildren();
    selection = null;
    if (!s.devices.length) {
      if (s.scanning) list.textContent = '正在查找…';
      else if (s.generation) list.textContent = '未找到表盘。请确认表盘已通电且未连接其他盒子。';
      else list.textContent = '点击“扫描表盘”查找附近的小特表盘。';
    }
    for (const device of s.devices) {
      const label = document.createElement('label');
      const input = document.createElement('input');
      const name = document.createElement('span');
      const details = document.createElement('small');
      input.type = 'radio';
      input.name = 'xtDevice';
      input.value = String(device.id);
      input.disabled = s.scanning || !s.resultsValid;
      input.addEventListener('change', () => {
        selection = {id: device.id, generation: s.generation};
        buttons();
      });
      name.textContent = device.name;
      details.textContent = device.address + ' · ' + device.rssi + ' dBm';
      name.append(details);
      label.append(input, name);
      list.append(label);
    }
    if (s.devices.length && !s.resultsValid && !s.scanning) {
      list.append('结果已过期，请重新扫描后绑定。');
    }
  }

  function powerLabel(s) {
    if (s.selfTest) {
      if (s.speedTest) return '模拟限速 60 km/h · 车速 45 → 85 → 45';
      if (s.powerBar > 0) return '模拟自检 · 白色动力条';
      if (s.powerBar < 0) return '模拟自检 · 绿色回收条';
      return '模拟自检 · 功率条归零';
    }
    const kw = s.powerKw;
    if (!Number.isFinite(kw)) return '等待电机功率信号';
    if (kw < 0) return '动能回收 · ' + Math.abs(kw) + ' kW';
    if (kw > 0) return '动力输出 · ' + kw + ' kW';
    return '电机功率 · 0 kW';
  }

  function showLimits(s) {
    el('Road').hidden = !(s?.version >= 9);
    const demo = s?.selfTest || s?.selfTestPending;
    const speed = s?.speedKmh, limit = s?.limitKmh, sent = s?.sentLimitKmh;
    const sources = ['未采用', '地图 · 3D9', '常规地图 · 238', '融合 · 399', '条件 · 3D9'];
    el('LimitSource').textContent = sources[s?.limitSource] || '等待数据';
    el('Speed').textContent = speed >= 0 ? speed : '—';
    el('Limit').textContent = limit > 0 ? limit : '—';
    el('Sent').textContent = !demo && s?.phase === 6 && sent >= 0 ? sent || '无' : '—';
    const labels = {'-3': '单位未确认', '-2': '已过期', '0': '无效'};
    ['Gps', 'Map', 'Fused'].forEach((key, i) => {
      const value = s?.limitInputs?.[i];
      el(key).textContent = value > 0 ? value : labels[value] || '未收到';
    });
    const warning = el('Warning');
    warning.dataset.on = String(!demo && limit > 0 && speed >= 60 && speed > limit);
    if (demo) warning.textContent = '自检期间只列出真实车辆输入';
    else if (!limit) warning.textContent = '暂无有效道路限速';
    else if (!(speed >= 0)) warning.textContent = '等待车速信号';
    else if (speed <= limit) warning.textContent = '未超过采用限速';
    else if (speed < 60) warning.textContent = '已超限，车速未到 60 km/h';
    else if (s.phase !== 6 || sent !== limit) warning.textContent = '符合超速条件，等待同步';
    else warning.textContent = '符合超速条件 · 请以车机提示为准';
  }

  function brightnessLabel() {
    el('BrightnessLabel').textContent = el('AutoBrightness').checked ? '无车机信号时的备用亮度' : '手动亮度';
    el('BrightnessValue').textContent = el('Brightness').value + '%';
  }

  function render(s) {
    if (waiting && s.token !== waiting.token) {
      waiting = '';
      message(errors['stale-page'], true);
    }
    if (waiting && !s.pending && !s.scanning && !s.selfTest && !s.selfTestPending) {
      const {command} = waiting;
      waiting = '';
      if (s.commandError) {
        message(failures[s.commandError] || '操作失败，错误码 ' + s.commandError, true);
      } else {
        if (command === 'timezone') zoneDirty = false;
        if (command === 'brightness') brightnessDirty = false;
        message(success[command]);
      }
    }
    state = s;
    el('Status').textContent = status(s);
    el('Power').textContent = powerLabel(s);
    showLimits(s);
    el('Bound').textContent = s.bound ? s.name + ' · ' + s.address : '绑定后会记住表盘，收到车辆数据时自动重连。';
    el('Scan').textContent = s.scanning ? '扫描中…' : '扫描表盘';
    showDevices(s);
    if (!zoneDirty) el('Zone').value = String(s.timezone);
    if (!brightnessDirty) {
      el('AutoBrightness').checked = !!s.autoBrightness;
      el('Brightness').value = String(s.manualBrightness);
      brightnessLabel();
    }
    const source = s.autoBrightness ? (s.carBrightness ? '跟随车机' : '暂无车机信号，使用备用亮度') : '手动亮度';
    const applied = s.phase === 6 && s.appliedBrightness === s.brightness;
    el('BrightnessStatus').textContent = source + ' · ' + s.brightness + '%' +
      (applied ? ' · 已发送至表盘' : ' · 等待同步至表盘');
    if (s.storageError) el('Bound').textContent += ' · 绑定存储错误 ' + s.storageError;
    if (s.brightnessError) el('BrightnessStatus').textContent += ' · 亮度存储错误 ' + s.brightnessError;
    if (s.bound && s.phase !== 6 && s.radioError && s.radioError !== 110) {
      el('Status').textContent += ' · 蓝牙错误 ' + s.radioError;
    }
    buttons();
  }

  async function refresh() {
    if (reading || sending || document.hidden) return;
    reading = true;
    const current = revision;
    try {
      const result = await request();
      // Discard an old poll if a command was submitted while it was in flight.
      if (current === revision) render(result);
    } catch (error) {
      if (current === revision) {
        state = null;
        el('Status').textContent = '无法读取设备状态，正在重试…';
        el('Power').textContent = '等待设备连接';
        showLimits(null);
        buttons();
      }
    } finally {
      reading = false;
      if (current !== revision && !sending) refresh();
    }
  }

  async function submit(command, fields = {}) {
    if (!state || sending || waiting) return;
    const token = state.token;
    ++revision;
    sending = true;
    buttons();
    message('正在处理…');
    try {
      await request(command, {token, ...fields});
      waiting = {command, token};
    } catch (error) {
      message(error.message || '操作失败，请检查连接。', true);
    } finally {
      sending = false;
      buttons();
      refresh();
    }
  }

  for (const command of ['Scan', 'Test', 'SelfTest', 'SpeedTest', 'Unbind']) {
    el(command).addEventListener('click', () => submit(command.toLowerCase()));
  }
  el('Bind').addEventListener('click', () => selection && submit('bind', selection));
  el('Zone').addEventListener('change', () => {
    zoneDirty = true;
    buttons();
  });
  el('SaveZone').addEventListener('click', () => submit('timezone', {timezone: el('Zone').value}));
  function editBrightness() {
    brightnessDirty = true;
    brightnessLabel();
    buttons();
  }
  el('AutoBrightness').addEventListener('change', editBrightness);
  el('Brightness').addEventListener('input', editBrightness);
  el('SaveBrightness').addEventListener('click', () => submit('brightness', {
    auto: Number(el('AutoBrightness').checked), brightness: el('Brightness').value
  }));
  document.addEventListener('visibilitychange', refresh);
  setInterval(refresh, 1000);
  refresh();
})();
