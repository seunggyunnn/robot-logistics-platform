const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('kiosk', {
  subscribe(fn) {
    const listener = (_event, snapshot) => fn(snapshot);
    ipcRenderer.on('kiosk:state', listener);
    ipcRenderer.send('kiosk:ready');
    return () => ipcRenderer.removeListener('kiosk:state', listener);
  },
  order: color => ipcRenderer.send('kiosk:order', color),
  receive: () => ipcRenderer.send('kiosk:receive'),
  refresh: () => ipcRenderer.send('kiosk:refresh'),
  reset: () => ipcRenderer.send('kiosk:reset'),
});
