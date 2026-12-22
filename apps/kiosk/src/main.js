const { app, BrowserWindow, ipcMain } = require('electron');
const path = require('node:path');
const fs = require('node:fs');
const { createSession } = require('./session');
const { createTransport } = require('./transport');
const { createDemo } = require('./demo');
const { deviceRows } = require('./catalog');

function liveClient(publish) {
  const file = path.join(app.getPath('userData'), 'active-order.json');
  const monitorFile = process.env.KIOSK_DEVICE_FILE;
  function save(order) {
    if (!order) return fs.rmSync(file, { force: true });
    fs.writeFileSync(file + '.tmp', JSON.stringify(order), { mode: 0o600, flush: true });
    fs.renameSync(file + '.tmp', file);
  }
  let restored = null;
  try { restored = JSON.parse(fs.readFileSync(file, 'utf8')) || {}; }
  catch (err) { if (err.code !== 'ENOENT') restored = {}; }

  const session = createSession({
    publish, save, restored, kioskId: process.env.KIOSK_ID,
    send: frame => transport.send(frame),
  });
  const transport = createTransport('ws://127.0.0.1:8080/ws/kiosk', session);
  transport.connect();

  // Optional local telemetry adapter. This is independent from the v1 order channel.
  async function readDevices() {
    if (!monitorFile) return;
    let samples;
    try { samples = JSON.parse(await fs.promises.readFile(monitorFile, 'utf8')); }
    catch { samples = {}; }
    session.updateDevices(deviceRows(samples));
  }
  readDevices();
  const poll = monitorFile && setInterval(readDevices, 1000);
  return {
    ...session,
    refresh() { readDevices(); transport.connect(); session.refresh(); },
    close() { clearInterval(poll); transport.close(); session.close(); },
  };
}

function launch() {
  const windowed = process.argv.includes('--windowed');
  const win = new BrowserWindow({
    width: 480, height: 800, useContentSize: true, kiosk: !windowed,
    fullscreen: !windowed, autoHideMenuBar: true, backgroundColor: '#ffffff',
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'), contextIsolation: true,
      sandbox: true, nodeIntegration: false,
    },
  });
  win.removeMenu();
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-navigate', e => e.preventDefault());
  win.webContents.session.setPermissionRequestHandler((_wc, _permission, callback) => callback(false));
  const publish = snapshot => {
    if (!win.isDestroyed()) win.webContents.send('kiosk:state', snapshot);
  };
  const client = process.argv.includes('--demo') ? createDemo(publish) : liveClient(publish);
  const actions = {
    ready: () => publish(client.snapshot()), order: client.create, receive: client.receive,
    refresh: client.refresh, reset: client.reset,
  };
  for (const [action, handler] of Object.entries(actions)) {
    ipcMain.on('kiosk:' + action, (event, value) => {
      if (event.senderFrame === win.webContents.mainFrame) handler(value);
    });
  }
  win.on('closed', () => client.close());
  win.loadFile(path.join(__dirname, 'renderer', 'index.html'));
}

if (!app.requestSingleInstanceLock()) app.quit();
else {
  app.whenReady().then(launch);
  app.on('window-all-closed', () => app.quit());
}
