// The Electron case: one app (one process, one Wayland client) with the user's window and the
// agent's, like two windows of Slack or Obsidian. Run: electron43 --ozone-platform=wayland DIR CASE
const { app, BrowserWindow } = require('electron');
const which = process.argv.find(a => ['textarea', 'selected', 'contenteditable', 'code', 'select'].includes(a)) || 'textarea';
app.setName('fb-electron');
app.whenReady().then(() => {
  const agent = new BrowserWindow({ width: 1000, height: 700, title: 'Electron agent' });
  agent.loadURL('http://127.0.0.1:8000/agent');
  setTimeout(() => {
    const user = new BrowserWindow({ width: 1600, height: 1000, title: 'Electron user' });
    user.loadURL(`http://127.0.0.1:8000/user?case=${which}`);
  }, 1500);
});
