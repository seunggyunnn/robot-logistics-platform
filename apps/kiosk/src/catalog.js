const products = [
  { name: '물품 A', color: 'RED' },
  { name: '물품 B', color: 'GREEN' },
  { name: '물품 C', color: 'BLUE' },
];

const devices = [
  ['so_arm', 'SO-ARM101'], ['conveyor', '컨베이어'],
  ['dobot', 'Dobot Magician'], ['turtlebot', 'TurtleBot3'],
];

// UI adapter only. A connected order socket is not evidence of a robot heartbeat.
function deviceRows(samples = {}, now = Date.now()) {
  return devices.map(([id, name]) => {
    const s = samples?.[id];
    if (!Number.isSafeInteger(s?.at) || s.at > now || now - s.at > 5000 ||
        typeof s.connected !== 'boolean') {
      return { name, connection: '확인 불가', status: '확인 불가' };
    }
    const label = { IDLE: '대기', BUSY: '작업 중', ERROR: '오류' };
    const valid = typeof s.state === 'string' && Object.hasOwn(label, s.state);
    return {
      name, connection: s.connected ? '연결됨' : '연결 끊김',
      status: s.connected && valid ? label[s.state] : '확인 불가',
    };
  });
}

module.exports = { products, devices, deviceRows };
